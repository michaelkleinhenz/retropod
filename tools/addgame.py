#!/usr/bin/env python3
"""Adds games to a RetroPod card.

Looks each game file up on ScreenScraper (https://www.screenscraper.fr), copies
the game, logo, box and screenshot to the card and adds an entry to games.yaml.

    addgame.py --setup                     store your ScreenScraper login, once
    addgame.py "Game (Europe).gba" ...     add games to the card
    addgame.py --title "Real Name" x.md    if the file name is not recognised

Needs Python 3.8 or newer and nothing else. GPL-2.0-or-later
"""
import argparse
import configparser
import difflib
import getpass
import glob
import hashlib
import html
import json
import os
import re
import shutil
import string
import sys
import time
import unicodedata
import urllib.error
import urllib.parse
import urllib.request
import zipfile
import zlib

SOFTWARE = 'retropod'
API = os.environ.get('SCREENSCRAPER_URL', 'https://api.screenscraper.fr/api2')
# type in games.yaml, ScreenScraper system number, file extensions
SYSTEMS = {
    'GBA': (12, ('.gba', '.agb')),
    'GENESIS': (1, ('.md', '.gen', '.smd', '.bin')),
    'TG16': (31, ('.pce',)),
}
PAUSE = 1.2             # seconds between requests, as ScreenScraper asks for
PICTURES = {            # field: (kinds in order of preference, largest width)
    'logo': (('wheel-hd', 'wheel'), 480),
    'box': (('box-2D',), 480),
    'screenshot': (('ss', 'sstitle'), 480),
}
REGION_TAGS = (('eu', 'europe'), ('us', 'usa'), ('jp', 'japan'), ('wor', 'world'), ('de', 'germany'),
               ('fr', 'france'), ('es', 'spain'), ('it', 'italy'), ('uk', 'uk'))


class Problem(Exception):
    """Something the user should read; ends the work on one game."""


class Stop(Problem):
    """No point in trying the next game either."""


# ---------------------------------------------------------------- login

def config_path():
    base = os.environ.get('APPDATA') or os.environ.get('XDG_CONFIG_HOME') or os.path.expanduser('~/.config')
    return os.path.join(base, 'retropod', 'screenscraper.ini')


def setup():
    print('ScreenScraper needs two logins:\n'
          ' 1. a developer login for this script. Ask for one in the forum on screenscraper.fr\n'
          ' 2. your own free account there. It decides how many games you can look up per day\n'
          f'They are stored in {config_path()}, readable only by you.\n')
    c = configparser.ConfigParser(interpolation=None)
    c['screenscraper'] = {
        'devid': input('Developer name: ').strip(),
        'devpassword': getpass.getpass('Developer password (not shown): '),
        'ssid': input('Your account name: ').strip(),
        'sspassword': getpass.getpass('Your password (not shown): '),
        'language': input('Language for descriptions, for example en or de [en]: ').strip().lower() or 'en',
    }
    path = config_path()
    os.makedirs(os.path.dirname(path), exist_ok=True)
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, 'w', encoding='utf-8') as f:
        c.write(f)
    if os.name == 'posix':
        os.chmod(path, 0o600)
    print('Saved.')


def login():
    c = configparser.ConfigParser(interpolation=None)
    c.read(config_path(), encoding='utf-8')
    s = dict(c['screenscraper']) if c.has_section('screenscraper') else {}
    for key in ('devid', 'devpassword', 'ssid', 'sspassword'):
        s[key] = os.environ.get('SCREENSCRAPER_' + key.upper(), s.get(key, ''))
    if not s['devid'] or not s['devpassword']:
        raise Stop('There is no ScreenScraper login yet. Run: addgame.py --setup')
    return s


# ---------------------------------------------------------------- ScreenScraper

class Scraper:
    def __init__(self, account):
        self.account = account
        self.last = 0.0

    def hide(self, text):
        """Never show a password, not even inside an address in an error"""
        for key in ('devpassword', 'sspassword', 'devid', 'ssid'):
            for value in {self.account[key], urllib.parse.quote(self.account[key], safe=''), urllib.parse.quote_plus(self.account[key])}:
                if value:
                    text = text.replace(value, '***')
        return text

    def fetch(self, url):
        for attempt in range(3):
            time.sleep(max(0.0, self.last + PAUSE - time.monotonic()))
            try:
                request = urllib.request.Request(url, headers={'User-Agent': SOFTWARE})
                with urllib.request.urlopen(request, timeout=60) as r:
                    return r.read(), r.headers.get_content_type()
            except urllib.error.HTTPError as e:
                text = self.hide(e.read(2000).decode('utf-8', 'replace').strip())
                if e.code == 404:
                    return None, None
                if e.code == 403:
                    raise Stop(f'ScreenScraper refuses the login. Check it with --setup. ({text or e.code})') from None
                if e.code in (401, 423, 426):   # closed for guests, closed, script blocked
                    raise Stop(f'ScreenScraper is closed or does not accept this script right now. ({text or e.code})') from None
                if e.code in (430, 431):
                    raise Stop('Your ScreenScraper quota for today is used up. Try again tomorrow.') from None
                if e.code != 429 and e.code < 500 or attempt == 2:
                    raise Problem(f'ScreenScraper answers with error {e.code}. {text}') from None
                time.sleep(5 * (attempt + 1))
            except (urllib.error.URLError, OSError) as e:
                if attempt == 2:
                    raise Stop(self.hide(f'ScreenScraper cannot be reached: {getattr(e, "reason", e)}')) from None
                time.sleep(2 * (attempt + 1))
            finally:
                self.last = time.monotonic()
        return None, None

    def ask(self, page, **fields):
        query = {'devid': self.account['devid'], 'devpassword': self.account['devpassword'], 'softname': SOFTWARE, 'output': 'json'}
        if self.account['ssid']:
            query.update(ssid=self.account['ssid'], sspassword=self.account['sspassword'])
        query.update(fields)
        data, _ = self.fetch(f'{API}/{page}?' + urllib.parse.urlencode(query, quote_via=urllib.parse.quote))
        if not data:
            return None
        text = data.decode('utf-8', 'replace')
        try:
            answer = json.loads(text)
        except ValueError:
            try:        # it sometimes sends commas before a closing bracket
                answer = json.loads(re.sub(r',(\s*[}\]])', r'\1', text))
            except ValueError:
                raise Problem('ScreenScraper sent an answer that makes no sense: ' + self.hide(text[:200])) from None
        response = answer.get('response')
        return response if isinstance(response, dict) else None

    def by_file(self, system, name, size, sums):
        r = self.ask('jeuInfos.php', systemeid=system, romtype='rom', romnom=name, romtaille=size, **sums)
        return real_game(r and r.get('jeu'))

    def by_title(self, system, title):
        r = self.ask('jeuRecherche.php', systemeid=system, recherche=title)
        best, score = None, 0.0
        for game in as_list(r and r.get('jeux')):
            if not real_game(game):
                continue
            for n in as_list(game.get('noms')):
                s = difflib.SequenceMatcher(None, simple(title), simple(n.get('text', ''))).ratio()
                if s > score:
                    best, score = game, s
        if not best or score < 0.6:
            return None
        if best.get('id') and not best.get('medias'):
            r = self.ask('jeuInfos.php', gameid=best['id'])
            best = real_game(r and r.get('jeu')) or best
        return best


def as_list(v):
    return [x for x in v if isinstance(x, dict)] if isinstance(v, list) else [v] if isinstance(v, dict) else []


def real_game(game):
    """Files that are no games are listed under a name such as ZZZ(notgame)"""
    if not isinstance(game, dict) or not game.get('noms'):
        return None
    names = [n.get('text', '').lower() for n in as_list(game['noms'])]
    return None if any('notgame' in n or n == 'zzz' for n in names) or not any(names) else game


def simple(title):
    title = unicodedata.normalize('NFKD', title.lower())
    return re.sub(r'[^a-z0-9]+', ' ', re.sub(r'^(the|a) |, (the|a)\b', ' ', title)).strip()


def pick(entries, key, order):
    """The text of the entry whose region or language comes first in order"""
    entries = [e for e in as_list(entries) if str(e.get('text', '')).strip()]
    for want in order:
        for e in entries:
            if e.get(key) == want:
                return clean(e['text'])
    return clean(entries[0]['text']) if entries else ''


def clean(text):
    text = html.unescape(str(text)).replace('\r\n', '\n').replace('\r', '\n')
    text = re.sub(r'<br\s*/?>', '\n', text)
    return re.sub(r'\n{3,}', '\n\n', re.sub(r'[ \t\u00a0]+', ' ', text)).strip()


def readable(entries):
    """Entries the launcher can show: its font has Latin letters only"""
    return [e for e in as_list(entries) if e.get('text') and all(ord(c) < 0x180 or 0x2010 <= ord(c) <= 0x2122 for c in clean(e['text']))]


def pick_media(medias, kinds, regions):
    medias = as_list(medias)
    for kind in kinds:
        found = [m for m in medias if m.get('type') == kind and m.get('url')]
        for region in regions:
            for m in found:
                if m.get('region') == region:
                    return m
        if found:
            return found[0]
    return None


# ---------------------------------------------------------------- game files

def read_game(path):
    """Returns file name and content; takes a single game out of a zip file"""
    if path.lower().endswith('.zip'):
        known = tuple(e for _, ext in SYSTEMS.values() for e in ext)
        with zipfile.ZipFile(path) as z:
            names = [n for n in z.namelist() if n.lower().endswith(known)]
            if len(names) != 1:
                raise Problem(f'the zip file holds {len(names)} games; unpack it first')
            return os.path.basename(names[0].replace('\\', '/')), z.read(names[0])
    with open(path, 'rb') as f:
        return os.path.basename(path), f.read()


def system_of(name, content, wanted):
    if wanted:
        return wanted
    ext = os.path.splitext(name)[1].lower()
    if ext == '.bin' and content[0x100:0x104] != b'SEGA':
        raise Problem('a .bin file can be many things; name the type, for example --type GENESIS')
    for kind, (_, exts) in SYSTEMS.items():
        if ext in exts:
            return kind
    raise Problem(f'files ending in "{ext}" are not supported. Known: ' + ' '.join(e for _, x in SYSTEMS.values() for e in x))


def checksums(content, kind):
    if kind == 'TG16' and len(content) % 1024 == 512:
        content = content[512:]     # copier header, not part of the game
    return len(content), {'crc': f'{zlib.crc32(content):08X}', 'md5': hashlib.md5(content).hexdigest(), 'sha1': hashlib.sha1(content).hexdigest()}


def fat_name(name):
    name = re.sub(r'[\\/:*?"<>|\x00-\x1f]', '_', unicodedata.normalize('NFC', name)).strip(' .')
    return name or 'game'


def slug(title):
    return re.sub(r'[^a-z0-9]+', '-', unicodedata.normalize('NFKD', title).encode('ascii', 'ignore').decode().lower()).strip('-') or 'game'


# ---------------------------------------------------------------- games.yaml

class GameList:
    """Edits games.yaml as text, so that comments and layout stay as they are"""
    def __init__(self, path):
        self.path = path
        self.lines = []
        if os.path.exists(path):
            with open(path, encoding='utf-8-sig') as f:
                self.lines = f.read().splitlines()
        self.head = next((i for i, l in enumerate(self.lines) if re.match(r'games\s*:', l)), None)
        if self.head is not None:
            rest = self.lines[self.head].split(':', 1)[1].split('#')[0].strip()
            if rest in ('[]', 'null', '~'):
                self.lines[self.head] = 'games:'
            elif rest:
                raise Stop(f'{path} keeps its list on one line. Put every game on its own line first.')
        elif any(l.strip() and not l.lstrip().startswith('#') for l in self.lines):
            if not any(re.match(r'- ', l) for l in self.lines):
                raise Stop(f'{path} has no list "games:".')
        else:
            self.lines.append('games:')
            self.head = len(self.lines) - 1

    def items(self):
        """(first line, line after the last) of every entry, and the indentation of the dashes"""
        begin, found, indent = (self.head + 1 if self.head is not None else 0), [], None
        for i in range(begin, len(self.lines)):
            line = self.lines[i]
            m = re.match(r'(\s*)-(\s|$)', line)
            if m and (indent is None or len(m[1]) == indent):
                indent = len(m[1])
                found.append(i)
            elif line.strip() and not line.lstrip().startswith('#') and indent is not None and len(line) - len(line.lstrip()) < indent + (0 if indent else 1):
                begin = i           # another top level key: the list ends here
                break
        else:
            begin = len(self.lines)
        out = []
        for n, first in enumerate(found):
            last = found[n + 1] if n + 1 < len(found) else begin
            while last > first + 1 and (not self.lines[last - 1].strip() or self.lines[last - 1].lstrip().startswith('#')):
                last -= 1           # comments and blank lines belong to what follows
            out.append((first, last))
        return out, (2 if indent is None else indent)

    def find(self, rom):
        for first, last in self.items()[0]:
            m = re.search(r'''\brom\s*:\s*(?:"((?:[^"\\]|\\.)*)"|'([^']*)'|([^,}#]+))''', '\n'.join(self.lines[first:last]))
            if m:
                value = json.loads(f'"{m[1]}"') if m[1] is not None else (m[2] or m[3] or '').strip()
                if value.replace('\\', '/').lower() == rom.lower():
                    return first, last
        return None

    def put(self, entry):
        items, indent = self.items()
        pad = ' ' * indent
        text = []
        for key, value in entry.items():
            if value != '':
                # JSON strings are valid YAML and safe for every character
                value = value if re.fullmatch(r'\d{4}|[A-Z0-9]+', value) and key in ('year', 'type') else json.dumps(value, ensure_ascii=False)
                text.append(f'{pad}{"  " if text else "- "}{key}: {value}')
        old = self.find(entry['rom'])
        if old:
            self.lines[old[0]:old[1]] = text
            return
        at = items[-1][1] if items else (self.head + 1 if self.head is not None else len(self.lines))
        self.lines[at:at] = ([''] if items and items[-1][1] - items[-1][0] > 1 else []) + text

    def save(self):
        if os.path.exists(self.path):
            shutil.copyfile(self.path, self.path + '.bak')
        write(self.path, ('\n'.join(self.lines).rstrip() + '\n').encode('utf-8'))


def write(path, data):
    with open(path + '.new', 'wb') as f:
        f.write(data)
        f.flush()
        os.fsync(f.fileno())
    os.replace(path + '.new', path)


# ---------------------------------------------------------------- the card

def find_card():
    user = getpass.getuser() if os.name == 'posix' else ''
    if os.name == 'nt':
        places = [f'{d}:\\' for d in string.ascii_uppercase if d not in 'AC']
    else:
        places = [p for base in (f'/run/media/{user}', f'/media/{user}', '/media', '/Volumes', '/mnt') for p in sorted(glob.glob(base + '/*'))]
    cards = [p for p in places if os.path.isfile(os.path.join(p, 'games.yaml'))]
    if len(cards) == 1:
        return cards[0]
    if cards:
        raise Stop('There are several cards: ' + ', '.join(cards) + '. Choose one with --card.')
    raise Stop('No RetroPod card found. Insert it, or name the drive GAMES with --card, for example --card /media/me/GAMES')


def add(path, card, games, scraper, args):
    name, content = read_game(path)
    kind = system_of(name, content, args.type)
    system = SYSTEMS[kind][0]
    name = fat_name(name)
    rom = 'roms/' + name
    if games.find(rom) and not args.force:
        print('  is already in the list. Use --force to look it up again.')
        return False

    size, sums = checksums(content, kind)
    stem = os.path.splitext(name)[0]
    title = args.title or re.sub(r'\s*[(\[][^)\]]*[)\]]', '', stem).replace('_', ' ').strip() or stem
    game = None
    if not args.title:
        game = scraper.by_file(system, name, size, sums)
    if not game:
        game = scraper.by_title(system, title)
        if game:
            print('  found by its name, not by its content: please check that it is the right game')
    if not game and not args.anyway:
        raise Problem(f'ScreenScraper does not know this file or a game called "{title}".\n'
                      '  Try --title "Exact Name", or --anyway to add it without pictures.')
    game = game or {}

    tags = ' '.join(re.findall(r'[(\[]([^)\]]*)[)\]]', stem)).lower()
    regions = [r for r, word in REGION_TAGS if re.search(rf'\b{word}\b', tags)]
    regions += [r for r in (args.region or ['eu', 'us', 'wor', 'ss', 'uk', 'jp']) if r not in regions]
    languages = [args.language or scraper.account.get('language', 'en'), 'en']
    found_title = pick(readable(game.get('noms')), 'region', regions) or title
    entry = {
        'title': found_title,
        'publisher': clean((game.get('editeur') or game.get('developpeur') or {}).get('text', '')),
        'year': (re.search(r'\d{4}', pick(game.get('dates'), 'region', regions)) or [''])[0],
        'description': pick(readable(game.get('synopsis')), 'langue', languages),
    }
    print(f'  {found_title}' + (f' ({", ".join(v for v in (entry["publisher"], entry["year"]) if v)})' if entry['publisher'] or entry['year'] else ''))

    base = f'{slug(found_title)}-{kind.lower()}'
    pictures, missing = {}, []
    for field, (kinds, width) in PICTURES.items():
        media = pick_media(game.get('medias'), kinds, regions)
        entry[field] = ''
        data = None
        if media:
            url = media['url'] + ('&' if '?' in media['url'] else '?') + f'maxwidth={width}'
            data, _ = scraper.fetch(url)
        ext = '.png' if data and data[:8] == b'\x89PNG\r\n\x1a\n' else '.jpg' if data and data[:2] == b'\xff\xd8' else None
        if not ext:
            missing.append(field)
            continue
        entry[field] = f'art/{base}-{field}{ext}'
        pictures[entry[field]] = data
    if missing and game:
        print('  no picture for: ' + ', '.join(missing))
    entry['type'] = kind
    entry['rom'] = rom
    if args.dry_run:
        print('  not saved (--dry-run)')
        return False

    # Files first, the list last: an interrupted run never leaves an entry without its files
    for folder in ('roms', 'art'):
        os.makedirs(os.path.join(card, folder), exist_ok=True)
    target = os.path.join(card, rom)
    if not (os.path.exists(target) and os.path.getsize(target) == len(content) and open(target, 'rb').read() == content):
        if os.path.exists(target) and not args.force:
            raise Problem(f'the card already has a different file {rom}. Rename yours, or replace it with --force.')
        write(target, content)
    for file, data in pictures.items():
        write(os.path.join(card, file), data)
    games.put(entry)
    games.save()
    return True


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('files', nargs='*', metavar='FILE', help='game files, also inside a zip')
    p.add_argument('--setup', action='store_true', help='store the ScreenScraper login')
    p.add_argument('--card', help='the GAMES drive; found by itself if there is only one')
    p.add_argument('--type', type=str.upper, choices=sorted(SYSTEMS), help='kind of game, if the file ending does not tell')
    p.add_argument('--title', help='look up this name instead of the file')
    p.add_argument('--language', help='language of the description, for example de')
    p.add_argument('--region', type=lambda s: s.lower().split(','), help='preferred regions for name and pictures, for example us,eu,jp')
    p.add_argument('--anyway', action='store_true', help='add games that ScreenScraper does not know, too')
    p.add_argument('--force', action='store_true', help='replace games that are already on the card')
    p.add_argument('--dry-run', action='store_true', help='look up only, change nothing')
    args = p.parse_args()

    if args.setup:
        setup()
        return 0
    if not args.files:
        p.error('name at least one game file, or use --setup')
    if args.title and len(args.files) > 1:
        p.error('--title works with one file at a time')
    failed = added = 0
    try:
        card = args.card or find_card()
        if not os.path.isdir(card):
            raise Stop(f'There is no folder {card}.')
        games = GameList(os.path.join(card, 'games.yaml'))
        scraper = Scraper(login())
        for path in args.files:
            print(os.path.basename(path))
            try:
                added += add(path, card, games, scraper, args)
            except Stop:
                raise
            except (Problem, OSError, zipfile.BadZipFile) as e:
                failed += 1
                print(f'  Not added: {e}')
    except Stop as e:
        print(f'Stopped: {e}', file=sys.stderr)
        return 2
    print(f'{added} added' + (f', {failed} not added' if failed else '') + ('. Eject the card before you remove it.' if added else '.'))
    return 1 if failed else 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit('\nStopped.')

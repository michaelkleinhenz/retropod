#!/usr/bin/env python3
"""Adds games to a RetroPod card.

Looks each game file up on ScreenScraper (https://www.screenscraper.fr), copies
the game, logo, box and screenshot to the card and adds an entry to games.yaml.

    addgame.py --setup                     store your ScreenScraper login, once
    addgame.py "Game (Europe).gba" ...     add games to the card
    addgame.py --title "Real Name" x.md    if the file name is not recognised

Needs Python 3.8 or newer and the program Skyscraper
(https://github.com/Gemba/skyscraper/releases), which asks ScreenScraper with your
account. Put its AppImage next to this script. GPL-2.0-or-later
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
import subprocess
import sys
import tempfile
import time
import unicodedata
import urllib.error
import urllib.parse
import urllib.request
import xml.etree.ElementTree
import zipfile
import zlib

SOFTWARE = 'retropod'
API = os.environ.get('SCREENSCRAPER_URL', 'https://api.screenscraper.fr/api2')
# type in games.yaml: ScreenScraper system number, Skyscraper platform, file extensions
SYSTEMS = {
    'GBA': (12, 'gba', ('.gba', '.agb')),
    'GENESIS': (1, 'megadrive', ('.md', '.gen', '.smd', '.bin')),
    'TG16': (31, 'pcengine', ('.pce',)),
    'NES': (3, 'nes', ('.nes',)),
    'SNES': (4, 'snes', ('.sfc', '.smc')),
    'GB': (9, 'gb', ('.gb',)),
    'GBC': (10, 'gbc', ('.gbc',)),
    'SMS': (2, 'mastersystem', ('.sms',)),
    'GG': (21, 'gamegear', ('.gg',)),
    'NEOGEO': (142, 'neogeo', ('.zip',)),
    'PICO8': (234, 'pico8', ('.p8.png', '.p8')),    # not looked up: a cartridge knows its name and picture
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


def stored():
    c = configparser.ConfigParser(interpolation=None)
    c.read(config_path(), encoding='utf-8')
    return dict(c['screenscraper']) if c.has_section('screenscraper') else {}


def setup():
    print('Your account on screenscraper.fr. It is stored in\n'
          f'{config_path()}, readable only by you.\n')
    c = configparser.ConfigParser(interpolation=None)
    c['screenscraper'] = dict(
        stored(),
        ssid=input('Account name: ').strip(),
        sspassword=getpass.getpass('Password (not shown): '),
        language=input('Language for descriptions, for example en or de [en]: ').strip().lower() or 'en')
    path = config_path()
    os.makedirs(os.path.dirname(path), exist_ok=True)
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, 'w', encoding='utf-8') as f:
        c.write(f)
    if os.name == 'posix':
        os.chmod(path, 0o600)
    print('Saved.')
    if not c['screenscraper'].get('devid') and not find_skyscraper():
        print('\n' + NO_SKYSCRAPER)


def connect():
    """With your account alone Skyscraper does the asking. ScreenScraper answers programs only
    if their author is registered there; whoever has such a developer login can store it as
    devid and devpassword, then this script asks by itself."""
    s = stored()
    for key in ('devid', 'devpassword', 'ssid', 'sspassword'):
        s[key] = os.environ.get('SCREENSCRAPER_' + key.upper(), s.get(key, ''))
    if s['devid'] and s['devpassword']:
        return Scraper(s)
    if not s['ssid'] or not s['sspassword']:
        raise Stop('Your ScreenScraper account is not stored yet. Run: addgame.py --setup')
    program = find_skyscraper()
    if not program:
        raise Stop(NO_SKYSCRAPER)
    return Skyscraper(s, program)


# ---------------------------------------------------------------- ScreenScraper

class Scraper:
    def __init__(self, account):
        self.account = account
        self.last = 0.0

    def hide(self, text):
        """Never show a password, not even inside an address in an error"""
        for key in ('devpassword', 'sspassword', 'devid', 'ssid'):
            for value in {self.account[key], ini_text(self.account[key]), urllib.parse.quote(self.account[key], safe=''), urllib.parse.quote_plus(self.account[key])}:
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

    def by_file(self, kind, name, content):
        sums = {'crc': f'{zlib.crc32(content):08X}', 'md5': hashlib.md5(content).hexdigest(), 'sha1': hashlib.sha1(content).hexdigest()}
        r = self.ask('jeuInfos.php', systemeid=SYSTEMS[kind][0], romtype='rom', romnom=name, romtaille=len(content), **sums)
        return real_game(r and r.get('jeu'))

    def by_title(self, kind, title):
        r = self.ask('jeuRecherche.php', systemeid=SYSTEMS[kind][0], recherche=title)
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

    def picture(self, media, width):
        return self.fetch(media['url'] + ('&' if '?' in media['url'] else '?') + f'maxwidth={width}')[0]


# ---------------------------------------------------------------- Skyscraper

NO_SKYSCRAPER = ('One more thing is needed: the free program Skyscraper, which asks ScreenScraper with your account.\n'
                 'Download the AppImage from https://github.com/Gemba/skyscraper/releases and put it next to\n'
                 'addgame.py. Or install Skyscraper as described there.')


def find_skyscraper():
    if os.environ.get('SKYSCRAPER'):
        return os.environ['SKYSCRAPER']
    here = os.path.dirname(os.path.abspath(__file__))
    beside = [f for f in sorted(glob.glob(os.path.join(glob.escape(here), 'Skyscraper*'))) if os.path.isfile(f) and re.search(r'(Skyscraper|\.AppImage|\.exe)$', f)]
    return beside[-1] if beside else shutil.which('Skyscraper')


def ini_text(text):
    """For a quoted value in an ini file as Qt reads it: anything unusual becomes \\x and its number"""
    out, after_number = '', False
    for c in text:
        plain = c.isascii() and (c.isalnum() or c in ' !#$%&()*+,-./:;<=>?@[]^_`{|}~') and not (after_number and c in string.hexdigits)
        out += c if plain else ''.join(f'\\x{int.from_bytes(u, "little"):x}' for u in in_pairs(c.encode('utf-16-le')))
        after_number = not plain
    return out


def in_pairs(data):
    return [data[i:i + 2] for i in range(0, len(data), 2)]


class Skyscraper:
    """Lets Skyscraper look up one game in a folder of its own and reads what it has collected.
    Returns games in the form that ScreenScraper itself uses."""
    KINDS = {'wheel': 'wheel', 'cover': 'box-2D', 'screenshot': 'ss'}

    def __init__(self, account, program):
        self.account = account
        self.program = program
        self.regions, self.languages = ['eu'], ['en']

    def hide(self, text):
        for value in (self.account['sspassword'], ini_text(self.account['sspassword'])):
            text = text.replace(value, '***')
        return text

    def by_file(self, kind, name, content):
        return self.look_up(kind, name, content)

    def by_title(self, kind, title):
        # For an empty file Skyscraper asks for the name alone
        return self.look_up(kind, fat_name(title) + SYSTEMS[kind][2][0], b'')

    def picture(self, media, width):
        return media['data']

    def look_up(self, kind, name, content):
        stem, ext = os.path.splitext(name)
        if ext.lower() == '.agb':
            name = stem + '.gba'        # Skyscraper does not know the other ending
        with tempfile.TemporaryDirectory(prefix='retropod-') as tmp:
            roms, cache, config = (os.path.join(tmp, n) for n in ('roms', 'cache', 'config.ini'))
            os.mkdir(roms)
            os.mkdir(cache)
            with open(os.path.join(roms, name), 'wb') as f:
                f.write(content)
            # The login goes into a file: other users could see it on the command line
            with os.fdopen(os.open(config, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600), 'w', encoding='ascii') as f:
                f.write(f'[main]\nunattend="true"\nhints="false"\nregionFromFilename="off"\n'
                        f'regionPrios="{",".join(self.regions)}"\nlangPrios="{",".join(self.languages)}"\n'
                        'cacheMarquees="false"\ncacheTextures="false"\n'
                        f'[screenscraper]\nuserCreds="{ini_text(self.account["ssid"] + ":" + self.account["sspassword"])}"\n')
            env = dict(os.environ)
            if not shutil.which('fusermount3') and not shutil.which('fusermount'):
                env['APPIMAGE_EXTRACT_AND_RUN'] = '1'
            # -m 0: ScreenScraper has recognised the file, so the names need not be alike
            command = [self.program, '-c', config, '-p', SYSTEMS[kind][1], '-s', 'screenscraper', '-m', '0', '-i', roms, '-g', roms, '-d', cache]
            try:
                r = subprocess.run(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env, timeout=600)
            except subprocess.TimeoutExpired:
                raise Stop('ScreenScraper does not answer. Try again later.') from None
            except OSError as e:
                hint = f' Make it executable: chmod +x "{self.program}"' if isinstance(e, PermissionError) else ''
                raise Stop(f'Skyscraper does not start: {e.strerror}.{hint}') from None
            text = self.hide(re.sub(r'\x1b\[[\d;]*m', '', r.stdout.decode('utf-8', 'replace')))
            if 'ScreenScraper login error' in text:
                raise Stop('ScreenScraper refuses the login. Check it with --setup.')
            game = self.collected(cache)
            if game:
                return game
            if 'request limit has been' in text:
                raise Stop('Your ScreenScraper quota for today is used up. Try again tomorrow.')
            if 'is currently closed' in text or 'blacklisted' in text:
                raise Stop('ScreenScraper is closed or too busy right now. Try again later.')
            if 'Retrying request' in text or 'returned invalid / empty' in text or 'invalid / empty ScreenScraper' in text:
                raise Stop('ScreenScraper cannot be reached or gives no proper answer. Try again later.')
            if r.returncode or 'run completed' not in text:
                raise Stop('Skyscraper has failed:\n' + '\n'.join(text.strip().splitlines()[-6:]))
            return None

    def collected(self, cache):
        path = os.path.join(cache, 'db.xml')
        if not os.path.exists(path):
            return None
        found = {}
        for r in xml.etree.ElementTree.parse(path).getroot().iter('resource'):
            found[r.get('type')] = r.text or ''
        if not found.get('title'):
            return None
        medias = []
        for kind, name in self.KINDS.items():
            file = os.path.join(cache, found.get(kind) or '?')
            if os.path.isfile(file):
                with open(file, 'rb') as f:
                    medias.append({'type': name, 'url': kind, 'data': f.read()})
        return {
            'noms': [{'text': found['title']}],
            'editeur': {'text': found.get('publisher') or found.get('developer', '')},
            'dates': [{'text': found.get('releasedate', '')}],
            'synopsis': [{'text': found.get('description', '')}],
            'medias': medias,
        }


# ---------------------------------------------------------------- reading answers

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

def read_game(path, wanted):
    """Returns file name and content; takes a single game out of a zip file"""
    if path.lower().endswith('.zip') and wanted != 'NEOGEO':
        known = tuple(e for kind, (*_, ext) in SYSTEMS.items() for e in ext if kind != 'NEOGEO')
        with zipfile.ZipFile(path) as z:
            names = z.namelist()
            # A Neo Geo game is a zip with one file per chip, such as 201-p1.p1, 201-m1.m1, 201-c1.c1
            chips = {m[1] for m in (re.search(r'[-_.]e?([pmcsv])g?\d', n.lower()) for n in names) if m}
            if not wanted and {'p', 'm', 'c'} <= chips:
                return read_game(path, 'NEOGEO')
            names = [n for n in names if n.lower().endswith(known)]
            if len(names) != 1:
                raise Problem(f'the zip file holds {len(names)} games; unpack it first')
            return os.path.basename(names[0].replace('\\', '/')), z.read(names[0])
    with open(path, 'rb') as f:
        return os.path.basename(path), f.read()


def system_of(name, content, wanted):
    if wanted:
        return wanted
    if name.lower().endswith(SYSTEMS['PICO8'][2]):
        return 'PICO8'
    ext = os.path.splitext(name)[1].lower()
    if ext == '.bin' and content[0x100:0x104] != b'SEGA':
        raise Problem('a .bin file can be many things; name the type, for example --type GENESIS')
    for kind, (*_, exts) in SYSTEMS.items():
        if ext in exts:
            return kind
    raise Problem(f'files ending in "{ext}" are not supported. Known: ' + ' '.join(e for *_, x in SYSTEMS.values() for e in x))


# ---------------------------------------------------------------- PICO-8 cartridges

PALETTE = bytes.fromhex(
    '0000001d2b537e2553008751ab52365f574fc2c3c7fff1e8ff004dffa300ffec2700e43629adff83769cff77a8ffccaa'
    '291814111d35422136125359742f2949333ba28879f3ef7dbe1250ff6c24a8e72e00b54e065ab5754665ff6e59ff9d81')


def read_png(data):
    """Size and RGBA rows of an ordinary PNG file, with nothing but Python"""
    if data[:8] != b'\x89PNG\r\n\x1a\n':
        raise Problem('this is not a PNG file')
    at, packed, head = 8, b'', None
    while at + 8 <= len(data):
        size, kind = int.from_bytes(data[at:at + 4], 'big'), data[at + 4:at + 8]
        body = data[at + 8:at + 8 + size]
        if kind == b'IHDR':
            head = body
        elif kind == b'IDAT':
            packed += body
        at += 12 + size
    if not head or head[8:] != b'\x08\x06\x00\x00\x00':
        raise Problem('this picture is not a PICO-8 cartridge')
    w, h = int.from_bytes(head[:4], 'big'), int.from_bytes(head[4:8], 'big')
    if (w, h) != (160, 205):
        raise Problem('this picture is not a PICO-8 cartridge')
    try:
        raw = zlib.decompress(packed)
    except zlib.error:
        raise Problem('the file is damaged') from None
    n, rows, above = w * 4, [], bytes(w * 4)
    if len(raw) < (n + 1) * h:
        raise Problem('the file is damaged')
    for y in range(h):
        mode, row = raw[y * (n + 1)], bytearray(raw[y * (n + 1) + 1:(y + 1) * (n + 1)])
        for i in range(n):
            a, b, c = row[i - 4] if i > 3 else 0, above[i], above[i - 4] if i > 3 else 0
            if mode == 1:
                row[i] = row[i] + a & 255
            elif mode == 2:
                row[i] = row[i] + b & 255
            elif mode == 3:
                row[i] = row[i] + (a + b) // 2 & 255
            elif mode == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                row[i] = row[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c) & 255
        rows.append(bytes(row))
        above = rows[-1]
    return w, h, rows


def make_png(w, h, rows):
    def chunk(kind, body):
        return len(body).to_bytes(4, 'big') + kind + body + zlib.crc32(kind + body).to_bytes(4, 'big')
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', w.to_bytes(4, 'big') + h.to_bytes(4, 'big') + b'\x08\x02\x00\x00\x00')
            + chunk(b'IDAT', zlib.compress(b''.join(b'\0' + r for r in rows), 9)) + chunk(b'IEND', b''))


def unpack_code(d, enough=2000):
    """The start of a cartridge's program: plain, or packed in the old or the new way"""
    if d[:4] == b':c:\0':
        letters = b'\n 0123456789abcdefghijklmnopqrstuvwxyz!#%(){}[]<>+=/*:;.,~_'
        out, at, size = bytearray(), 8, d[4] << 8 | d[5]
        while len(out) < min(size, enough) and at + 1 < len(d):
            c = d[at]
            at += 1
            if c == 0:
                out.append(d[at])
                at += 1
            elif c <= 0x3b:
                out.append(letters[c - 1])
            else:
                back, n = (c - 0x3c) * 16 + (d[at] & 15), (d[at] >> 4) + 2
                at += 1
                if not 0 < back <= len(out):
                    break
                for _ in range(n):
                    out.append(out[-back])
        return bytes(out)
    if d[:4] == b'\0pxa':
        size, at = d[4] << 8 | d[5], 64
        table, out = list(range(256)), bytearray()

        def bits(n):
            nonlocal at
            v = 0
            for i in range(n):
                v |= (d[at >> 3] >> (at & 7) & 1) << i
                at += 1
            return v
        try:
            while len(out) < min(size, enough):
                if bits(1):
                    extra = 0
                    while bits(1):
                        extra += 1
                    c = table.pop(bits(4 + extra) + (((1 << extra) - 1) << 4))
                    table.insert(0, c)
                    out.append(c)
                else:
                    width = (5 if bits(1) else 10) if bits(1) else 15
                    back = bits(width) + 1
                    if width == 10 and back == 1:       # plain bytes up to a zero
                        while True:
                            c = bits(8)
                            if not c:
                                break
                            out.append(c)
                        continue
                    n = 3
                    while True:
                        part = bits(3)
                        n += part
                        if part != 7:
                            break
                    if back > len(out):
                        break
                    for _ in range(n):
                        out.append(out[-back])
        except IndexError:
            pass
        return bytes(out)
    return d.split(b'\0')[0]


def read_cart(name, content):
    """Title, author, picture and the cartridge's face, all from the file itself"""
    rows = None
    if name.lower().endswith('.png'):
        w, h, px = read_png(content)
        data = bytes((p[i + 3] & 3) << 6 | (p[i] & 3) << 4 | (p[i + 1] & 3) << 2 | p[i + 2] & 3 for p in px for i in range(0, w * 4, 4))
        code = unpack_code(data[0x4300:0x8000]).decode('latin-1')
        rows = [b''.join(bytes(v & 0xfc | v >> 6 for v in p[i:i + 3]) * 2 for i in range(64, 64 + 512, 4)) for p in px[24:152]]
    else:
        text = content.decode('utf-8', 'replace').replace('\r\n', '\n')
        if not text.startswith('pico-8 cartridge'):
            raise Problem('this is not a PICO-8 cartridge')
        code = (re.search(r'^__lua__\n(.*?)(?=^__\w+__$|\Z)', text, re.M | re.S) or ['', ''])[1]
        label = re.search(r'^__label__\n((?:[0-9a-v]{128}\n){128})', text, re.M)
        if label:
            rows = [b''.join(PALETTE[int(c, 32) * 3:int(c, 32) * 3 + 3] * 2 for c in line) for line in label[1].split()]
    # By custom a program starts with its name and author: "-- star quest", "-- by someone"
    notes = []
    for line in code.splitlines():
        if line.strip() and not line.startswith('--'):
            break
        line = re.sub(r'[^\x20-\x7e]', '', line).strip(' -=*[]').strip()
        if line:
            notes.append(line)
    title = notes[0] if notes and len(notes[0]) <= 40 and not re.match(r'(?i)by\b|v?\d|todo\b|http', notes[0]) else ''
    author = next((m[1].strip() for m in (re.match(r'(?i)(?:\(c\)\s*)?(?:made |written |a game |created )?by:?\s+(.{1,40})$', n) for n in notes[:4]) if m), '')
    if not title:
        title = re.sub(r'-\d+$', '', re.sub(r'(?i)\.p8(\.png)?$', '', name)).replace('_', ' ').replace('-', ' ').strip() or name
    if title.islower() or title.isupper():
        title = string.capwords(title)
    return title, author, make_png(256, 256, [r for r in rows for _ in range(2)]) if rows else None


def add_cart(name, content, card, games, args):
    rom = 'roms/' + name
    if games.find(rom) and not args.force:
        print('  is already in the list. Use --force to add it again.')
        return False
    title, author, picture = read_cart(name, content)
    title = args.title or title
    print(f'  {title}' + (f' ({author})' if author else ''))
    pictures = {f'art/{slug(title)}-pico8-screenshot.png': picture} if picture else {}
    entry = {'title': title, 'publisher': author, 'year': '', 'description': '', 'logo': '', 'type': 'PICO8', 'rom': rom,
             'box': rom if name.lower().endswith('.png') else '', 'screenshot': ''.join(pictures)}
    if args.dry_run:
        print('  not saved (--dry-run)')
        return False
    store(card, games, args, entry, content, pictures)
    return True


def without_header(content, kind):
    """TG16 and SNES files may start with a copier header, which is not part of the game"""
    return content[512:] if kind in ('TG16', 'SNES') and len(content) % 1024 == 512 else content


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


def add_bios(path, card):
    with open(path, 'rb') as f:
        content = f.read()
    os.makedirs(os.path.join(card, 'bios'), exist_ok=True)
    write(os.path.join(card, 'bios', 'neogeo.zip'), content)
    print('  is the BIOS that Neo Geo games need. Copied to the bios folder.')


def store(card, games, args, entry, content, pictures):
    # Files first, the list last: an interrupted run never leaves an entry without its files
    for folder in ('roms', 'art'):
        os.makedirs(os.path.join(card, folder), exist_ok=True)
    rom = entry['rom']
    target = os.path.join(card, rom)
    if not (os.path.exists(target) and os.path.getsize(target) == len(content) and open(target, 'rb').read() == content):
        if os.path.exists(target) and not args.force:
            raise Problem(f'the card already has a different file {rom}. Rename yours, or replace it with --force.')
        write(target, content)
    for file, data in pictures.items():
        write(os.path.join(card, file), data)
    games.put(entry)
    games.save()


def add(path, card, games, connection, args):
    if os.path.basename(path).lower() == 'neogeo.zip':
        if not args.dry_run:
            add_bios(path, card)
        return False
    name, content = read_game(path, args.type)
    kind = system_of(name, content, args.type)
    name = fat_name(name)
    if kind == 'PICO8':
        return add_cart(name, content, card, games, args)
    scraper = connection()
    rom = 'roms/' + name
    if games.find(rom) and not args.force:
        print('  is already in the list. Use --force to look it up again.')
        return False

    stem = os.path.splitext(name)[0]
    title = args.title or re.sub(r'\s*[(\[][^)\]]*[)\]]', '', stem).replace('_', ' ').strip() or stem
    tags = ' '.join(re.findall(r'[(\[]([^)\]]*)[)\]]', stem)).lower()
    regions = [r for r, word in REGION_TAGS if re.search(rf'\b{word}\b', tags)]
    regions += [r for r in (args.region or ['eu', 'us', 'wor', 'ss', 'uk', 'jp']) if r not in regions]
    languages = [args.language or scraper.account.get('language') or 'en', 'en']
    scraper.regions, scraper.languages = regions, languages

    game = None
    if not args.title:
        game = scraper.by_file(kind, name, without_header(content, kind))
    if not game:
        game = scraper.by_title(kind, title)
        if game:
            print('  found by its name, not by its content: please check that it is the right game')
    if not game and not args.anyway:
        raise Problem(f'ScreenScraper does not know this file or a game called "{title}".\n'
                      '  Try --title "Exact Name", or --anyway to add it without pictures.')
    game = game or {}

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
            data = scraper.picture(media, width)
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

    store(card, games, args, entry, content, pictures)
    if kind == 'NEOGEO' and not os.path.exists(os.path.join(card, 'bios', 'neogeo.zip')):
        print('  needs the Neo Geo BIOS, too: addgame.py neogeo.zip copies it to the card')
    return True


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('files', nargs='*', metavar='FILE', help='game files, also inside a zip')
    p.add_argument('--setup', action='store_true', help='store your ScreenScraper account')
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
        account = []

        def connection():       # only when a game needs it
            if not account:
                account.append(connect())
            return account[0]
        for path in args.files:
            print(os.path.basename(path))
            try:
                added += add(path, card, games, connection, args)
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

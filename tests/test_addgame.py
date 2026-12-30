"""python3 tests/test_addgame.py: runs tools/addgame.py against a pretend ScreenScraper
and a pretend Skyscraper. Needs PyYAML."""
import http.server
import json
import os
import struct
import subprocess
import sys
import tempfile
import threading
import unittest
import urllib.parse
import zipfile
import zlib

import yaml

TOOL = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools', 'addgame.py')
SECRET = {'SCREENSCRAPER_DEVID': 'dev', 'SCREENSCRAPER_DEVPASSWORD': 'p&ss wörd/1', 'SCREENSCRAPER_SSID': 'me', 'SCREENSCRAPER_SSPASSWORD': 'my+secret?'}
GBA = b'\x00' * 1000 + b'gba game'
PCE = b'H' * 512 + b'p' * 8192


def content(path):
    with open(path, 'rb') as f:
        return f.read()


def png(w, h):
    chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress((b'\0' + b'\x80' * (3 * w)) * h)) + chunk(b'IEND', b'')


# Behaves like Skyscraper 3.21 as far as addgame.py sees it
SKYSCRAPER = r'''#!%s
import configparser, os, sys
a = dict(zip(sys.argv[1::2], sys.argv[2::2]))
c = configparser.ConfigParser(interpolation=None)
c.read(a['-c'])
assert os.stat(a['-c']).st_mode & 0o77 == 0 and 'secret' not in ' '.join(sys.argv)
assert a['-s'] == 'screenscraper' and os.listdir(a['-d']) == []
rom, = os.listdir(a['-i'])
size = os.path.getsize(os.path.join(a['-i'], rom))
with open(os.environ['SEEN'], 'a') as f:
    print(a['-p'], rom, size, c['main']['regionPrios'], c['main']['langPrios'], file=f)
if c['screenscraper']['userCreds'] != r'"me:my+secret?\xe4b"'.replace('b"', r'\x62"'):
    print('\x1b[0;31mScreenScraper login error! Please verify', c['screenscraper']['userCreds'])
elif rom.startswith('Quota'):
    print('Your daily ScreenScraper request limit has been reached, exiting nicely...')
elif rom.startswith('Down'):
    print('Retrying request with timeout of 60ds...')
elif rom.startswith('Crash'):
    print('Bummer! my+secret?\xe4b')
    sys.exit(1)
elif rom.startswith('Star Quest'):
    os.makedirs(a['-d'] + '/covers/screenscraper')
    with open(a['-d'] + '/covers/screenscraper/1', 'wb') as f:
        f.write(b'\xff\xd8\xffjpeg')
    with open(a['-d'] + '/db.xml', 'w', encoding='utf-8') as f:
        f.write('<?xml version="1.0" encoding="UTF-8"?><resources>' + ''.join(
            f'<resource id="1" type="{t}" source="screenscraper" timestamp="1">{v}</resource>' for t, v in (
                ('title', 'Star Quest &amp;amp; "Friends"'), ('releasedate', '20020501'), ('publisher', 'Gr\xf6\xdfe GmbH'),
                ('description', 'One\n\nTwo'), ('cover', 'covers/screenscraper/1'), ('wheel', 'wheels/none'))) + '</resources>')
print('---- Resource gathering run completed! YAY! ----')
'''


class Server(http.server.BaseHTTPRequestHandler):
    seen = []

    def log_message(self, *_):
        pass

    def reply(self, code, data, kind='application/json'):
        self.send_response(code)
        self.send_header('Content-Type', kind)
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        page, _, query = self.path.partition('?')
        q = dict(urllib.parse.parse_qsl(query))
        Server.seen.append((page, q))
        base = f'http://127.0.0.1:{self.server.server_port}'
        if page == '/media.php':
            if q.get('m') == 'gone':
                return self.reply(404, b'NOMEDIA')
            return self.reply(200, b'\xff\xd8\xff' + b'j' * 50 if q['m'] == 'box' else png(30, 20), 'image/x')
        if q.get('devpassword') != SECRET['SCREENSCRAPER_DEVPASSWORD'] or q.get('sspassword') != SECRET['SCREENSCRAPER_SSPASSWORD']:
            return self.reply(403, ('Erreur de login ' + q.get('devpassword', '')).encode())
        game = {
            'id': '7',
            'noms': [{'region': 'us', 'text': 'Star: Quest'}, {'region': 'eu', 'text': 'Star Quest &amp; "Friends"'}, {'region': 'jp', 'text': 'スター'}],
            'editeur': {'id': '3', 'text': 'Größe GmbH'},
            'dates': [{'region': 'us', 'text': '2001-05-02'}, {'region': 'eu', 'text': '2002'}],
            'synopsis': [{'langue': 'fr', 'text': 'Bonjour'}, {'langue': 'en', 'text': 'Line one: "quoted" # not a comment\r\n\r\n- dash &eacute;\\'}, {'langue': 'de', 'text': 'Fünf'}],
            'medias': [{'type': 'ss', 'url': base + '/media.php?m=ss', 'format': 'png'},
                       {'type': 'wheel', 'region': 'us', 'url': base + '/media.php?m=us'}, {'type': 'wheel', 'region': 'eu', 'url': base + '/media.php?m=eu'},
                       {'type': 'box-2D', 'region': 'eu', 'url': base + '/media.php?m=box'}],
        }
        if page == '/jeuInfos.php':
            if q.get('romnom', '').startswith('Quota'):
                return self.reply(430, 'Votre quota est dépassé'.encode())
            if q.get('romnom', '').startswith('Junk'):
                return self.reply(200, json.dumps({'response': {'jeu': {'noms': [{'text': 'ZZZ(notgame):x'}]}}}).encode())
            if q.get('crc') == f'{zlib.crc32(GBA):08X}' and q['systemeid'] == '12' or q.get('gameid') == '7' or q.get('crc') == f'{zlib.crc32(PCE[512:]):08X}':
                text = json.dumps({'response': {'jeu': game}})
                return self.reply(200, (text[:-3] + '},\n}}').encode() if text.endswith('}}}') else text.encode())
            return self.reply(404, 'Erreur : Rom/Iso/Dossier non trouvée !'.encode())
        if page == '/jeuRecherche.php':
            short = {k: game[k] for k in ('id', 'noms')}
            return self.reply(200, json.dumps({'response': {'jeux': [{'id': '9', 'noms': [{'text': 'Other'}]}, short] if 'uest' in q['recherche'] else [{}]}}).encode())
        self.reply(500, b'?')


class AddGame(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.card, self.src = os.path.join(self.tmp.name, 'GAMES'), os.path.join(self.tmp.name, 'src')
        os.mkdir(self.card)
        os.mkdir(self.src)
        self.list = os.path.join(self.card, 'games.yaml')
        with open(self.list, 'w', encoding='utf-8') as f:
            f.write('# My games\ngames:\n  - title: Old   # keep\n    type: GBA\n    rom: roms/old.gba\n\n  # last comment\n')
        self.server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Server)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        Server.seen = []

    def file(self, name, data):
        path = os.path.join(self.src, name)
        with open(path, 'wb') as f:
            f.write(data)
        return path

    def run_tool(self, *args, **env):
        e = dict(os.environ, SCREENSCRAPER_URL=f'http://127.0.0.1:{self.server.server_port}', XDG_CONFIG_HOME=self.tmp.name, **{**SECRET, **env})
        r = subprocess.run([sys.executable, TOOL, '--card', self.card, *args], capture_output=True, text=True, env=e, timeout=60)
        for secret in (SECRET['SCREENSCRAPER_DEVPASSWORD'], SECRET['SCREENSCRAPER_SSPASSWORD'], urllib.parse.quote(SECRET['SCREENSCRAPER_DEVPASSWORD'], safe='')):
            self.assertNotIn(secret, r.stdout + r.stderr)
            for folder, _, files in os.walk(self.card):
                for f in files:
                    self.assertNotIn(secret.encode(), content(os.path.join(folder, f)))
        return r

    def games(self):
        with open(self.list, encoding='utf-8') as f:
            return yaml.safe_load(f)['games']

    def test_found_by_content(self):
        r = self.run_tool(self.file('Star Quest (Europe).gba', GBA))
        self.assertEqual(r.returncode, 0, r.stderr + r.stdout)
        old, new = self.games()
        self.assertEqual(old['title'], 'Old')
        self.assertEqual(new['title'], 'Star Quest & "Friends"')
        self.assertEqual((new['publisher'], new['year'], new['type'], new['rom']), ('Größe GmbH', 2002, 'GBA', 'roms/Star Quest (Europe).gba'))
        self.assertEqual(new['description'], 'Line one: "quoted" # not a comment\n\n- dash é\\')
        for field in ('logo', 'box', 'screenshot'):
            self.assertTrue(os.path.getsize(os.path.join(self.card, new[field])))
        self.assertTrue(new['box'].endswith('.jpg') and new['logo'].endswith('.png'))
        self.assertIn(('/media.php', {'m': 'eu', 'maxwidth': '480'}), Server.seen)
        text = content(self.list).decode()
        self.assertTrue('# My games' in text and '# keep' in text and '# last comment' in text)
        self.assertEqual(content(os.path.join(self.card, new['rom'])), GBA)

    def test_twice_and_force(self):
        f = self.file('Star Quest (USA).gba', GBA)
        self.run_tool(f)
        self.assertEqual(self.games()[1]['title'], 'Star: Quest')
        self.assertIn('already in the list', self.run_tool(f).stdout)
        self.assertEqual(self.run_tool('--force', '--language', 'de', f).returncode, 0)
        self.assertEqual([g['title'] for g in self.games()], ['Old', 'Star: Quest'])
        self.assertEqual(self.games()[1]['description'], 'Fünf')

    def test_found_by_name_zip_and_header(self):
        z = os.path.join(self.src, 'x.zip')
        with zipfile.ZipFile(z, 'w') as a:
            a.writestr('Star Quest (Japan) [b1].md', b'unknown content')
            a.writestr('readme.txt', 'x')
        r = self.run_tool(z, self.file('whatever.pce', PCE))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertIn('found by its name', r.stdout)
        self.assertEqual([(g['type'], g['rom']) for g in self.games()[1:]], [('GENESIS', 'roms/Star Quest (Japan) [b1].md'), ('TG16', 'roms/whatever.pce')])
        self.assertEqual(self.games()[1]['title'], 'Star Quest & "Friends"')   # not the Japanese name

    def test_all_kinds(self):
        files = [self.file('Star Quest.' + e, b'\1' * 512 + e.encode() * 8192) for e in ('nes', 'sfc', 'smc', 'gb', 'gbc', 'sms', 'gg')]
        r = self.run_tool(*files)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual([g['type'] for g in self.games()[1:]], ['NES', 'SNES', 'SNES', 'GB', 'GBC', 'SMS', 'GG'])
        self.assertEqual([q['systemeid'] for p, q in Server.seen if p == '/jeuInfos.php' and 'romnom' in q], ['3', '4', '4', '9', '10', '2', '21'])

    def test_neogeo_stays_packed(self):
        z, bios = os.path.join(self.src, 'starquest.zip'), self.file('neogeo.zip', b'PK bios')
        with zipfile.ZipFile(z, 'w') as a:
            for n in ('299-p1.p1', '299-s1.s1', '299-m1.m1', '299-v1.v1', '299-c1.c1', '299-c2.c2'):
                a.writestr(n, n)
        r = self.run_tool('--title', 'Star Quest', z)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual((self.games()[1]['type'], self.games()[1]['rom']), ('NEOGEO', 'roms/starquest.zip'))
        self.assertEqual(content(os.path.join(self.card, 'roms/starquest.zip')), content(z))
        self.assertIn('BIOS', r.stdout)
        self.assertEqual(self.run_tool(bios).returncode, 0)
        self.assertEqual(content(os.path.join(self.card, 'bios/neogeo.zip')), b'PK bios')
        self.assertEqual(len(self.games()), 2)

    def test_pico8_needs_no_account(self):
        code = b'-- star quest\n-- by someone\n\nfunction _draw() cls() end\n'
        data = bytes(0x4300) + code + bytes(0x8020 - 0x4300 - len(code))
        px = [bytes(v for d in data[y * 160:y * 160 + 160] for v in (0x40 | d >> 4 & 3, 0x80 | d >> 2 & 3, d & 3, 0xfc | d >> 6)) for y in range(205)]
        chunk = lambda k, d: struct.pack('>I', len(d)) + k + d + struct.pack('>I', zlib.crc32(k + d))
        up = b''.join(b'\2' + bytes(a - b & 255 for a, b in zip(r, px[y - 1] if y else bytes(640))) for y, r in enumerate(px))    # filter "up"
        cart = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 160, 205, 8, 6, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(up)) + chunk(b'IEND', b'')
        text = 'pico-8 cartridge // http://www.pico-8.com\nversion 41\n__lua__\nx=1\n__label__\n' + ('08' * 64 + '\n') * 128 + '__gfx__\n00\n'
        r = self.run_tool(self.file('sq-3.p8.png', cart), self.file('moon_walk-2.p8', text.encode()), self.file('no.p8.png', b'text'), SCREENSCRAPER_SSID='', SCREENSCRAPER_DEVID='')
        self.assertIn('2 added, 1 not added', r.stdout, r.stderr)
        one, two = self.games()[1:]
        self.assertEqual(one, {'title': 'Star Quest', 'publisher': 'someone', 'box': 'roms/sq-3.p8.png', 'screenshot': 'art/star-quest-pico8-screenshot.png', 'type': 'PICO8', 'rom': 'roms/sq-3.p8.png'})
        self.assertEqual(two, {'title': 'Moon Walk', 'screenshot': 'art/moon-walk-pico8-screenshot.png', 'type': 'PICO8', 'rom': 'roms/moon_walk-2.p8'})
        self.assertEqual(content(os.path.join(self.card, one['screenshot']))[16:24], struct.pack('>II', 256, 256))
        self.assertEqual(Server.seen, [])

    def test_unknown(self):
        f = self.file('Nothing.gba', b'zzz')
        r = self.run_tool(f, self.file('Junk.gba', b'abc'), self.file('data.bin', b'abc'), self.file('text.txt', b''))
        self.assertEqual(r.returncode, 1)
        self.assertIn('0 added, 4 not added', r.stdout)
        self.assertEqual(len(self.games()), 1)
        self.assertEqual(self.run_tool('--anyway', f).returncode, 0)
        self.assertEqual(self.games()[1], {'title': 'Nothing', 'type': 'GBA', 'rom': 'roms/Nothing.gba'})

    def test_login_quota_and_dry_run(self):
        f = self.file('Star Quest.gba', GBA)
        r = self.run_tool(f, SCREENSCRAPER_DEVPASSWORD='wrong')
        self.assertEqual(r.returncode, 2)
        self.assertIn('refuses the login', r.stderr)
        self.assertNotIn('wrong', r.stderr)
        self.assertIn('quota', self.run_tool(self.file('Quota.gba', b'q')).stderr)
        self.run_tool('--dry-run', f)
        self.assertEqual(os.listdir(self.card), ['games.yaml'])

    def test_list_shapes(self):
        f = self.file('Star Quest.gba', GBA)
        for text, before in (('', 0), ('games:\n', 0), ('games: []\n', 0), ('- {title: A, rom: roms/a.gba}\n- title: B\n  rom: "roms/b.gba"\n', 2),
                             ('games:\n- title: A\n  rom: roms/a.gba\nother: 1\n', 1), ('games:\n    - rom: roms/a.gba\n      description: |\n        text\n        - no item\n', 1)):
            with open(self.list, 'w') as h:
                h.write(text)
            r = self.run_tool('--force', f)
            self.assertEqual(r.returncode, 0, text + r.stderr)
            data = yaml.safe_load(content(self.list))
            games = data['games'] if isinstance(data, dict) else data
            self.assertEqual(len(games), before + 1, text)
            self.assertEqual(games[-1]['rom'], 'roms/Star Quest.gba')

    def skyscraper(self, *args, **env):
        program, self.seen = os.path.join(self.tmp.name, 'Skyscraper'), os.path.join(self.tmp.name, 'seen')
        with open(program, 'w', encoding='utf-8') as f:
            f.write(SKYSCRAPER % sys.executable)
        os.chmod(program, 0o700)
        return self.run_tool(*args, **{'SCREENSCRAPER_DEVID': '', 'SCREENSCRAPER_DEVPASSWORD': '', 'SCREENSCRAPER_SSPASSWORD': 'my+secret?äb',
                                       'SKYSCRAPER': program, 'SEEN': self.seen, 'PYTHONIOENCODING': 'utf-8', **env})

    def test_account_only(self):
        f = self.file('Star Quest (USA).agb', GBA)
        r = self.skyscraper('--language', 'de', f, self.file('Star Quest.pce', PCE))
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        self.assertEqual(self.games()[1], {'title': 'Star Quest & "Friends"', 'publisher': 'Größe GmbH', 'year': 2002, 'description': 'One\n\nTwo',
                                           'box': 'art/star-quest-friends-gba-box.jpg', 'type': 'GBA', 'rom': 'roms/Star Quest (USA).agb'})
        self.assertIn('no picture for: logo, screenshot', r.stdout)
        self.assertEqual(content(self.seen).decode().splitlines(), [
            f'gba Star Quest (USA).gba {len(GBA)} "us,eu,wor,ss,uk,jp" "de,en"', 'pcengine Star Quest.pce 8192 "eu,us,wor,ss,uk,jp" "de,en"'])
        self.assertEqual(Server.seen, [])

    def test_account_only_by_name(self):
        r = self.skyscraper('--title', 'Star Quest', self.file('x.md', b'?'))
        self.assertIn('found by its name', r.stdout)
        self.assertEqual(self.games()[1]['rom'], 'roms/x.md')
        self.assertTrue(content(self.seen).startswith(b'megadrive Star Quest.md 0 '))
        self.assertEqual(self.skyscraper(self.file('Nothing.gba', b'zzz')).returncode, 1)

    def test_account_only_trouble(self):
        for name, env, text in (('Star Quest.gba', {'SCREENSCRAPER_SSPASSWORD': 'my+secret?no'}, 'refuses the login'), ('Quota.gba', {}, 'quota'),
                                ('Down.gba', {}, 'cannot be reached'), ('Crash.gba', {}, 'Bummer! ***'), ('Star Quest.gba', {'SKYSCRAPER': '/nowhere'}, 'does not start'),
                                ('Star Quest.gba', {'SKYSCRAPER': '', 'PATH': '/nowhere'}, 'releases'), ('Star Quest.gba', {'SCREENSCRAPER_SSID': ''}, '--setup')):
            r = self.skyscraper(self.file(name, GBA), **env)
            self.assertEqual(r.returncode, 2, r.stdout)
            self.assertIn(text, r.stderr)
            self.assertNotIn('secret', r.stdout + r.stderr)
        self.assertEqual(os.listdir(self.card), ['games.yaml'])


if __name__ == '__main__':
    unittest.main()

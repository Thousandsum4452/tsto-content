"""Makes folders like a Vita's with small made-up packages, lets arrange() work on them and looks at what is where."""
import io, os, shutil, subprocess, sys, tempfile, zipfile, zlib

CLI = sys.argv[1]
INDEX = 'DLCIndex-v4_69_TEST-r1-AAAA.zip'
checks = failed = 0

def check(what, good):
    global checks, failed
    checks += 1
    if not good: failed += 1; print('FAILED:', what)

def zipped(files):
    b = io.BytesIO()
    with zipfile.ZipFile(b, 'w', zipfile.ZIP_DEFLATED) as z:
        for name, data in files: z.writestr(name, data)
    return b.getvalue()

def package(name): return zipped([('0', b'BGrm ' + name.encode() * 5), ('1', zipped([('x', os.urandom(900))]))])
def crc(data): return zipfile.ZipFile(io.BytesIO(data)).getinfo('0').CRC

# group, file, tier, language, does the game on the Vita use it?
LIST = [('G1', 'Menu-iphone-r1-AA', 'iphone', 'all', True), ('G1', 'Game-25-r1-BB', '25', 'all', True), ('G2', 'Shadows-25-r2-CC', '25', 'all', True),
        ('G2', 'Shadows-100-r2-CC', '100', 'all', False), ('G3', 'Text-en-r3-DD', 'all', 'en', True), ('G3', 'Text-fr-r3-DD', 'all', 'fr', False),
        ('G4', 'Same-25-r4-EE', '25', 'all', True), ('G5', 'Same-25-r4-EE', '25', 'all', True)]
PACK = {(g, f): package(g + f) for g, f, *_ in LIST}
XML = '<X>' + ''.join(f'<Package platform="all" unzip="false" tier="{t}"><FileName val="{g}:{f}.zip" /><IndexFileCRC val="{crc(PACK[g, f])}" />'
                      f'<UncompressedFileSize val="1" /><Language val="{l}" /></Package>' for g, f, t, l, _ in LIST) + '</X>'
MASTER = zipped([('DLCIndex.xml', f'<X><IndexFile index="dlc:{INDEX}" version="4.69.0" /></X>')])
OURS = zipped([('index.xml', XML)])
USED = [(g, f) for g, f, _, _, u in LIST if u]

class Card:
    def __init__(self):
        self.top = tempfile.mkdtemp(); self.data = self.top + '/tsto-vita'; os.mkdir(self.data)
    def put(self, where, data):
        p = os.path.join(self.top, where); os.makedirs(os.path.dirname(p), exist_ok=True); open(p, 'wb').write(data)
    def run(self, how='move', *more):
        o = subprocess.run([CLI, self.data, how, *more], capture_output=True, text=True)
        if o.returncode or 'BAD' in o.stdout: check('runs: ' + o.stderr[-1500:] + o.stdout, False)
        first, *names = o.stdout.strip().split('\n'); w = first.split()
        r = dict(zip(w[::2], map(int, w[1::2]))); r['names'] = [n[2:] for n in names]; return r
    def files(self):
        return {os.path.relpath(os.path.join(d, f), self.top) for d, _, fs in os.walk(self.top) for f in fs if f.endswith('.zip')}
    def read(self, where): return open(os.path.join(self.top, where), 'rb').read()
    def has(self, where): return os.path.exists(os.path.join(self.top, where))
    def indexes(self): self.put('tsto-vita/DLCIndex.zip', MASTER); self.put('tsto-vita/' + INDEX, OURS)
    def close(self): shutil.rmtree(self.top)

RIGHT = {f'tsto-vita/dlc/{g}/{f}.zip' for g, f in USED}

# 1. everything in one heap, and once more
c = Card(); c.indexes()
for g, f, *_ in LIST:
    c.put(f'tsto-vita/heap/{g if f.startswith("Same") else "all"}/{f}.zip', PACK[g, f])
r = c.run('look'); before = c.files()
check('looking moves nothing', all('/dlc/' not in p for p in before))
check('looking counts', (r['end'], r['total'], r['moved'], r['missing'], r['not_used']) == (0, 6, 6, 0, 2))
r = c.run()
check('all moved', r['moved'] == 6 and r['missing'] == 0 and RIGHT <= c.files())
check('two packages with one name: each in its own folder', all(c.read(f'tsto-vita/dlc/{g}/Same-25-r4-EE.zip') == PACK[g, 'Same-25-r4-EE'] for g in ('G4', 'G5')))
check('indexes moved', c.has('tsto-vita/dlc/DLCIndex.zip') and c.has('tsto-vita/dlc/' + INDEX))
check('files that are not used stay', c.has('tsto-vita/heap/all/Shadows-100-r2-CC.zip') and c.has('tsto-vita/heap/all/Text-fr-r3-DD.zip'))
check('empty folders are gone', not c.has('tsto-vita/heap/G4'))
check('no list of missing files', not c.has('tsto-vita/missing-content.txt'))
r = c.run(); check('again: nothing to do', r['in_place'] == 6 and r['moved'] == 0 and r['missing'] == 0)
c.close()

# 2. beside the data folder; other names there are left alone; capital letters
c = Card(); c.put('My TSTO dlc/a/b/dlcindex.ZIP', MASTER); c.put('My TSTO dlc/' + INDEX, OURS)
for g, f in USED: c.put(f'My TSTO dlc/{g}/{f.upper()}.zip', PACK[g, f])
c.put('holiday/Game-25-r1-BB.zip', b'mine')
r = c.run(); check('found beside it', r['moved'] == 6 and RIGHT <= c.files() and r['missing'] == 0)
check('another folder is not looked into', c.read('holiday/Game-25-r1-BB.zip') == b'mine')
c.close()

# 3. damaged, second copies, another size, unpacked by the game
c = Card(); c.indexes(); good = PACK['G1', 'Game-25-r1-BB']
c.put('tsto-vita/dlc/G1/Game-25-r1-BB.zip', good[:-300]); c.put('tsto-vita/new/Game-25-r1-BB.zip', good); c.put('tsto-vita/new2/Game-25-r1-BB.zip', good)
c.put('tsto-vita/dlc/G1/Menu-iphone-r1-AA.zip', PACK['G3', 'Text-en-r3-DD'])      # a whole one, under another's name
c.put('tsto-vita/dlc/G2/Shadows-100-r2-CC.zip', PACK['G2', 'Shadows-100-r2-CC'])
c.put('tsto-vita/dlc/wrong/Text-en-r3-DD.zip', PACK['G3', 'Text-en-r3-DD']); c.put('tsto-vita/dlc/G3/Text-en-r3-DD.zip', PACK['G3', 'Text-en-r3-DD'])
c.put('tsto-vita/app/files/dlc/G4/Same-25-r4-EE/0', b'x'); c.put('tsto-vita/app/files/dlc/G4/Same-25-r4-EE/1', b'x')
c.put('tsto-vita/app/files/dlc/G5/Same-25-r4-EE/0', b'x'); c.put('tsto-vita/app/files/dlc/G5/Same-25-r4-EE/1', b'')
r = c.run()
check('a whole copy takes the place of a damaged one', c.read('tsto-vita/dlc/G1/Game-25-r1-BB.zip') == good and c.has('tsto-vita/_damaged/G1/Game-25-r1-BB.zip'))
check('a file under a wrong name counts as damaged', r['damaged'] == 1 and 'G1/Menu-iphone-r1-AA.zip' in r['names'])
check('a second copy stays, the one in place too', r['copies'] == 2 and c.has('tsto-vita/dlc/wrong/Text-en-r3-DD.zip') and c.has('tsto-vita/dlc/G3/Text-en-r3-DD.zip'))
check('another size is told', r['other_size'] == 1 and 'G2/Shadows-25-r2-CC.zip' in r['names'])
check('unpacked ones are there, half unpacked ones are not', r['installed'] == 1 and 'G5/Same-25-r4-EE.zip' in r['names'])
check('the sums', r['in_place'] + r['moved'] + r['installed'] + r['missing'] == r['total'] and r['missing'] == 3)
check('missing-content.txt', c.read('tsto-vita/missing-content.txt').decode().split() == r['names'])
c.close()

# 4. no indexes, a damaged one, nothing at all, stopped
c = Card(); check('an empty card', c.run()['end'] == 2)
c.put('tsto-vita/DLCIndex.zip', MASTER); check('no index of 4.69', c.run()['end'] == 3)
c.put('tsto-vita/dlc/' + INDEX, OURS[:-60]); check('a damaged index', c.run()['end'] == 3)
c.put('tsto-vita/x/' + INDEX, OURS); r = c.run(); check('a whole index takes its place', r['end'] == 0 and r['missing'] == 6 and c.read('tsto-vita/dlc/' + INDEX) == OURS)
for g, f in USED: c.put(f'tsto-vita/in/{g}/{f}.zip', PACK[g, f])
n = len(c.files())
for left in range(0, 24, 3):
    check('stopped: no file is lost', c.run('move', str(left))['end'] in (0, 1) and len(c.files()) == n)
check('and it goes on afterwards', c.run()['missing'] == 0)
c.close()

# 5. rubbish that is called .zip
c = Card(); c.indexes()
for i, d in enumerate((b'', b'PK', b'PK\5\6' + b'\0' * 18, b'PK\5\6' + b'\xff' * 18, os.urandom(3000), good[:40] + good[-200:])): c.put(f'tsto-vita/r{i}/Game-25-r1-BB.zip', d)
r = c.run(); check('rubbish is no package', r['end'] == 0 and r['missing'] == 6 and r['damaged'] == 1)
c.close()
print(f'{checks} checks, {failed} failed'); sys.exit(failed > 0)

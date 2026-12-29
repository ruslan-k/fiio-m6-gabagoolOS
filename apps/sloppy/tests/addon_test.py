"""Good and hostile packs for addon_test.c. argv: the test program, a work folder, tools/make-addon.py's folder."""
import hashlib, io, json, os, pathlib, struct, subprocess, sys, zipfile
prog, work, tools = sys.argv[1], pathlib.Path(sys.argv[2]), sys.argv[3]
sys.path.insert(0, tools)
make = __import__('make-addon').make
card = work / 'card'; card.mkdir()
OK, NOTONE, KIND, FILES, DAMAGED, SPACE, CARD, MANY, STOPPED = range(9)
def run(*a): return subprocess.run([prog, str(card), *map(str, a)], capture_output=True, text=True, check=True).stdout.strip()
def tree(): return sorted(str(p.relative_to(card)) for p in card.rglob('*') if p.is_file())
def folder(name, man, files):
    d = work / name; d.mkdir(exist_ok=True)
    for p in d.iterdir(): p.unlink()
    (d / 'addon.json').write_text(json.dumps(man), encoding='utf-8')
    for k, v in files.items(): (d / k).write_bytes(v)
    p = work / (name + '.gbaddon'); p.write_bytes(make(d)[1]); return p
base = dict(id='someone.night-trains', type='wallpapers', name='Night trains', author='Someone', version='1.0', about='Two photos.')
pics = {'a train.jpg': os.urandom(50000), 'b.png': b'same ' * 9000, 'preview.jpg': b'small'}
good = folder('good', base, pics)
assert run('install', good) == '0'
D = '.rockbox/gabagool/addons/someone.night-trains/'
assert tree() == sorted(D + n for n in [*pics, 'addon.json'])
assert all((card / D / n).read_bytes() == v for n, v in pics.items())
assert run('list') == 'someone.night-trains|1|Night trains|Someone|1.0|Two photos.|%d|3|2' % sum(map(len, pics.values()))
# a newer one takes its place whole; a cut anywhere in the change leaves the old or the new, never neither
two = folder('two', dict(base, version='1.1'), {'c.jpg': os.urandom(9000)})
for cut in (1, 2, 3):
    assert run('install', good) == '0'
    run('install', two, cut); run('boot')
    names = sorted(p.name for p in (card / D).iterdir())
    assert names == (['a train.jpg', 'addon.json', 'b.png', 'preview.jpg'] if cut < 3 else ['addon.json', 'c.jpg']), (cut, names)
    assert [p.name for p in (card / D).parent.iterdir()] == ['someone.night-trains']
assert run('install', two) == '0' and '|1.1|' in run('list')
before = tree()
# hostile ones: refused, and the card as it was
count = [0]
def raw(files, man=None, zipped=None, mark=b'GBADDON1', edit=None, tail=b'', method=zipfile.ZIP_DEFLATED):
    z = io.BytesIO()
    with zipfile.ZipFile(z, 'w', method) as f:
        for n, d in (zipped if zipped is not None else files): f.writestr(zipfile.ZipInfo(n), d, method)
    m = dict(base, files=[dict(name=n, size=len(d), sha256=hashlib.sha256(d).hexdigest()) for n, d in files])
    if man: man(m)
    t = m if isinstance(m, bytes) else json.dumps(m).encode()
    if edit: t = edit(t)
    count[0] += 1; p = work / ('bad%d.gbaddon' % count[0]); p.write_bytes(mark + struct.pack('<I', len(t)) + t + z.getvalue() + tail); return p
pic = [('x.jpg', b'x' * 100)]
def setk(k, v): return lambda m: m.__setitem__(k, v)
def setf(k, v): return lambda m: m['files'][0].__setitem__(k, v)
bad = {
    'an update': (raw(pic, mark=b'GBUPDATE'), NOTONE), 'a longer list': (raw(pic, zipped=pic + [('y.jpg', b'y')]), DAMAGED),
    'a wrong hash': (raw(pic, setf('sha256', '0' * 64)), DAMAGED), 'a short hash': (raw(pic, setf('sha256', 'ab')), FILES),
    'a size too big': (raw(pic, setf('size', 101)), DAMAGED), 'a size past the cap': (raw(pic, setf('size', 9 << 20)), FILES),
    'a size past 32 bits': (raw(pic, setf('size', 1 << 40)), NOTONE), 'an empty file': (raw([('x.jpg', b'')]), FILES),
    'bytes after it': (raw(pic, tail=b'more'), DAMAGED), 'no files': (raw([]), NOTONE),
    'an app': (raw(pic, setk('type', 'app')), KIND), 'no kind': (raw(pic, setk('type', '')), KIND),
    'only a preview': (raw([('preview.jpg', b'x')]), FILES), 'a theme with no theme': (raw(pic, setk('type', 'theme')), FILES),
    'a gif wallpaper': (raw([('x.gif', b'x')]), FILES), 'not json': (raw(pic, edit=lambda t: t[:-9]), NOTONE),
    'nested far down': (raw(pic, edit=lambda t: t[:-1] + b',"z":' + b'[' * 5000 + b']' * 5000 + b'}'), NOTONE),
    'two of one name': (raw([('x.jpg', b'x'), ('X.JPG', b'x')]), FILES), 'too many': (raw([('p%02d.jpg' % i, b'x') for i in range(65)]), FILES),
    'a name with a zero in it': (raw(pic, setf('name', 'x\0.jpg')), NOTONE),
    'grows too far': (raw([('x.jpg', bytes(8 << 20))]), DAMAGED), 'a long manifest': (raw(pic, setk('about', 'x' * 40000)), NOTONE),
}
for n in ('../x.jpg', '/etc/x.jpg', 'a/x.jpg', '..jpg', '.x.jpg', 'x.jpg.', 'x.jpg ', 'x.sh', 'x', 'addon.json', 'ADDON.JSON', 'a\\x.jpg', 'x\n.jpg', 'é.jpg', 'x' * 80 + '.jpg'):
    bad['a file named %r' % n] = (raw(pic, setf('name', n), zipped=[(n, pic[0][1])]), FILES)
for n in ('../x', 'a/b', '.new-x', 'ab', 'x' * 41, 'Upper.case', 'a..b', 'a.', '', 'a b c'):
    bad['an id %r' % n] = (raw(pic, setk('id', n)), NOTONE)
for v in ('', 'one', '1.', '.1', '1..2', '1.0-beta'): bad['version %r' % v] = (raw(pic, setk('version', v)), NOTONE)
APPS = os.environ.get('APPS') == '1'
lua = [('main.lua', b'close()')]
def app(**k): return lambda m: m.update(type='app', **k)
if APPS: bad['an app'] = (raw(pic, app()), FILES)
bad.update({
    'an app that asks for more': (raw(lua, app(permissions=['library', 'network'])), KIND), 'an app with a file more': (raw(lua + [('b.lua', b'x')], app()), FILES if APPS else KIND),
    'an app too long': (raw([('main.lua', bytes(257 << 10))], app()), FILES if APPS else KIND), 'an app with a theme': (raw(lua + [('theme.txt', b'x')], app()), FILES if APPS else KIND),
    'an app asking oddly': (raw(lua, app(permissions='library')), NOTONE), 'a wallpaper that asks': (raw(pic, setk('permissions', ['library'])), FILES),
    'a wallpaper with a program': (raw(pic + lua), FILES), 'an app of another name': (raw([('Main.lua', b'x')], app()), FILES if APPS else KIND)})
for what, (pack, why) in bad.items():
    got = run('install', pack)
    assert got == str(why), (what, got, why)
    assert tree() == before, what
assert run('full', good) == str(SPACE) and tree() == before
assert run('fills', good) == str(SPACE) and tree() == before
run('nocodes')
for name, there in (('addon.json', 1), ('c.jpg', 1), ('../someone.night-trains/c.jpg', 0), ('../../plays.dat', 0), ('', 0), ('.', 0), ('..', 0)):
    assert run('file', 'someone.night-trains', name) == str(there), name
# a leftover that won't go (a folder in it) doesn't keep an add-on from being put back
shelf = card / '.rockbox/gabagool/addons'
for n in ('.new-a.stuck', '.old-b.stuck', '.new-z.stuck'): (shelf / n / 'deep').mkdir(parents=True)
(shelf / 'b.stuck').mkdir(); (shelf / 'someone.night-trains').rename(shelf / '.old-someone.night-trains'); run('boot')
assert (shelf / D.split('/')[-2] / 'addon.json').exists() and not (shelf / '.old-someone.night-trains').exists()
for n in ('.new-a.stuck', '.old-b.stuck', '.new-z.stuck'): (shelf / n / 'deep').rmdir(); (shelf / n).rmdir()
(shelf / 'b.stuck').rmdir(); assert tree() == before
assert run('hold', good) in ('0', str(STOPPED)); assert run('install', two) == '0' and tree() == before
one = folder('one', dict(base, id='someone.app', type='app', permissions=['music-read', 'notify']), {'main.lua': b'close()', 'preview.png': b'x'})
assert run('install', one) == ('0' if APPS else str(KIND))
if APPS: assert 'someone.app|3|' in run('list') and run('remove', 'someone.app') == '0'
assert tree() == before
# words from a stranger: nothing that turns the line round, breaks it, or draws one of our symbols
odd = raw(pic, lambda m: m.update(id='odd.words', name='A\u202eb\n\uf013c\x7f', author='\u05e9\u05dc\u05d5\u05dd', about='\U0001f4a9 \u200f' + 'x' * 900))
assert run('install', odd) == '0'
row = next(r for r in run('list').split('\n') if r.startswith('odd.words')).split('|')
assert row[2] == 'Ab c' and row[3] == '\u05e9\u05dc\u05d5\u05dd' and len(row[5]) < 400 and row[5].endswith('x'), row
assert run('remove', 'odd.words') == '0' and tree() == before
# a folder with nothing right in it is no add-on, and does not stop the rest
junk = card / '.rockbox/gabagool/addons/junk'
junk.mkdir(); (junk / 'addon.json').write_text('{')
assert run('list').count('\n') == 0
(junk / 'addon.json').unlink(); junk.rmdir()
# a full shelf
for i in range(63): assert run('install', raw(pic, setk('id', 'pack-%02d' % i))) == '0'
assert run('install', raw(pic, setk('id', 'one-more'))) == str(MANY) and run('install', good) == '0'
for i in range(63): assert run('remove', 'pack-%02d' % i) == '0'
assert run('install', two) == '0' and tree() == before
small = raw(pic + [('b.png', b'words and more words ' * 300)], setk('id', 'fuzzed'))
n = os.environ.get('N', '3000')
seen = [int(x) for x in run('fuzz', small, n).split()]
assert all(f.startswith('.rockbox/gabagool/addons/') for f in tree()), tree()
# the store: a folder of files, a list of them
web = work / 'web'; web.mkdir()
before = tree()                          # with what the damaged copies left that was still whole
NET, TLS, LIST, SIGN, LATER = range(9, 14)
def item(pack, **k):
    b = pack.read_bytes(); (web / pack.name).write_bytes(b)
    man = json.loads(b[12:12 + struct.unpack('<I', b[8:12])[0]])
    return dict({q: man[q] for q in ('id', 'type', 'name', 'author', 'version', 'about')}, file=pack.name, size=len(b), sha256=hashlib.sha256(b).hexdigest(), **k)
def store(items, url='https://a.example/list', key='1', get=None, body=None, sig=None):
    t = body if body is not None else json.dumps(dict(name='x', addons=items)).encode()
    (web / 'index.json').write_bytes(t)
    (web / 'index.json.sig').write_bytes(sig if sig is not None else bytes(255 - c for c in t[:64]))
    return run('store', web, url, key, *([] if get is None else [get]))
theme = folder('theme', dict(base, id='someone.dusk', type='theme', name='Dusk'), {'theme.txt': b'Dusk\tcolours=1\n', 'wallpaper.jpg': b'jpg'})
(web / 'p.jpg').write_bytes(b'a picture'); pic_ok = dict(preview='p.jpg', preview_sha256=hashlib.sha256(b'a picture').hexdigest())
a, b = item(good, **pic_ok), item(theme)
assert store([a, b]) == '0 2 someone.night-trains someone.dusk'
assert store([a, b], get=1) == '0 2 someone.night-trains someone.dusk | 0 -1 0' and 'someone.dusk|0|Dusk' in run('list')
assert store([a, b], get=0) == '0 2 someone.night-trains someone.dusk | 0 0 1'
run('slow', web); run('remove', 'someone.night-trains'); assert run('install', two) == '0'
run('boot'); assert not list((card / '.rockbox/gabagool/addons').glob('.*'))
assert run('remove', 'someone.dusk') == '0' and run('install', two) == '0' and tree() == before
for what, got, want in [
    ('a list with things to come', store([dict(a, type='app', permissions=['network']), 5 and dict(b, extra=[1, {'x': None}]), dict(b, id='../x'), dict(b)]), '0 1 someone.dusk'),
    ('packs elsewhere', store([dict(b, file=f) for f in ('../a.gbaddon', 'https://b.example/a.gbaddon', 'a.zip', '', '.a.gbaddon')]), '0 0'),
    ('an empty one', store([]), '0 0'), ('a page', store([], body=b'<html>'), '%d 0' % LIST), ('nothing', store([], body=b''), '%d 0' % LIST),
    ('no list in it', store([], body=b'{"a":1}'), '%d 0' % LIST), ('one with no end', store([], body=b'{"addons":[' + b' ' * (300 << 10)), '%d 0' % LIST),
    ('a wrong hash', store([dict(b, sha256='0' * 64)], get=0), '0 1 someone.dusk | %d -1 0' % DAMAGED),
    ('longer than said', store([dict(b, size=b['size'] - 1)], get=0), '0 1 someone.dusk | %d -1 0' % DAMAGED),
    ('another pack', store([dict(b, id='someone.dawn')], get=0), '0 1 someone.dawn | %d -1 0' % DAMAGED),
    ('a file gone', store([dict(b, file='gone.gbaddon')], get=0), '0 1 someone.dusk | %d -1 0' % NET),
    ('a wrong picture', store([dict(b, preview='p.jpg', preview_sha256='0' * 64)], get=0).split(' | ')[1].split()[1:], [str(DAMAGED), '0']),
    ('ours, signed', store([b], url='-'), '0 1 someone.dusk'), ('ours, not signed', store([b], url='-', sig=bytes(64)), '%d 0' % SIGN),
    ('ours, half a signature', store([b], url='-', sig=b'x'), '%d 0' % SIGN), ('ours, a long one', store([b], url='-', sig=bytes(99)), '%d 0' % SIGN),
    ('ours, no key yet', store([b], url='-', key='0'), '%d 0' % LATER), ('no OpenSSL', store([b], key='n'), '%d 0' % TLS)]:
    assert got == want, (what, got, want)
    if 'someone.dusk' in run('list'): assert run('remove', 'someone.dusk') == '0'
    run('boot'); assert tree() == before, what
if APPS:                                 # what the page said it may do is what it may do
    c = item(one); assert store([c], get=0) == '%d 1 someone.app | %d -1 0' % (0, DAMAGED)
    assert store([dict(c, permissions=['notify', 'music-read'])], get=0).endswith(' | 0 -1 0') and run('remove', 'someone.app') == '0' and tree() == before
for url in ('http://a.example/', 'https://', 'https:///x', 'https://u:p@a.example/', 'https://a.example/?x', 'https://a.example/../x', 'https://a.example/a b', 'https://a.example/\n', 'file:///etc', 'https://a.example/' + 'x' * 200):
    assert store([b], url=url) == 'address', url
many = [dict(b, id='pack-%03d' % i) for i in range(230)]
assert store(many).startswith('0 200 pack-000')
(work / 'l.json').write_text(json.dumps(dict(addons=[a, b, dict(b, id='c-c')])))
whole = run('fuzzlist', work / 'l.json', n)
assert tree() == before
print('PASS: add-ons: %d hostile packs refused with the card untouched, cuts mended, %s damaged copies: %d still whole, the rest refused; the store: %s of %s damaged lists still readable' % (len(bad), n, seen[0], whole, n))

#!/usr/bin/env python3
"""Make a GabagoolOS add-on: one .gbaddon file from a folder.

The folder holds addon.json and the pack's files, no folders inside it:

  {"id": "somename.night-trains", "type": "wallpapers", "name": "Night trains",
   "author": "Somename", "version": "1.0", "about": "Six photos of trains at night."}

type is theme (theme.txt, one line of the player's themes.txt, and wallpaper.jpg if it has one),
wallpapers (JPG, PNG), start-pictures (JPG, PNG, GIF) or app (main.lua, 256 KB at most, and
"permissions": a list of music-read, music-control, library and notify). A preview.jpg or preview.png is shown in the
store and is not part of the pack's pictures. Each file is 8 MB at most, 64 of them, 32 MB together.

  python3 make-addon.py my-folder            writes my-folder.gbaddon and prints its line for a store list
"""
import hashlib, io, json, pathlib, re, struct, sys, zipfile

KINDS = {'theme': ('.jpg', '.jpeg', '.png'), 'wallpapers': ('.jpg', '.jpeg', '.png'), 'start-pictures': ('.jpg', '.jpeg', '.png', '.gif'), 'app': ('.lua',)}
MAY = ('music-read', 'music-control', 'library', 'notify')

def make(folder):
    folder = pathlib.Path(folder)
    man = json.loads((folder / 'addon.json').read_text(encoding='utf-8'))
    for key in ('id', 'type', 'name', 'author', 'version', 'about'):
        if not isinstance(man.get(key), str) or not man[key].strip(): sys.exit('addon.json needs "%s"' % key)
    if not re.fullmatch(r'[a-z0-9](?:[a-z0-9-]|\.(?!\.)){1,38}[a-z0-9]', man['id']): sys.exit('id: 3 to 40 of a-z, 0-9, dot and hyphen')
    if man['type'] not in KINDS: sys.exit('type is one of ' + ', '.join(KINDS))
    if not re.fullmatch(r'\d+(\.\d+)*', man['version']): sys.exit('version is numbers and dots, as 1.0')
    keep = {k: man[k] for k in ('id', 'type', 'name', 'author', 'version', 'about')}
    if man['type'] == 'app':
        keep['permissions'] = man.get('permissions', [])
        if not isinstance(keep['permissions'], list) or any(p not in MAY for p in keep['permissions']): sys.exit('permissions: a list of ' + ', '.join(MAY))
        if not (folder / 'main.lua').is_file(): sys.exit('an app is main.lua')
        if (folder / 'main.lua').stat().st_size > 256 << 10: sys.exit('main.lua: 256 KB at most')
    files, seen, out = [], set(), io.BytesIO()
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
        for f in sorted(folder.iterdir()):
            if f.name == 'addon.json' or f.name.startswith('.'): continue
            if not f.is_file(): sys.exit('%s: no folders in an add-on' % f.name)
            if not re.fullmatch(r'[A-Za-z0-9][A-Za-z0-9._ -]{3,62}[A-Za-z0-9]', f.name): sys.exit('%s: letters, digits, dot, hyphen, underscore and space only' % f.name)
            if man['type'] == 'app':
                if f.name not in ('main.lua', 'preview.jpg', 'preview.png'): sys.exit('%s: an app is main.lua and its preview' % f.name)
            elif f.name != 'theme.txt' and f.suffix.lower() not in KINDS[man['type']] or f.name == 'theme.txt' and man['type'] != 'theme':
                sys.exit('%s: not a file for %s' % (f.name, man['type']))
            if f.name.lower() in seen: sys.exit('%s: two files with one name' % f.name)
            seen.add(f.name.lower())
            data = f.read_bytes()
            if not 0 < len(data) <= 8 << 20: sys.exit('%s: 8 MB at most, and not empty' % f.name)
            files.append({'name': f.name, 'size': len(data), 'sha256': hashlib.sha256(data).hexdigest()})
            z.writestr(zipfile.ZipInfo(f.name), data, zipfile.ZIP_DEFLATED)
    if not files or len(files) > 64: sys.exit('1 to 64 files')
    if man['type'] == 'theme' and not 0 < next((f['size'] for f in files if f['name'] == 'theme.txt'), 0) <= 4096: sys.exit('a theme is theme.txt, 4096 bytes at most')
    if man['type'] in ('wallpapers', 'start-pictures') and all(n.startswith('preview.') for n in seen): sys.exit('no picture but the preview')
    text = json.dumps(dict(keep, files=files), ensure_ascii=False, separators=(',', ':')).encode()
    pack = b'GBADDON1' + struct.pack('<I', len(text)) + text + out.getvalue()
    if len(pack) > 32 << 20 or sum(f['size'] for f in files) > 32 << 20: sys.exit('32 MB at most')
    return keep, pack, sum(f['size'] for f in files)

if __name__ == '__main__':
    if len(sys.argv) != 2: sys.exit(__doc__)
    keep, pack, size = make(sys.argv[1])
    name = keep['id'] + '.gbaddon'
    pathlib.Path(name).write_bytes(pack)
    print(name, len(pack), 'bytes')
    print(json.dumps(dict(keep, file=name, size=len(pack), sha256=hashlib.sha256(pack).hexdigest()), ensure_ascii=False))

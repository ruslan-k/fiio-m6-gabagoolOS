#!/usr/bin/env python3
"""gen_ogg_cover.py out_dir [cover.jpg]: Opus files whose cover is a
METADATA_BLOCK_PICTURE comment (base64), for run-meta-fuzz.sh. A PNG made
here (and kept beside them as png<w>.png) and, when given, a JPEG; each with
descriptions of 0, 1, 2 and 5 bytes (the picture's place in its base64
group), in 4 KB pages, and after lyrics longer than a page."""
import base64, os, random, struct, sys, zlib


def crc32_ogg(data):
    crc = 0
    for b in data:
        crc ^= b << 24
        for _ in range(8):
            crc = ((crc << 1) ^ 0x04c11db7) & 0xffffffff if crc & 0x80000000 else (crc << 1) & 0xffffffff
    return crc


def pages(packet, serial, seq, flags, granule=0, max_segs=255):
    segs = [255] * (len(packet) // 255) + [len(packet) % 255]
    out, pos, first = [], 0, True
    while segs:
        take, segs = segs[:max_segs], segs[max_segs:]
        body = packet[pos:pos + sum(take)]
        pos += sum(take)
        g = granule if not segs else 0xffffffffffffffff
        page = bytearray(b'OggS' + bytes([0, (0 if first else 1) | flags]) + struct.pack('<QIII', g, serial, seq, 0)
                         + bytes([len(take)]) + bytes(take) + body)
        struct.pack_into('<I', page, 22, crc32_ogg(page))
        out.append(bytes(page))
        seq, first, flags = seq + 1, False, 0
    return out, seq


def opus(path, picture, mime, desc=b'', max_segs=255, before=()):
    head = b'OpusHead' + struct.pack('<BBHIhB', 1, 2, 312, 48000, 0, 0)
    pic = (struct.pack('>II', 3, len(mime)) + mime + struct.pack('>I', len(desc)) + desc
           + struct.pack('>IIIII', 500, 500, 24, 0, len(picture)) + picture)
    comments = ([b'TITLE=Pic', b'ARTIST=A', b'ALBUM=Opus Album'] + list(before)
                + [b'METADATA_BLOCK_PICTURE=' + base64.b64encode(pic), b'COMMENT=after the picture'])
    vendor = b'libopus 1.3'
    tags = (b'OpusTags' + struct.pack('<I', len(vendor)) + vendor + struct.pack('<I', len(comments))
            + b''.join(struct.pack('<I', len(c)) + c for c in comments))
    p1, seq = pages(head, 7, 0, 2)
    p2, seq = pages(tags, 7, seq, 0, max_segs=max_segs)
    p3, seq = pages(bytes([0xf8, 0xff, 0xfe]), 7, seq, 4, granule=960)
    with open(path, 'wb') as f:
        f.write(b''.join(p1 + p2 + p3))


def png(w, h):
    """four flat quarters under noise: large once deflated, plain to tell apart scaled down"""
    r = random.Random(w)
    quarter = [(200, 40, 40), (40, 200, 40), (40, 40, 200), (220, 220, 60)]
    rows = bytearray()
    for y in range(h):
        rows.append(0)
        for x in range(w):
            c, n = quarter[(y >= h // 2) * 2 + (x >= w // 2)], r.randrange(16)
            rows += bytes((c[0] + n, c[1] + n, c[2] + n))

    def chunk(t, b):
        return struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b))
    idat = zlib.compress(bytes(rows), 6)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + chunk(b'tEXt', b'Software\0test')
            + b''.join(chunk(b'IDAT', idat[i:i + 8192]) for i in range(0, len(idat), 8192)) + chunk(b'IEND', b''))


def family(d, name, picture, mime):
    for desc in (b'', b'C', b'Co', b'Cover'):
        opus(os.path.join(d, '%s-d%d.opus' % (name, len(desc))), picture, mime, desc)
    opus(os.path.join(d, name + '-4k.opus'), picture, mime, b'', 17)
    opus(os.path.join(d, name + '-late.opus'), picture, mime, b'Co', 255, [b'LYRICS=' + b'la ' * 30000])
    opus(os.path.join(d, name + '-late4k.opus'), picture, mime, b'Co', 17, [b'LYRICS=' + b'la ' * 3000])


d = sys.argv[1]
for w in (64, 700):
    g = png(w, w)
    with open(os.path.join(d, 'png%d.png' % w), 'wb') as f:
        f.write(g)
    family(d, 'png%d' % w, g, b'image/png')
if len(sys.argv) > 2:
    with open(sys.argv[2], 'rb') as f:
        family(d, 'jpg', f.read(), b'image/jpeg')

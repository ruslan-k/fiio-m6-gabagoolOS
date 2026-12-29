#!/usr/bin/env python3
"""A bad music server for net_song_test.c: one file, sent slowly, cut off, without its length... by the path asked for.
song_server.py <file> <port file>. Ends when its input does."""
import re, socket, sys, threading, time

data = open(sys.argv[1], 'rb').read()
other = bytes(b ^ 0x55 for b in data)
CUT = 100000
asked = {}
lock = threading.Lock()


def head(c, status, *lines):
    c.sendall(('HTTP/1.1 %s\r\n' % status + ''.join(l + '\r\n' for l in lines) + '\r\n').encode())


def slowly(c, b, step=16384, gap=0.004):
    for i in range(0, len(b), step):
        c.sendall(b[i:i + step])
        time.sleep(gap)


def serve(c):
    req = b''
    while b'\r\n\r\n' not in req:
        got = c.recv(4096)
        if not got:
            return
        req += got
    path = req.split(b' ')[1].decode()
    m = re.search(rb'Range: bytes=(\d+)-', req)
    at = int(m.group(1)) if m else 0
    kind = path[1:].split('?')[0]
    with lock:
        n = asked[path] = asked.get(path, 0) + 1
    size = 'Content-Length: %d' % len(data)
    part = ('206 Partial Content', 'Content-Length: %d' % (len(data) - at), 'Content-Range: bytes %d-%d/%d' % (at, len(data) - 1, len(data)))
    song = 'Content-Type: audio/flac'
    if at >= len(data) and kind != 'norange':
        head(c, '416 Range Not Satisfiable', 'Content-Range: bytes */%d' % len(data))
    elif kind == 'slow':
        head(c, *(part if m else ('200 OK', size)), song)
        slowly(c, data[at:], 8192, 0.01)
    elif kind == 'fast':
        head(c, *(part if m else ('200 OK', size)), song)
        c.sendall(data[at:])
    elif kind == 'drop':
        head(c, *(part if m else ('200 OK', size)), song)
        slowly(c, data[at:at + CUT])
    elif kind == 'stall':
        head(c, *(part if m else ('200 OK', size)), song)
        slowly(c, data[at:at + CUT] if n == 1 else data[at:])
        if n == 1:
            time.sleep(60)
    elif kind == 'hang':
        time.sleep(60)
    elif kind == 'norange':
        head(c, '200 OK', size, song)
        slowly(c, data[:CUT * n])
    elif kind == 'changed':
        head(c, '200 OK', size, song)
        slowly(c, data[:CUT] if n == 1 else other)
    elif kind == 'longer':                      # another length the second time
        d = data if n == 1 else data + b'more'
        if m:
            head(c, '206 Partial Content', 'Content-Length: %d' % (len(d) - at), 'Content-Range: bytes %d-%d/%d' % (at, len(d) - 1, len(d)), song)
        else:
            head(c, '200 OK', 'Content-Length: %d' % len(d), song)
        slowly(c, d[:CUT] if n == 1 else d[at:])
    elif kind == 'nolen':
        head(c, '200 OK', song)
        slowly(c, data)
    elif kind == 'nolencut':
        head(c, '200 OK', song)
        slowly(c, data[:CUT] if n < 2 else data)
    elif kind == 'short':                       # really that short
        head(c, '200 OK', song)
        slowly(c, data[:CUT])
    elif kind in ('chunked', 'chunkcut'):
        head(c, '200 OK', 'Transfer-Encoding: chunked', song)
        d = data[:CUT] if kind == 'chunkcut' and n == 1 else data
        for i in range(0, len(d), 5000):
            c.sendall(b'%x\r\n' % len(d[i:i + 5000]) + d[i:i + 5000] + b'\r\n')
        if d is data:
            c.sendall(b'0\r\n\r\n')
    elif kind == 'redirect':
        head(c, '302 Found', 'Location: http://localhost:%d/drop?r' % port, 'Content-Length: 0')
    elif kind == 'bad206':                      # says 206, starts where it likes
        if m:
            head(c, '206 Partial Content', 'Content-Length: %d' % (len(data) - at + 50), 'Content-Range: bytes %d-%d/%d' % (at - 50, len(data) - 1, len(data)), song)
            slowly(c, data[at - 50:])
        else:
            head(c, '200 OK', size, song)
            slowly(c, data[:CUT])
    elif kind == 'busy':
        if n < 3:
            head(c, '503 Service Unavailable', 'Content-Length: 4')
            c.sendall(b'wait')
        else:
            head(c, '200 OK', size, song)
            c.sendall(data)
    elif kind == 'json':
        body = b'{"subsonic-response":{"status":"failed","error":{"code":70}}}'
        head(c, '200 OK', 'Content-Type: application/json;charset=utf-8', 'Content-Length: %d' % len(body))
        c.sendall(body)
    else:
        head(c, '404 Not Found', 'Content-Length: 2')
        c.sendall(b'no')


def one(c):
    try:
        serve(c)
    except OSError:
        pass
    c.close()


def listen(p=0):
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    s.bind(('127.0.0.1', p))
    return s


def run(s):
    while True:
        threading.Thread(target=one, args=(s.accept()[0],), daemon=True).start()


s = listen()
s.listen(64)
port = s.getsockname()[1]
late = listen()                                 # nobody home until the test says so
with open(sys.argv[2] + '.new', 'w') as f:
    f.write('%d %d\n' % (port, late.getsockname()[1]))
import os
os.rename(sys.argv[2] + '.new', sys.argv[2])
threading.Thread(target=run, args=(s,), daemon=True).start()
for line in sys.stdin:                          # "late": the other one opens now
    if line.strip() == 'late':
        late.listen(64)
        threading.Thread(target=run, args=(late,), daemon=True).start()

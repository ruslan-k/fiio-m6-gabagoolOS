#!/usr/bin/env python3
"""The servers net_link_test talks to: python3 net_link_server.py DIR SECONDS

Makes certificates of its own in DIR with the openssl program (an authority
for the test alone, ca.pem), listens on eight ports in a row and writes every
request that arrives to DIR/requests.log. DIR/ready has the first port, once it is up."""
import os, random, socket, ssl, subprocess, sys, threading, time

D, SECS = sys.argv[1], float(sys.argv[2])
CNF = f"""[ca]
default_ca = a
[a]
database = {D}/index.txt
new_certs_dir = {D}
default_md = sha256
policy = p
unique_subject = no
rand_serial = yes
serial = {D}/serial
[p]
commonName = supplied
[req]
distinguished_name = dn
[dn]
[v3a]
basicConstraints = critical,CA:TRUE
"""


def run(*a):
    r = subprocess.run(['openssl', *a], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if r.returncode: raise SystemExit(f'openssl {a}: {r.stdout.decode()}')


def authority(n):
    run('req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-sha256', '-days', '30', '-subj', f'/CN=Test {n}',
        '-config', f'{D}/cnf', '-extensions', 'v3a', '-keyout', f'{D}/{n}.key', '-out', f'{D}/{n}.pem')


def cert(n, host, by=None, start='20250101000000Z', end='20450101000000Z'):
    """a certificate for host, signed by an authority, or by itself"""
    open(f'{D}/{n}.ext', 'w').write(f'subjectAltName=DNS:{host}\n')
    run('req', '-new', '-newkey', 'rsa:2048', '-nodes', '-sha256', '-subj', f'/CN={host}', '-config', f'{D}/cnf',
        '-keyout', f'{D}/{n}.key', '-out', f'{D}/{n}.csr')
    if by:
        run('ca', '-batch', '-config', f'{D}/cnf', '-cert', f'{D}/{by}.pem', '-keyfile', f'{D}/{by}.key',
            '-startdate', start, '-enddate', end, '-extfile', f'{D}/{n}.ext', '-in', f'{D}/{n}.csr', '-out', f'{D}/{n}.crt', '-notext')
    else:
        run('x509', '-req', '-sha256', '-days', '30', '-in', f'{D}/{n}.csr', '-signkey', f'{D}/{n}.key',
            '-extfile', f'{D}/{n}.ext', '-out', f'{D}/{n}.crt')


os.makedirs(D, exist_ok=True)
open(f'{D}/cnf', 'w').write(CNF)
open(f'{D}/index.txt', 'w').close()
open(f'{D}/serial', 'w').write('1000\n')
authority('ca')
authority('other-ca')
cert('good', 'good.example.org', 'ca')
cert('self', 'self.example.org')
cert('old', 'old.example.org', 'ca', '20240101000000Z', '20250101000000Z')
cert('wrong', 'elsewhere.example.org', 'ca')
cert('unknown', 'unknown.example.org', 'other-ca')
cert('broken', 'broken.example.org')
cert('box1', 'box.lan')
cert('box2', 'box.lan')
NAMES = ['good', 'self', 'old', 'wrong', 'unknown', 'broken', 'box1', 'box2']   # net_link_test.c has the same order
log = open(f'{D}/requests.log', 'a', buffering=1)
turns = 0


def talk(n, c):
    c.settimeout(5)
    b = b''
    while b'\r\n\r\n' not in b:
        d = c.recv(4096)
        if not d: return
        b += d
    head, _, body = b.partition(b'\r\n\r\n')
    lines = head.decode('latin1').split('\r\n')
    want = next((int(l.split(':')[1]) for l in lines if l.lower().startswith('content-length:')), 0)
    while len(body) < want: body += c.recv(4096)
    path = lines[0].split()[1]
    log.write(f'{n} {lines[0]} | {body.decode("latin1")}\n')
    if path.startswith('/to-'):
        to = '/landed' if path.startswith('/to-good') else f'https://self.example.org:{PORT + 1}/landed?{path.partition("?")[2]}'
        c.sendall(f'HTTP/1.1 302 Found\r\nLocation: {to}\r\nContent-Length: 0\r\nConnection: close\r\n\r\n'.encode())
        return
    out = b'\xff\xd8\xff\xe0' + b'x' * 5000 if 'getCoverArt' in path else b'{"code":200}'
    if '&size=' in path:                  # a cover of that many bytes, its last one marked
        out = b'\xff\xd8\xff\xe0' + b'x' * (int(path.partition('&size=')[2].partition('&')[0]) - 5) + b'E'
    c.sendall(b'HTTP/1.1 200 OK\r\nContent-Length: %d\r\nConnection: close\r\n\r\n' % len(out) + out)


def one(n, s, ctx):
    global turns
    try:
        if n == 'broken':
            turns += 1
            if turns % 2:
                s.recv(100)
                return
        c = ctx.wrap_socket(s, server_side=True)
        talk(n, c)
        c.unwrap()
    except OSError:
        pass
    finally:
        s.close()


def serve(l, n):
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(f'{D}/{n}.crt', f'{D}/{n}.key')
    try: ctx.set_ciphers('ALL:@SECLEVEL=0')
    except ssl.SSLError: ctx.set_ciphers('ALL')
    while True:
        s, _ = l.accept()
        threading.Thread(target=one, args=(n, s, ctx), daemon=True).start()


def listen():
    """eight free ports in a row"""
    global PORT
    while True:
        PORT, ls = random.randrange(20000, 48000), []
        try:
            for i in range(len(NAMES)):
                ls.append(socket.socket())
                ls[i].bind(('127.0.0.1', PORT + i))
                ls[i].listen(64)
            return ls
        except OSError:
            for l in ls: l.close()


for l, n in zip(listen(), NAMES): threading.Thread(target=serve, args=(l, n), daemon=True).start()
open(f'{D}/ready.new', 'w').write(str(PORT))
os.rename(f'{D}/ready.new', f'{D}/ready')
time.sleep(SECS)

#!/usr/bin/env python3
"""The phone and the music server of dlna_test.c. dlna_phone.py <player program> <empty folder>"""
import html, http.client, os, random, re, signal, socket, socketserver, subprocess, sys, threading, time, zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

prog, card = sys.argv[1:3]
cast = card + '/.rockbox/gabagool'
os.makedirs(cast)
open(cast + '/cast-1.mp3', 'w').write('from another day')
open(cast + '/settings.keep', 'w').write('mine')
bad = checks = 0
LAG = float(os.environ.get('LAG', 0))        # a phone this many seconds late with every call
STILL = float(os.environ.get('STILL', 0))    # a player that stands still this share of the time


def check(ok, what, more=''):
    global bad, checks
    checks += 1
    if not ok:
        bad += 1
    print('  %s %s%s' % ('ok  ' if ok else 'BAD ', what, '' if ok else ' ' + str(more)[:600]), flush=True)
    return ok


def song(n, size=300000):
    return b'fLaC\x80\0\0\x22' + bytes(34) + random.Random(n).randbytes(size - 42)


songs = {}
asked, sent = {}, {}
gates = {}                    # a song's name: [(bytes, event)...], sent up to there until the event


def gate(name, *at):
    gates[name] = [(n, threading.Event()) for n in at]
    return [e for _, e in gates[name]]


class Media(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a):
        pass

    def do_GET(self):
        kind, _, name = self.path[1:].split('?')[0].partition('/')
        asked[self.path] = asked.get(self.path, 0) + 1
        n = asked[self.path]
        m = re.match(r'bytes=(\d+)-', self.headers.get('Range', ''))
        at = int(m.group(1)) if m else 0
        if kind == 'moved':
            self.send_response(302)
            self.send_header('Location', '/slow/%s?signed=%s' % (name, 'x' * 1500))
            self.send_header('Content-Length', '0')
            self.end_headers()
            return
        if kind == 'gone' or (kind == 'later' and n == 1):
            self.send_error(410)
            return
        if kind == 'page':
            b, typ = b'<html>Please sign in to this network' + b' ' * 200, 'application/octet-stream'
        elif kind == 'pic':
            b, typ = b'\xff\xd8\xff\xe0' + bytes(5000), 'image/jpeg'
        else:
            b, typ = songs[name], 'application/octet-stream'
        self.send_response(206 if m else 200)
        self.send_header('Content-Type', typ)
        if m:
            self.send_header('Content-Range', 'bytes %d-%d/%d' % (at, len(b) - 1, len(b)))
        if kind == 'nolength':
            self.send_header('Connection', 'close')
        else:
            self.send_header('Content-Length', str(len(b) - at))
        self.end_headers()
        stop = at + 100000 if kind == 'cut' and n == 1 else len(b)
        step, gap = (8192, 0) if name in gates else (8192, .012) if kind in ('slow', 'cut', 'nolength') else (4096, .06) if kind == 'crawl' else (65536, 0)
        try:
            for i in range(at, stop, step):
                for n, e in gates.get(name, ()):
                    if i + step > n:
                        e.wait(90)
                self.wfile.write(b[i:min(i + step, stop)])
                sent[self.path] = min(i + step, stop)
                if gap:
                    time.sleep(gap)
        except OSError:
            pass
        if stop < len(b) or kind == 'nolength':
            self.close_connection = True


events = []


class Ear(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_NOTIFY(self):
        b = self.rfile.read(int(self.headers['Content-Length'])).decode()
        m = re.search(r'<LastChange>(.*)</LastChange>', b, re.S)
        v = dict(re.findall(r'<(\w+)(?: channel="Master")? val="([^"]*)"', html.unescape(m.group(1)))) if m else {'body': b}
        v = {k: html.unescape(x) for k, x in v.items()}
        events.append((self.path, int(self.headers['SEQ']), self.headers['SID'], v, time.time()))
        self.send_response(200)
        self.end_headers()


def serve(h):
    ThreadingHTTPServer.request_queue_size = 64
    s = ThreadingHTTPServer(('127.0.0.1', 0), h)
    s.daemon_threads = True
    threading.Thread(target=s.serve_forever, daemon=True).start()
    return s.server_port


media, ear = serve(Media), serve(Ear)
with socket.socket() as s:
    s.bind(('127.0.0.1', 0))
    port = s.getsockname()[1]
p = subprocess.Popen([prog, str(port)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=dict(os.environ, SL_NET_ROOT=card), bufsize=0)
said = []


def listen():
    for l in p.stdout:
        said.append(l.decode(errors='replace').rstrip())
        if os.environ.get('LOUD'):
            print('     |', said[-1], flush=True)


threading.Thread(target=listen, daemon=True).start()


def slow_down():
    while p.poll() is None:
        p.send_signal(signal.SIGSTOP)
        time.sleep(.1 * STILL)
        p.send_signal(signal.SIGCONT)
        time.sleep(.1 * (1 - STILL))


if STILL:
    threading.Thread(target=slow_down, daemon=True).start()


def until(f, secs=60.0):       # long: only a check that fails waits so
    t = time.time() + secs
    while time.time() < t:
        v = f()
        if v:
            return v
        time.sleep(.02)
    return f()


def heard(text, since=0):
    return next((l for l in said[since:] if text in l), None)


def count(text, since=0):
    return sum(text in l for l in said[since:])


def playing():
    return until(lambda: state() == 'PLAYING')


def finger(c):
    p.stdin.write(c.encode())


def ask(method, path, headers=None, body=None):
    time.sleep(LAG)
    c = http.client.HTTPConnection('127.0.0.1', port, timeout=60)
    c.request(method, path, body, headers or {})
    r = c.getresponse()
    return r.status, r.read().decode(), dict((k.upper(), v) for k, v in r.getheaders())


S = {'avt': 'urn:schemas-upnp-org:service:AVTransport:1', 'rcs': 'urn:schemas-upnp-org:service:RenderingControl:1',
     'cms': 'urn:schemas-upnp-org:service:ConnectionManager:1'}


def do(svc, action, headers=None, **args):
    a = ''.join('<%s>%s</%s>' % (k, html.escape(str(v)), k) for k, v in args.items())
    b = ('<?xml version="1.0"?><s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/"><s:Body><u:%s xmlns:u="%s">'
         '<InstanceID>0</InstanceID>%s</u:%s></s:Body></s:Envelope>' % (action, S[svc], a, action))
    st, body, _ = ask('POST', '/ctl/' + svc, dict({'SOAPACTION': '"%s#%s"' % (S[svc], action), 'Content-Type': 'text/xml'}, **(headers or {})), b)
    if st != 200:
        m = re.search(r'<errorCode>(\d+)', body)
        return int(m.group(1)) if m else -st
    return {k: html.unescape(v) for k, v in re.findall(r'<(\w+)>([^<]*)</\1>', body)}


def state():
    return do('avt', 'GetTransportInfo')['CurrentTransportState']


def secs(t):
    h, m, s = t.split(':')
    return int(h) * 3600 + int(m) * 60 + float(s)


def where():
    return do('avt', 'GetPositionInfo')


def didl(title, ms=2000, art='', size=0):
    return ('<DIDL-Lite xmlns="urn:schemas-upnp-org:metadata-1-0/DIDL-Lite/" xmlns:dc="http://purl.org/dc/elements/1.1/" '
            'xmlns:upnp="urn:schemas-upnp-org:metadata-1-0/upnp/"><item id="1" parentID="0" restricted="1"><dc:title>%s</dc:title>'
            '<upnp:artist role="Performer">Caf&#233; &amp; Co</upnp:artist><upnp:album>One</upnp:album>%s'
            '<res protocolInfo="http-get:*:audio/x-flac:*" duration="0:%02d:%06.3f"%s>http://x/</res></item></DIDL-Lite>'
            % (html.escape(title), '<upnp:albumArtURI dlna:profileID="JPEG_TN">%s</upnp:albumArtURI>' % art if art else '',
               ms // 60000, ms % 60000 / 1000, ' size="%d"' % size if size else ''))


def url(kind, name, size=300000):
    if name not in songs:
        songs[name] = song(name, size)
    return 'http://127.0.0.1:%d/%s/%s' % (media, kind, name)


def put(kind, name, size=300000, **kw):
    u = url(kind, name, size)
    r = do('avt', 'SetAVTransportURI', CurrentURI=u, CurrentURIMetaData=didl(name, size // 150, **kw))
    return u if r == {} else r


def follow(kind, name, size=300000, **kw):
    u = url(kind, name, size)
    r = do('avt', 'SetNextAVTransportURI', NextURI=u, NextURIMetaData=didl(name, size // 150, **kw))
    return u if r == {} else r


def play():
    return do('avt', 'Play', Speed=1)


def whole(name, since=0):
    """the pretend Rockbox read the whole of it, each byte right"""
    return until(lambda: heard('%d %08x' % (len(songs[name]), zlib.crc32(songs[name])), since))


def ev(since, **want):
    return next((e for e in events[since:] if e[0] == '/avt' and all(e[3].get(k) == v for k, v in want.items())), None)


# ---- what it says of itself, and who may speak to it
until(lambda: heard('up'))
st, b, _ = ask('GET', '/desc.xml')
check(st == 200 and 'MediaRenderer:1' in b, 'its description')
st, b, _ = ask('GET', '/avt.xml')
check('SetNextAVTransportURI' in b and 'NextURIMetaData' in b, 'it says it takes a next song')
check(all('audio/%s:' % t in do('cms', 'GetProtocolInfo')['Sink'] for t in ('flac', 'x-flac', 'mp4', 'mpeg', 'x-dsd')), 'the kinds it plays')
check(state() == 'NO_MEDIA_PRESENT' and play() == 701, 'nothing to play')
check(do('avt', 'Play', headers={'Origin': 'http://evil.example'}) == -403, 'a web page is refused')
cb = 'http://127.0.0.1:%d' % ear
st, _, h = ask('SUBSCRIBE', '/evt/avt', {'CALLBACK': '<%s/avt>' % cb, 'NT': 'upnp:event', 'TIMEOUT': 'Second-300'})
check(st == 200 and h.get('SID', '').startswith('uuid:') and h.get('TIMEOUT') == 'Second-300', 'a phone wants to hear', h)
sid = h.get('SID')
st, _, h2 = ask('SUBSCRIBE', '/evt/rcs', {'CALLBACK': '<%s/rcs>' % cb, 'NT': 'upnp:event', 'TIMEOUT': 'infinite'})
check(st == 200 and h2.get('SID') != sid, 'and of the volume')
check(until(lambda: any(e[0] == '/avt' and e[1] == 0 and e[2] == sid and e[3]['TransportState'] == 'NO_MEDIA_PRESENT' for e in events)), 'it hears how things are first', events)
check(until(lambda: any(e[0] == '/rcs' and e[3].get('Volume') == '50' for e in events)), 'the volume too', events)
st, _, _ = ask('SUBSCRIBE', '/evt/avt', {'CALLBACK': '<http://10.1.2.3:80/x>', 'NT': 'upnp:event'})
check(st == 412, 'not on behalf of another address')
st, _, h = ask('SUBSCRIBE', '/evt/avt', {'SID': sid, 'TIMEOUT': 'Second-1800'})
check(st == 200 and h.get('SID') == sid, 'it goes on hearing')
check(ask('SUBSCRIBE', '/evt/avt', {'SID': 'uuid:0-0'})[0] == 412, 'an unknown one does not')

# ---- a song that comes slowly: it plays before it is all here
e0 = len(events)
g0, g1 = gate('one', 0, 1000000)
finger('h')
u = put('moved', 'one', 1500000, art='http://127.0.0.1:%d/pic/one' % media)
check(state() == 'STOPPED', 'sent, not played yet', state())
check(until(lambda: do('avt', 'GetMediaInfo')['CurrentURI'] == u) and secs(do('avt', 'GetMediaInfo')['MediaDuration']) == 10, 'its address and length')
play()
check(state() == 'TRANSITIONING' and until(lambda: ev(e0, TransportState='TRANSITIONING')), 'on its way')
g0.set()
check(playing(), 'it plays')
got = next((v for k, v in sent.items() if 'slow/one' in k), 0)
check(0 < got < 1500000, 'before all of it is here', got)
check(heard('coming "one"'), 'under the name the phone gave', said)
w = where()
check(w['TrackURI'] == u and 'Caf&#233; &amp; Co' in w['TrackMetaData'] and secs(w['TrackDuration']) == 10 and w['Track'] == '1', 'what plays', w)
check(ev(e0, TransportState='TRANSITIONING') and until(lambda: ev(e0, TransportState='PLAYING', AVTransportURI=u)), 'the phone heard so', events[e0:])
g1.set()
finger('g')
check(whole('one'), 'all of it was played', said)
check(until(lambda: state() == 'STOPPED') and do('avt', 'GetTransportInfo')['CurrentTransportStatus'] == 'OK' and until(lambda: ev(e0, TransportState='STOPPED')), 'then it stops')
f = os.listdir(cast)
check(any(x.endswith('.flac') for x in f) and any(x.endswith('.jpg') for x in f) and 'cast-1.mp3' not in f and 'settings.keep' in f, 'its files, and none of an older one', f)

# ---- once more; pause, seek
n = len(said)
finger('h')
play()
check(playing() and heard('here "one"', n), 'the same song again, from the card')
do('avt', 'Pause')
check(state() == 'PAUSED_PLAYBACK', 'paused at once', state())
do('avt', 'Seek', Unit='REL_TIME', Target='0:00:01.000')
t1 = where()['RelTime']
time.sleep(.3)
check(state() == 'PAUSED_PLAYBACK' and secs(t1) == 1 and secs(where()['RelTime']) == 1, 'and moved', (t1, where()['RelTime']))
check(do('avt', 'Seek', Unit='REL_TIME', Target='1:00:00') == 711 and do('avt', 'Seek', Unit='X_BYTE', Target='5') == 710, 'nowhere past its end')
do('avt', 'Seek', Unit='REL_TIME', Target='0:00:09')
play()
finger('g')
check(until(lambda: state() == 'STOPPED'), 'and on to the end')

# ---- an album without gaps
e0, n = len(events), len(said)
size = 900000
finger('h')
u1 = put('slow', 'a1', size)
play()
playing()
u2 = follow('moved', 'a2', size)
check(do('avt', 'GetMediaInfo')['NextURI'] == u2 and 'Next' in do('avt', 'GetCurrentTransportActions')['Actions'], 'the next one is known')
check(until(lambda: heard('next', n)), 'it is in the list before this one ends')
finger('n')
e = until(lambda: ev(e0, AVTransportURI=u2))
check(e and e[3]['NextAVTransportURI'] == '' and e[3]['TransportState'] == 'PLAYING' and '>a2<' in e[3]['CurrentTrackMetaData'], 'the phone hears of the change', events[e0:])
u3 = follow('cut', 'a3', size)
until(lambda: count('next', n) == 2)
finger('g')
check(until(lambda: ev(e0, AVTransportURI=u3)), 'and of the one after')
check(whole('a1', n) and whole('a2', n) and whole('a3', n), 'all three were played', said[n:])
check(count('gapless', n) == 2 and not any(e[3]['TransportState'] in ('STOPPED', 'NO_MEDIA_PRESENT') for e in events[e0:] if e[0] == '/avt' and ev(e0, AVTransportURI=u2)[4] < e[4] < ev(e0, AVTransportURI=u3)[4]), 'one ran into the other', said[n:])
until(lambda: state() == 'STOPPED')
check(len([x for x in os.listdir(cast) if x.startswith('cast-')]) <= 3, 'older ones are off the card', os.listdir(cast))

# ---- the next one is not here in time
n = len(said)
g0, = gate('b2', 50000)
finger('h')
put('fast', 'b1', 200000)
play()
playing()
u2 = follow('fast', 'b2', 400000)
until(lambda: do('avt', 'GetMediaInfo')['NextURI'] == u2)
finger('g')
seen = set()
until(lambda: seen.add(state()) or heard('end', n) and 'TRANSITIONING' in seen)
finger('h')
g0.set()
until(lambda: seen.add(state()) or count('song ', n) == 2)
check('STOPPED' not in seen and playing() and count('song ', n) == 2, 'it waits for it and goes on', (seen, said[n:]))
do('avt', 'Stop')
check(state() == 'STOPPED', 'stopped at once')
finger('g')
time.sleep(.5)
check(state() == 'STOPPED', 'and it stays so')

# ---- another next one, none, and one that the phone plays itself
n = len(said)
finger('h')
put('fast', 'c1', size)
play()
playing()
follow('fast', 'c2', size)
until(lambda: heard('next', n))
name = heard('next', n)
follow('fast', 'c3', size)
until(lambda: count('/cast-', n) - count(name, n) >= 2)      # the first song, and a next one that is another
finger('g')
check(whole('c1', n) and whole('c3', n) and not heard('%08x' % zlib.crc32(songs['c2']), n), 'the next one was changed', said[n:])
until(lambda: state() == 'STOPPED')
n = len(said)
finger('h')
put('fast', 'd1', size)
play()
playing()
follow('fast', 'd2', size)
until(lambda: heard('next', n))
do('avt', 'SetNextAVTransportURI', NextURI='', NextURIMetaData='')
until(lambda: said[-1] == 'next ' or said[-1] == 'next')
finger('g')
check(whole('d1', n) and until(lambda: state() == 'STOPPED') and not heard('gapless', n), 'none after all', said[n:])
n = len(said)
finger('h')
put('fast', 'e1', size)
play()
playing()
u = follow('fast', 'e2', size)
until(lambda: heard('next', n))
put('fast', 'e2', size)
play()
finger('g')
check(whole('e2', n) and asked['/fast/e2'] == 1, 'one that is here already is not asked for again', (asked, said[n:]))
until(lambda: state() == 'STOPPED')

# ---- songs that do not come
e0, n = len(events), len(said)
put('gone', 'x')
play()
check(until(lambda: do('avt', 'GetTransportInfo') == {'CurrentTransportState': 'STOPPED', 'CurrentTransportStatus': 'ERROR_OCCURRED', 'CurrentSpeed': '1'}), 'a link that ran out', state())
check(until(lambda: heard('sorry', n)) and until(lambda: ev(e0, TransportStatus='ERROR_OCCURRED')), 'is said on both')
put('page', 'y')
play()
check(until(lambda: do('avt', 'GetTransportInfo')['CurrentTransportStatus'] == 'ERROR_OCCURRED'), 'a page is no song')
put('later', 'z')
play()
until(lambda: do('avt', 'GetTransportInfo')['CurrentTransportStatus'] == 'ERROR_OCCURRED')
finger('h')
play()
ok = playing()
finger('g')
check(ok and whole('z'), 'another try can work')
check(do('avt', 'SetAVTransportURI', CurrentURI='file:///etc/passwd', CurrentURIMetaData='') == 716, 'only the web')
check(do('avt', 'SetAVTransportURI', CurrentURI='http://127.0.0.1/a\r\nX: y', CurrentURIMetaData='') == 716, 'and one line')
n = len(said)
put('nolength', 'w')
play()
check(whole('w', n), 'a server that tells no length', said[n:])
until(lambda: state() == 'STOPPED')

# ---- it starts where the phone says
n = len(said)
put('crawl', 'g', 600000)
do('avt', 'Seek', Unit='REL_TIME', Target='0:00:00.500')
play()
check(until(lambda: heard('from 500', n)), 'from the middle', said[n:])
do('avt', 'Stop')

# ---- a finger on the player
n = len(said)
finger('h')
put('fast', 'h1', 3000000)
play()
playing()
follow('fast', 'h2')
finger('p')
check(until(lambda: state() == 'PAUSED_PLAYBACK'), 'paused on the player')
finger('p')
check(until(lambda: state() == 'PLAYING'), 'and on')
finger('s')
check(until(lambda: state() == 'STOPPED'), 'stopped on the player')
time.sleep(1)
check(state() == 'STOPPED' and not heard('cast', len(said)), 'the next one does not start by itself')
play()
playing()
finger('o')
check(until(lambda: state() == 'STOPPED'), "the player's own music")
finger('q')

# ---- volume
e0 = len(events)
n = len(said)
put('fast', 'v', 3000000)
play()
playing()
do('rcs', 'SetVolume', Channel='Master', DesiredVolume=30)
check(do('rcs', 'GetVolume', Channel='Master')['CurrentVolume'] == '30', 'volume')
do('rcs', 'SetMute', Channel='Master', DesiredMute=1)
check(do('rcs', 'GetMute', Channel='Master')['CurrentMute'] == '1' and until(lambda: any(e[0] == '/rcs' and e[3].get('Mute') == '1' for e in events[e0:])), 'mute')
until(lambda: heard('volume 0', n))
k = len(said)
do('rcs', 'SetMute', Channel='Master', DesiredMute=0)
until(lambda: heard('volume 30', k))
finger('g')
check(do('rcs', 'GetVolume', Channel='Master')['CurrentVolume'] == '30' and do('rcs', 'GetMute', Channel='Master')['CurrentMute'] == '0', 'and back')

# ---- a cover's address that brings lines of its own; a song made of empty parts
n = len(said)
put('fast', 'lines', art='http://127.0.0.1:%d/pic/lines HTTP/1.1\r\nX-A: b\r\nY:' % media)
play()
check(whole('lines', n) and not any('/pic/lines' in k for k in asked), 'no lines of its own in our request', asked)
until(lambda: state() == 'STOPPED')
n = len(said)
songs['parts'] = b'fLaC' + b'\x01\0\0\0' * 100000 + song('parts', 1000000)[4:]
put('slow', 'parts', 1500000)
play()
check(whole('parts', n) and heard('here "parts"', n), 'one made of empty parts waits for its end', said[n:])
until(lambda: state() == 'STOPPED')

# ---- a full card is said, and nothing of the song stays on it
n = len(said)
finger('f')
until(lambda: heard('card full', n))
put('fast', 'full')
play()
check(until(lambda: heard('sorry', n)) == 'sorry, full' and heard('the card is full', n) and not any(x.endswith('.part') for x in os.listdir(cast)), 'the card is full', said[n:])
finger('r')

# ---- the card goes to a computer
put('crawl', 'k', 2000000)
play()
until(lambda: sent.get('/crawl/k', 0) > 50000)
finger('u')
until(lambda: heard('card away'))
had = {x: os.path.getsize(cast + '/' + x) for x in os.listdir(cast)}
time.sleep(.5)
check(had == {x: os.path.getsize(cast + '/' + x) for x in os.listdir(cast)} and state() == 'NO_MEDIA_PRESENT', 'nothing is written then')
finger('b')
r = ask('UNSUBSCRIBE', '/evt/avt', {'SID': sid})
check(r[0] == 200, 'the phone has heard enough', (r, events[-2:]))
seq = [e[1] for e in events if e[0] == '/avt' and e[2] == sid]
check(seq == list(range(len(seq))), 'its news came in order', seq)

# ---- phones that take the call and say nothing
deaf = socket.socket()
deaf.bind(('127.0.0.1', 0))
deaf.listen(64)
st, _, h = ask('SUBSCRIBE', '/evt/avt', {'CALLBACK': '<%s/avt>' % cb, 'NT': 'upnp:event'})
for i in range(6):
    ask('SUBSCRIBE', '/evt/avt', {'CALLBACK': '<http://127.0.0.1:%d/x>' % deaf.getsockname()[1], 'NT': 'upnp:event'})
def trip():
    t = time.time()
    state()
    return time.time() - t


slow = max(trip() for i in range(10))        # this computer now: a phone waited for costs seconds more than this
e0 = len(events)
put('fast', 'z')
play()
check(until(lambda: ev(e0, TransportState='PLAYING') or ev(e0, TransportState='STOPPED'), 12 + 30 * slow), 'another still hears', (st, events[e0:]))
put('fast', 'z2')
time.sleep(.5)
t = time.time()
p.stdin.close()
p.wait(120)
check(time.time() - t < 4 + 30 * slow, 'and it is turned off without them', time.time() - t)
check(p.returncode == 0 and until(lambda: heard('down')), 'it ends', (p.returncode, said[-20:]))
print('dlna test: %d checks, %d bad' % (checks, bad))
sys.exit(bad != 0)

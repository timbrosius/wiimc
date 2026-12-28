# server.py <port> <mp3>: a song server that misbehaves in the way its address asks for
import socket, sys, threading, time, re
data = open(sys.argv[2], 'rb').read(); hits = {}
def reply(c, start, body_len=None, partial=False, extra=''):
    n = len(data) - start
    c.sendall(('HTTP/1.1 %s\r\nServer: test\r\nContent-Type: audio/mpeg\r\nAccept-Ranges: bytes\r\nContent-Length: %d\r\n%s%sConnection: close\r\n\r\n'
        % ('206 Partial Content' if partial else '200 OK', n, 'Content-Range: bytes %d-%d/%d\r\n' % (start, len(data) - 1, len(data)) if partial else '', extra)).encode())
def handle(c):
    try:
        req = b''
        while b'\r\n\r\n' not in req:
            d = c.recv(4096)
            if not d: return
            req += d
        path = req.split()[1].decode(); m = re.search(rb'Range: bytes=(\d+)', req); start = int(m[1]) if m else 0
        kind = path.strip('/').split('/')[0]; n = hits[path] = hits.get(path, 0) + 1
        print('%6.1f' % (time.time() - T0), path, 'request', n, 'from', start, flush=True)
        if kind in ('silent', 'quiet'): time.sleep(1e4)                       # takes the request, never answers
        if kind == 'refuse2' and n > 1: return                     # only the first request is served
        if kind == 'silent2' and n > 1: time.sleep(1e4)            # every request after the first is left waiting
        if kind == 'headslow': 
            for ch in b'HTTP/1.1 200 OK\r\n': c.sendall(bytes([ch])); time.sleep(5)
        if start >= len(data): c.sendall(b'HTTP/1.1 416 No\r\nContent-Length: 0\r\nConnection: close\r\n\r\n'); return
        reply(c, start, partial=start > 0)
        if kind == 'headonly': time.sleep(1e4)                     # the answer's head, then nothing
        sent = start; limit = {'stall': 300, 'stall8k': 8192, 'stall64k': 65536, 'cut64k': 65536}.get(kind.split('-')[0])
        while sent < len(data):
            step = 1400
            if kind == 'trickle': step = 200
            if limit is not None and sent - start >= limit:
                if kind.startswith('cut'): return
                time.sleep(1e4)
            if limit is not None: step = min(step, limit - (sent - start))
            c.sendall(data[sent:sent+step]); sent += step
            if kind == 'trickle': time.sleep(1)
    except OSError: pass
    finally: c.close()
T0 = time.time(); s = socket.socket(); s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1); s.bind(('127.0.0.1', int(sys.argv[1]))); s.listen(50)
while True: c, _ = s.accept(); threading.Thread(target=handle, args=(c,), daemon=True).start()

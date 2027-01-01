import http.server,socketserver,time,os,sys
T0=time.time(); MODE=os.environ.get('MODE',''); SPEED=int(os.environ.get('SPEED','0')); tok=0; born={}
def segs(n): 
    L=open(n+'.m3u8').read().split('\n'); return [(float(L[i][8:-1]),L[i+1]) for i in range(len(L)) if L[i].startswith('#EXTINF')]
S={'h':segs('h'),'l':segs('l')}
class H(http.server.BaseHTTPRequestHandler):
    protocol_version='HTTP/1.1'
    def log_message(s,*a): pass
    def body(s,d,ch=True):
        s.send_response(200)
        if ch: s.send_header('Transfer-Encoding','chunked')
        else: s.send_header('Content-Length',str(len(d)))
        s.end_headers()
        for i in range(0,len(d),7000):
            c=d[i:i+7000]
            s.wfile.write((b'%x\r\n'%len(c)+c+b'\r\n') if ch else c)
            if SPEED: s.wfile.flush(); time.sleep(len(c)/SPEED)
        if ch: s.wfile.write(b'0\r\n\r\n')
    def no(s,c): s.send_response(c); s.send_header('Content-Length','3'); s.end_headers(); s.wfile.write(b'no\n')
    def do_GET(s):
        global tok
        p=s.path; t=time.time()-T0
        if p.startswith('/master'):
            tok+=1; born[tok]=t
            s.body(('#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=6000000,CODECS="avc1.64001F,mp4a.40.2",RESOLUTION=1280x720,FRAME-RATE=60\nhttps://x/p/%d/x\n'
             '#EXT-X-STREAM-INF:BANDWIDTH=330000,CODECS="avc1.4D400D,mp4a.40.2",RESOLUTION=426x240,FRAME-RATE=30,CLOSED-CAPTIONS=NONE\nhttps://x/p/%d/l\n'
             '#EXT-X-STREAM-INF:BANDWIDTH=1000000,CODECS="avc1.4D401E,mp4a.40.2",RESOLUTION=640x360,FRAME-RATE=30,CLOSED-CAPTIONS=NONE\nhttps://x/p/%d/h\n'%(tok,tok,tok)).encode()); return
        _,k,tk,n=p.split('/')[:4]
        if MODE=='refuse' and t-born[int(tk)]>15: return s.no(403)
        if k=='p':
            L=S[n]; end=min(10+int(t/2),len(L)); beg=max(0,end-10)
            o='#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:2\n#EXT-X-MEDIA-SEQUENCE:%d\n'%(beg+700)
            for i in range(beg,end): o+='#EXTINF:%.3f,\nhttps://x/s/%s/%s/%d/seg.ts\n'%(L[i][0],tk,n,i+700)
            if end==len(L): o+='#EXT-X-ENDLIST\n'
            s.body(o.encode(),True)
        else:
            i=int(p.split('/')[4])-700
            if MODE=='hole' and 14<=i<17: return s.no(404)
            s.body(open('%s%d.ts'%(n,i),'rb').read(), i%2==0)
class V(socketserver.ThreadingMixIn,http.server.HTTPServer): daemon_threads=True; allow_reuse_address=True
V(('127.0.0.1',8099),H).serve_forever()

#!/bin/bash
# Part of app.sh.
set -e
. /opt/axis/acapsdk/environment-setup* >/dev/null
P=/usr/local/packages/dragon_game; mkdir -p $P/localdata; cp -r /src/app/{settings,clips,html,manifest.json} $P/
cd /src/app; mkdir -p /b
$CC $CFLAGS $(pkg-config --cflags glib-2.0 gio-2.0) -std=gnu11 -U_FORTIFY_SOURCE -g -Wall main.c game.c wav.c lights.c sound.c cJSON.c http.c settings.c files.c engine/*.c ../tests/fake_sensor.c -o /b/dragon_game $(pkg-config --libs glib-2.0 gio-2.0) -lssl -lcrypto -lpthread -lm
python3 - <<'PY' &
# Serves the page and passes API calls on, as the device's web server does.
import http.server,urllib.request,urllib.error,os
R='/src/app/html'
class H(http.server.SimpleHTTPRequestHandler):
    def __init__(s,*a,**k): super().__init__(*a,directory=R,**k)
    def log_message(s,*a): pass
    def api(s,body=None):
        q=urllib.request.Request('http://127.0.0.1:2231/local/dragon_game'+s.path,data=body,headers={'Content-Type':s.headers.get('Content-Type') or ''} if body is not None else {})
        try: r=urllib.request.urlopen(q); c=r.status
        except urllib.error.HTTPError as e: r=e; c=e.code
        except Exception: s.send_error(503); return
        d=r.read(); s.send_response(c); s.send_header('Content-Type',r.headers.get('Content-Type','')); s.send_header('X-Content-Type-Options','nosniff'); s.send_header('Content-Security-Policy',"default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; object-src 'none'"); # as on the device
        s.end_headers(); s.wfile.write(d)
    def do_GET(s):
        s.api() if s.path.strip('/') in('settings','status','lines','control','mood','live','livescript') else super().do_GET()
    def do_POST(s): s.api(s.rfile.read(int(s.headers.get('Content-Length',0))))
http.server.ThreadingHTTPServer(('0.0.0.0',8099),H).serve_forever()
PY
L=/opt/axis/acapsdk/sysroots/aarch64
exec $L/usr/lib/ld-linux-aarch64.so.1 --library-path $L/usr/lib:$L/lib /b/dragon_game

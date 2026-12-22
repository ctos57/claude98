# Puente ClaudeWin9x falso para probar Claude98.exe con wine sin gastar cuota.
# Uso: python3 puente_falso.py registro.log  (escucha en 127.0.0.1:15000; en
# tunel98.ini de la copia de prueba, tunel1=15000: el exe usara este puente).
# Mensajes que entiende: permisos, ficheros, largo, lento, fin; lo demas lo repite.
import json, sys, threading
from http.server import ThreadingHTTPServer, BaseHTTPRequestHandler
from urllib.parse import urlparse
L = threading.Lock()
salida, fs, cmd, perm = [], [], [], []
registro = open(sys.argv[1], 'w')
def log(*a):
    print(*a, file=registro, flush=True)
class H(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def responder(self, obj):
        b = json.dumps(obj).encode()
        self.send_response(200); self.send_header('Content-Type','application/json')
        self.send_header('Content-Length', str(len(b))); self.end_headers(); self.wfile.write(b)
    def do_GET(self):
        p = urlparse(self.path).path
        with L:
            if p == '/output':
                if salida:
                    o = salida.pop(0)
                    if o == 'STOP': return self.responder({'output':'', 'status':'stopped'})
                    return self.responder({'output': o, 'status':'running'})
                return self.responder({'output':'', 'status':'running'})
            if p == '/fs/poll':
                return self.responder(dict(has_pending=True, **fs.pop(0)) if fs else {'has_pending':False})
            if p == '/cmd/poll':
                return self.responder(dict(has_pending=True, **cmd.pop(0)) if cmd else {'has_pending':False})
            if p == '/approval/poll':
                return self.responder(dict(has_pending=True, **perm.pop(0)) if perm else {'has_pending':False})
        self.responder({})
    def do_POST(self):
        p = urlparse(self.path).path
        n = int(self.headers.get('Content-Length') or 0)
        body = self.rfile.read(n).decode('utf-8')  # falla si no es UTF-8
        d = json.loads(body) if body else {}
        log('POST', p, json.dumps(d, ensure_ascii=False)[:300])
        with L:
            if p == '/start': return self.responder({'session_id':'s1'})
            if p == '/input':
                t = d['text']
                if 'permisos' in t:
                    perm.append({'approval_id':'a1','tool_name':'Bash','tool_input':'{"command":"dir C:\\\\ /w"} → ñ'})
                    perm.append({'approval_id':'a2','tool_name':'Write','tool_input':'{"file_path":"C:\\\\x.txt"}'})
                    salida.append('Pidiendo permisos…\n')
                elif 'ficheros' in t:
                    fs.append({'op_id':'f1','operation':'mkdir','path':'pruebagui'})
                    fs.append({'op_id':'f2','operation':'write','path':'pruebagui/señal.txt','content':'línea uno\nlínea dos\n'})
                    fs.append({'op_id':'f3','operation':'list','path':'pruebagui'})
                    cmd.append({'cmd_id':'c1','command':'dir /b','working_directory':'pruebagui'})
                    salida.append('Hecho: carpeta, fichero y dir ✓\n')
                elif 'largo' in t:
                    for k in range(8):
                        salida.append(''.join(f'bloque {k} línea {i:04d} ─── {"x"*40}\n' for i in range(300)))
                    salida.append('FIN DEL TEXTO LARGO\n')
                elif 'formato' in t:
                    salida.append('## Resumen del proyecto\n\nHe revisado **tres ficheros** y todo parece *correcto*. Detalles:\n\n- `CLAUDE98.C`: la ventana principal\n- `TEXTO.C`: conversión de **acentos** (ñ, á, ü)\n  - subpunto con _cursiva_\n\n| Fichero | Líneas |\n|---|---|\n| claude98.c | 2300 |\n| texto.c | 180 |\n\n```c\nint main(void)\n{\n    return 0;\n}\n```\n\n> Nota: esto es una cita.\n\n')
                    salida.append('Última línea sin salto final, que llega ')
                    salida.append('en dos trozos.')
                elif 'despacio' in t:
                    pass
                elif 'lento' in t:
                    def tarde():
                        with L:
                            salida.append('[Using tool: Bash]\n')
                    def final():
                        with L:
                            salida.append('Ya he terminado.\n')
                    threading.Timer(4, tarde).start()
                    threading.Timer(10, final).start()
                elif 'fin' in t:
                    salida.append('Adiós\n'); salida.append('STOP')
                else:
                    salida.append('Respuesta a: ' + t)
            return self.responder({})
# Subidas (puerto 15002): clave\nnombre\ntamano\n + datos -> "OK\n"
import socketserver
class Subida(socketserver.StreamRequestHandler):
    def handle(self):
        self.rfile.readline()
        nombre = self.rfile.readline().decode('utf-8').strip()
        tam = int(self.rfile.readline())
        datos = self.rfile.read(tam)
        import time; time.sleep(4)  # que se note la espera
        log('SUBIDA', nombre, len(datos))
        self.wfile.write(b'OK\n')
socketserver.ThreadingTCPServer.allow_reuse_address = True
threading.Thread(target=socketserver.ThreadingTCPServer(('127.0.0.1', 15002), Subida).serve_forever, daemon=True).start()
ThreadingHTTPServer(('127.0.0.1', 15000), H).serve_forever()

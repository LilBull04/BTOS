# Faux serveur au protocole d'Ollama, pour tester le client de BTOS sans modèle réel.
import json, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *a): open('/tmp/fake_ollama.log','a').write((self.requestline)+"\n")
    def chunk(self, data):
        b = data.encode()
        self.wfile.write(b"%x\r\n" % len(b) + b + b"\r\n"); self.wfile.flush()
    def do_GET(self):
        if self.path == "/api/tags":
            body = json.dumps({"models":[{"name":"llama3.2:3b","size":2019393189},{"name":"mistral:7b","size":4113301824}]}).encode()
            self.send_response(200); self.send_header("Content-Type","application/json"); self.send_header("Content-Length",str(len(body))); self.end_headers(); self.wfile.write(body)
        else: self.send_response(404); self.send_header("Content-Length","0"); self.end_headers()
    def do_POST(self):
        n = int(self.headers.get("Content-Length","0")); req = json.loads(self.rfile.read(n))
        open('/tmp/fake_ollama_req.json','w').write(json.dumps(req, ensure_ascii=False, indent=1))
        q = req["messages"][-1]["content"]
        nb = sum(1 for m in req["messages"] if m["role"]=="user")
        rep = f"Bonjour ! Tu m'as demandé : « {q} ».\n\nJe suis **{req['model']}**, une IA qui tourne en local sur ton PC. C'est le message n°{nb} de notre conversation, et je garde l'historique. Voici une liste :\n- élément un\n- élément deux 🙂"
        self.send_response(200); self.send_header("Content-Type","application/x-ndjson"); self.send_header("Transfer-Encoding","chunked"); self.end_headers()
        for w in rep.split(" "):
            self.chunk(json.dumps({"model":req["model"],"message":{"role":"assistant","content":w+" "},"done":False})+"\n"); time.sleep(0.05)
        self.chunk(json.dumps({"model":req["model"],"message":{"role":"assistant","content":""},"done":True,"total_duration":1})+"\n")
        self.wfile.write(b"0\r\n\r\n"); self.wfile.flush()
ThreadingHTTPServer(("127.0.0.1", 11434), H).serve_forever()

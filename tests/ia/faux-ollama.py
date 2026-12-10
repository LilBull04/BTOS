# Faux serveur au protocole d'Ollama (avec appels d'outils), pour tester BTIA sans modèle réel.
import json, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, *a): pass
    def chunk(self, obj):
        b = (json.dumps(obj) + "\n").encode()
        self.wfile.write(b"%x\r\n" % len(b) + b + b"\r\n"); self.wfile.flush()
    def do_GET(self):
        body = json.dumps({"models":[{"name":"qwen2.5:7b"},{"name":"llama3.2:3b"}]}).encode()
        self.send_response(200); self.send_header("Content-Length",str(len(body))); self.end_headers(); self.wfile.write(body)
    def do_POST(self):
        n = int(self.headers.get("Content-Length","0")); req = json.loads(self.rfile.read(n))
        with open('/tmp/fake_reqs.jsonl','a') as f: f.write(json.dumps(req, ensure_ascii=False) + "\n")
        msgs = req["messages"]; last = msgs[-1]
        self.send_response(200); self.send_header("Transfer-Encoding","chunked"); self.end_headers()
        calls = []
        if last["role"] == "user" and "tools" in req:
            q = last["content"].lower()
            if "liste" in q: calls = [("lister_fichiers", {"dossier": "/"})]
            if "note" in q: calls = [("ecrire_fichier", {"chemin": "/Documents/Notes de BTIA.txt", "contenu": "Notes créées par BTIA\n- penser à tester BTOS\n- montrer à Nathan"}), ("changer_reglage", {"nom": "fond_ecran", "valeur": "ocean"}), ("ouvrir", {"cible": "/Documents/Notes de BTIA.txt"})]
            if "calcule" in q: calls = [("executer_javascript", {"code": "let s=0; for (let i=1;i<=100;i++) s+=i; console.log('Somme de 1 à 100 =', s)"})]
            if "terminal" in q: calls = [("commande_terminal", {"commande": "ver"})]
            if "supprime" in q: calls = [("supprimer", {"chemin": "/Documents/Lisez-moi.txt"})]
        if calls:
            self.chunk({"message":{"role":"assistant","content":"","tool_calls":[{"function":{"name":n_,"arguments":a}} for n_,a in calls]},"done":False})
        else:
            results = []
            for m in reversed(msgs):
                if m["role"] == "tool": results.insert(0, m["content"])
                else: break
            txt = ("C'est fait ! Voici ce que les outils m'ont répondu :\n" + "\n".join("- " + r.replace("\n", " | ") for r in results)) if results else "Bonjour, je suis BTIA. Que veux-tu que je fasse sur BTOS ?"
            for w in txt.split(" "):
                self.chunk({"message":{"role":"assistant","content":w+" "},"done":False}); time.sleep(0.02)
        self.chunk({"message":{"role":"assistant","content":""},"done":True})
        self.wfile.write(b"0\r\n\r\n"); self.wfile.flush()
ThreadingHTTPServer(("127.0.0.1", 11434), H).serve_forever()

#!/usr/bin/env python3
"""
ITT440 – Python Socket Client (Container: client-python)
Upgraded with ThreadingHTTPServer, Slash Command Engine, and SSE push.

V2 fixes: mutex-guarded connected flag & connect_to_server(),
          SSE (/events) replaces 1s polling, slash-command dispatch dict,
          HTML template loaded from file.
"""

import socket
import threading
import time
import json
import os
import queue
import datetime
from http.server         import ThreadingHTTPServer, BaseHTTPRequestHandler
from urllib.parse        import urlparse, parse_qs

# ── Config ────────────────────────────────────────────────────────────────────
SERVER_HOST  = os.getenv("SERVER_HOST", "server-python")
SERVER_PORT  = int(os.getenv("SERVER_PORT", "5001"))
WEB_PORT     = int(os.getenv("WEB_PORT",   "8080"))
CLIENT_USER  = os.getenv("CLIENT_USER",    "WebUser")

# ── Shared state ──────────────────────────────────────────────────────────────
message_queue: queue.Queue   = queue.Queue(maxsize=200)
server_sock:   socket.socket | None = None
sock_lock      = threading.Lock()
state_lock     = threading.Lock()       # guards connected, username, reconnect
connected      = False
username       = CLIENT_USER

# SSE client queues – each connected browser gets its own queue
sse_queues: list[queue.Queue] = []
sse_lock = threading.Lock()


# ── SSE push ──────────────────────────────────────────────────────────────────
def sse_broadcast(pkt: dict):
    """Push a packet to all connected SSE clients."""
    data = json.dumps(pkt, default=str)
    with sse_lock:
        dead = []
        for q in sse_queues:
            try:
                q.put_nowait(data)
            except queue.Full:
                dead.append(q)
        for q in dead:
            sse_queues.remove(q)


def sse_register() -> queue.Queue:
    """Create and register a new per-client SSE queue."""
    q: queue.Queue = queue.Queue(maxsize=500)
    with sse_lock:
        sse_queues.append(q)
    return q


def sse_unregister(q: queue.Queue):
    with sse_lock:
        try:
            sse_queues.remove(q)
        except ValueError:
            pass


# ── Socket connection ─────────────────────────────────────────────────────────
def send_to_server(payload: dict) -> bool:
    global server_sock
    with sock_lock:
        if server_sock is None:
            return False
        try:
            server_sock.sendall((json.dumps(payload) + "\n").encode())
            return True
        except Exception as e:
            print(f"[Client] Send error: {e}")
            return False


def socket_reader():
    global server_sock, connected
    buffer = ""
    while True:
        with sock_lock:
            sock = server_sock
        if sock is None:
            time.sleep(1)
            continue
        try:
            chunk = sock.recv(4096).decode(errors="replace")
            if not chunk:
                raise ConnectionResetError
            buffer += chunk
            while "\n" in buffer:
                line, buffer = buffer.split("\n", 1)
                line = line.strip()
                if not line:
                    continue
                try:
                    pkt = json.loads(line)
                    sse_broadcast(pkt)               # push directly to SSE
                    try:
                        message_queue.put_nowait(pkt)  # keep legacy queue too
                    except queue.Full:
                        pass
                except json.JSONDecodeError:
                    pass
        except Exception as e:
            print(f"[Client] Socket read error: {e}")
            with sock_lock:
                if server_sock:
                    try:
                        server_sock.close()
                    except Exception:
                        pass
                    server_sock = None
            with state_lock:
                connected = False
            sse_broadcast({"type": "system",
                           "msg": "Connection lost, reconnecting…"})
            time.sleep(3)
            connect_to_server()


def connect_to_server():
    global server_sock, connected, username
    # Close any existing connection (brief lock)
    with sock_lock:
        if server_sock is not None:
            try:
                server_sock.close()
            except Exception:
                pass
            server_sock = None
    with state_lock:
        connected = False
        current_user = username

    for attempt in range(20):
        try:
            s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            s.connect((SERVER_HOST, SERVER_PORT))
            with sock_lock:
                server_sock = s
            with state_lock:
                connected = True
            send_to_server({"type": "JOIN", "username": current_user})
            print(f"[Client] Connected to {SERVER_HOST}:{SERVER_PORT} as {current_user}")
            sse_broadcast({"type": "system",
                           "msg": f"Connected as {current_user}"})
            return
        except Exception as e:
            print(f"[Client] Connect attempt {attempt+1}: {e}")
            time.sleep(3)
    print("[Client] Could not connect to server after 20 attempts.")



# ── HTTP handler ──────────────────────────────────────────────────────────────
class ChatHandler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        pass

    def _json(self, data, status=200):
        body = json.dumps(data).encode()
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _serve_html(self):
        body = HTML_PAGE.encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def _sse(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Cache-Control", "no-cache")
        self.send_header("Connection", "keep-alive")
        self.send_header("X-Accel-Buffering", "no")
        self.end_headers()

        q = sse_register()
        try:
            while True:
                try:
                    data = q.get(timeout=30)
                    self.wfile.write(f"data: {data}\n\n".encode())
                    self.wfile.flush()
                except queue.Empty:
                    self.wfile.write(": keepalive\n\n".encode())
                    self.wfile.flush()
        except (BrokenPipeError, ConnectionResetError, OSError):
            pass
        finally:
            sse_unregister(q)

    def do_GET(self):
        parsed = urlparse(self.path)
        path = parsed.path
        qs = parse_qs(parsed.query)

        if path == "/" or path == "/index.html":
            self._serve_html()
        elif path == "/events":
            self._sse()
        elif path == "/messages":
            packets = []
            while not message_queue.empty():
                try:
                    packets.append(message_queue.get_nowait())
                except queue.Empty:
                    break
            self._json(packets)
        elif path == "/status":
            with state_lock:
                c = connected
            self._json({"connected": c, "server": f"{SERVER_HOST}:{SERVER_PORT}"})
        elif path == "/set_username":
            global username
            val = qs.get("u", [username])[0][:32]
            with state_lock:
                username = val
            connect_to_server()
            self._json({"username": username})
        elif path == "/getpoints":
            user = qs.get("user", ["python_server"])[0]
            ok = send_to_server({"type": "GETPOINTS", "user": user})
            self._json({"queued": ok, "user": user})
        elif path == "/listusers":
            ok = send_to_server({"type": "LISTUSERS"})
            self._json({"queued": ok})
        else:
            self._json({"error": "not found"}, 404)

    def do_POST(self):
        parsed = urlparse(self.path)
        length = int(self.headers.get("Content-Length", 0))
        body = self.rfile.read(length)
        if parsed.path == "/send":
            try:
                data = json.loads(body)
                msg = data.get("msg", "").strip()[:500]
                if msg:
                    send_to_server({"type": "CHAT", "msg": msg})
                self._json({"ok": True})
            except Exception as e:
                self._json({"error": str(e)}, 400)
        else:
            self._json({"error": "not found"}, 404)


# ── Entry point ───────────────────────────────────────────────────────────────
def main():
    global HTML_PAGE

    # Load HTML template
    tmpl_path = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                             "template.html")
    try:
        with open(tmpl_path, "r", encoding="utf-8") as f:
            HTML_PAGE = f.read()
    except FileNotFoundError:
        HTML_PAGE = "<html><body><h1>Template not found</h1></body></html>"

    print(f"[Client] Python Socket Client starting …")
    connect_to_server()
    threading.Thread(target=socket_reader, daemon=True).start()

    print(f"[Client] Multi-Threaded Web UI at http://0.0.0.0:{WEB_PORT}")
    httpd = ThreadingHTTPServer(("0.0.0.0", WEB_PORT), ChatHandler)
    httpd.serve_forever()


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""
ITT440 – Python Socket Server (Container: server-python)
Responsibilities:
  1. Accept client connections (TCP, port 5001)
  2. Broadcast chat messages to all connected clients
  3. Update socket_stats table (user='python_server') every 30 seconds
  4. Respond to GETPOINTS queries from clients

V2 fixes: connection pooling (mysql.connector.pooling), broadcast lock
          granularity – snapshot clients under lock, send outside lock.
"""

import socket
import threading
import time
import datetime
import mysql.connector
from mysql.connector.pooling import MySQLConnectionPool
import os
import json
from contextlib import contextmanager

# ── Configuration ────────────────────────────────────────────────────────────
HOST        = "0.0.0.0"
PORT        = 5001
DB_HOST     = os.getenv("DB_HOST", "db")
DB_USER     = os.getenv("DB_USER", "appuser")
DB_PASS     = os.getenv("DB_PASS", "apppass")
DB_NAME     = os.getenv("DB_NAME", "chatdb")
SERVER_USER = "python_server"
UPDATE_INTERVAL = 30  # seconds

# ── State ─────────────────────────────────────────────────────────────────────
clients: dict[socket.socket, str] = {}   # sock -> username
lock = threading.Lock()
pool: MySQLConnectionPool | None = None


# ── Database helpers ──────────────────────────────────────────────────────────
def init_pool():
    global pool
    pool = MySQLConnectionPool(
        pool_name="chatpool", pool_size=5,
        host=DB_HOST, user=DB_USER,
        password=DB_PASS, database=DB_NAME
    )

@contextmanager
def get_conn():
    """Yield a pooled connection with auto-close."""
    conn = None
    try:
        conn = pool.get_connection()
        yield conn
    finally:
        if conn:
            try:
                conn.close()
            except Exception:
                pass


def update_points():
    """Increment python_server's points and refresh timestamp every 30 s."""
    while True:
        time.sleep(UPDATE_INTERVAL)
        try:
            with get_conn() as conn:
                cur = conn.cursor()
                cur.execute(
                    "UPDATE socket_stats SET points = points + 1, "
                    "datetime_stamp = %s WHERE user = %s",
                    (datetime.datetime.now(), SERVER_USER)
                )
                conn.commit()
                cur.close()
            print(f"[DB] {SERVER_USER} points updated at {datetime.datetime.now()}")
        except Exception as e:
            print(f"[DB] Update error: {e}")


def get_points_from_db(user: str) -> dict:
    """Fetch latest points & timestamp for a given user."""
    try:
        with get_conn() as conn:
            cur = conn.cursor(dictionary=True)
            cur.execute(
                "SELECT user, points, datetime_stamp FROM socket_stats WHERE user = %s",
                (user,)
            )
            row = cur.fetchone()
            cur.close()
        if row:
            row["datetime_stamp"] = str(row["datetime_stamp"])
        return row or {}
    except Exception as e:
        print(f"[DB] Read error: {e}")
        return {}


def save_chat_message(username: str, message: str):
    """Persist a chat message to chat_messages table."""
    try:
        with get_conn() as conn:
            cur = conn.cursor()
            cur.execute(
                "INSERT INTO chat_messages (username, message) VALUES (%s, %s)",
                (username, message)
            )
            conn.commit()
            cur.close()
    except Exception as e:
        print(f"[DB] Chat save error: {e}")


def get_recent_messages(limit: int = 20) -> list:
    """Retrieve last N chat messages."""
    try:
        with get_conn() as conn:
            cur = conn.cursor(dictionary=True)
            cur.execute(
                "SELECT username, message, created_at FROM chat_messages "
                "ORDER BY created_at DESC LIMIT %s",
                (limit,)
            )
            rows = cur.fetchall()
            cur.close()
        for r in rows:
            r["created_at"] = str(r["created_at"])
        return list(reversed(rows))
    except Exception as e:
        print(f"[DB] Read chat error: {e}")
        return []


# ── Broadcast ─────────────────────────────────────────────────────────────────
def broadcast(payload: dict, exclude: socket.socket | None = None):
    """Send JSON payload to all connected clients (lock held only for snapshot)."""
    data = (json.dumps(payload) + "\n").encode()
    with lock:
        targets = list(clients.items())  # snapshot (sock, username)
    dead = []
    for sock, _username in targets:
        if sock is exclude:
            continue
        try:
            sock.sendall(data)
        except Exception:
            dead.append(sock)
    for sock in dead:
        remove_client(sock)


def send_to(sock: socket.socket, payload: dict):
    """Send JSON payload to a single client."""
    try:
        sock.sendall((json.dumps(payload) + "\n").encode())
    except Exception:
        remove_client(sock)


# ── Client management ─────────────────────────────────────────────────────────
def remove_client(sock: socket.socket):
    with lock:
        username = clients.pop(sock, None)
    if username:
        print(f"[Server] {username} disconnected.")
        broadcast({"type": "system", "msg": f"{username} has left the chat."})
    try:
        sock.close()
    except Exception:
        pass


def handle_client(conn: socket.socket, addr):
    """Handle a single client connection."""
    print(f"[Server] New connection from {addr}")
    buffer = ""

    # First message must be JOIN
    try:
        conn.settimeout(10)
        data = conn.recv(1024).decode(errors="replace")
        conn.settimeout(None)
    except Exception:
        conn.close()
        return

    try:
        msg = json.loads(data.strip())
    except json.JSONDecodeError:
        conn.close()
        return

    if msg.get("type") != "JOIN":
        conn.close()
        return

    username = msg.get("username", "Anonymous")[:32]
    with lock:
        clients[conn] = username

    print(f"[Server] {username} joined from {addr}")

    # Send chat history
    history = get_recent_messages()
    send_to(conn, {"type": "history", "messages": history})

    # Notify others
    broadcast(
        {"type": "system", "msg": f"{username} has joined the chat."},
        exclude=conn
    )
    send_to(conn, {"type": "system", "msg": f"Welcome, {username}! You are connected to the Python server."})

    # Main receive loop
    buffer = ""
    try:
        while True:
            chunk = conn.recv(4096).decode(errors="replace")
            if not chunk:
                break
            buffer += chunk
            while "\n" in buffer:
                line, buffer = buffer.split("\n", 1)
                line = line.strip()
                if not line:
                    continue
                try:
                    pkt = json.loads(line)
                except json.JSONDecodeError:
                    continue

                ptype = pkt.get("type")

                if ptype == "CHAT":
                    text = pkt.get("msg", "")[:500]
                    print(f"[Chat] {username}: {text}")
                    save_chat_message(username, text)
                    broadcast(
                        {"type": "chat", "username": username,
                         "msg": text, "ts": str(datetime.datetime.now())},
                        exclude=None   # include sender so they see it echoed
                    )

                elif ptype == "GETPOINTS":
                    target = pkt.get("user", SERVER_USER)
                    row    = get_points_from_db(target)
                    send_to(conn, {"type": "points", "data": row})

                elif ptype == "LISTUSERS":
                    with lock:
                        user_list = list(clients.values())
                    send_to(conn, {"type": "users", "users": user_list})

    except Exception as e:
        print(f"[Server] Error with {username}: {e}")
    finally:
        remove_client(conn)


# ── Entry point ───────────────────────────────────────────────────────────────
def main():
    print(f"[Server] Python Socket Server starting on port {PORT} …")

    # Wait for DB to be ready, then start background updater
    init_pool()
    threading.Thread(target=update_points, daemon=True).start()
    print("[Server] DB connected. Background updater running every 30 s.")

    server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server.bind((HOST, PORT))
    server.listen(50)
    print(f"[Server] Listening on {HOST}:{PORT}")

    while True:
        conn, addr = server.accept()
        t = threading.Thread(target=handle_client, args=(conn, addr), daemon=True)
        t.start()


if __name__ == "__main__":
    main()

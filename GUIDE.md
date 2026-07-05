# ITT440 Group Project — Multi-User Chat App with Docker
### Step-by-Step Setup & Submission Guide

---

## Project Overview

| Container | Language | Role | Port |
|---|---|---|---|
| `db` | MySQL 8 | Database — stores `socket_stats` & chat messages | 3306 |
| `server-python` | Python 3 | TCP Socket Server — chat relay, DB updater | 5001 |
| `server-c` | C | TCP Socket Server — point tracker, chat relay | 5002 |
| `client-python` | Python 3 | TCP Socket Client + Web Chat UI | 8080 |
| `client-c` | C | TCP Socket Client — background poller | — |

All containers share a Docker bridge network called `itt440_chatnet`, allowing them to reach each other by service name (e.g. `server-python`, `db`).

---

## Prerequisites

Install the following on your machine before starting:

- **Docker Desktop** (Windows/macOS) or **Docker Engine + Docker Compose** (Linux)
  - Download: https://www.docker.com/products/docker-desktop/
- **Git** (optional, for version control between group members)
- A terminal (PowerShell, CMD, or bash)

---

## Step 1 — Install Docker

### Windows
1. Download Docker Desktop from https://www.docker.com/
2. Run the installer. Enable **WSL 2** when prompted (recommended).
3. Restart your computer.
4. Open PowerShell and verify:
   ```powershell
   docker --version
   docker compose version
   ```

### Linux (Ubuntu/Debian)
```bash
sudo apt-get update
sudo apt-get install -y docker.io docker-compose-plugin
sudo usermod -aG docker $USER
newgrp docker
docker --version
```

---

## Step 2 — Project File Structure

Your project folder must look exactly like this:

```
itt440-chat/
├── docker-compose.yml
├── db/
│   └── init.sql
├── server-python/
│   ├── Dockerfile
│   └── server.py
├── server-c/
│   ├── Dockerfile
│   └── server.c
├── client-python/
│   ├── Dockerfile
│   └── client.py
└── client-c/
    ├── Dockerfile
    └── client.c
```

Download the provided zip and extract it, or create each file manually using the contents provided.

---

## Step 3 — Understanding the Architecture

```
┌─────────────────────────────────────────────────────────────┐
│                    itt440_chatnet (bridge)                  │
│                                                             │
│  ┌──────────┐     SQL      ┌──────────────────────────────┐ │
│  │    db    │◄────────────►│       server-python          │ │
│  │ MySQL 8  │              │   Python TCP :5001           │ │
│  │  :3306   │              │  • Relay chat messages       │ │
│  └──────────┘              │  • Update DB every 30s       │ │
│       ▲                    └──────────┬───────────────────┘ │
│       │ SQL                           │ TCP                 │
│  ┌────┴─────┐                         │                     │
│  │ server-c │              ┌──────────▼───────────────────┐ │
│  │  C :5002 │              │       client-python          │ │
│  │ • Update │◄─────────────│  Python TCP + HTTP :8080     │ │
│  │   DB/30s │  TCP         │  • Web Chat UI               │ │
│  └────▲─────┘              │  • Polls server for msgs     │ │
│       │ TCP                └──────────────────────────────┘ │
│  ┌────┴─────┐                                               │
│  │ client-c │                                               │
│  │  C worker│                                               │
│  │ • GETPTS │                                               │
│  │   /30s   │                                               │
│  └──────────┘                                               │
└─────────────────────────────────────────────────────────────┘
```

**Data flow for a chat message:**
1. User types in web browser → HTTP POST to `client-python:8080/send`
2. `client-python` sends `{"type":"CHAT","msg":"..."}` over TCP to `server-python:5001`
3. `server-python` saves message to `db.chat_messages` table
4. `server-python` broadcasts the message to **all** connected TCP clients
5. `client-python` receives broadcast → serves it via `/messages` polling endpoint
6. Browser polls `/messages` every second → displays new messages

---

## Step 4 — Build and Launch All Containers

Open a terminal in the `itt440-chat/` directory and run:

```bash
# Build all images and start all containers in the background
docker compose up --build -d
```

This will:
- Pull the MySQL 8 base image
- Build the Python server image
- Build the C server image (compiles your C code inside Docker)
- Build the Python client image
- Build the C client image
- Create the shared `itt440_chatnet` network
- Start all 5 containers

**First build takes 2–5 minutes** due to compilation and image downloads.

---

## Step 5 — Verify All Containers Are Running

```bash
docker compose ps
```

Expected output (all should show `running` or `Up`):

```
NAME                    SERVICE          STATUS     PORTS
itt440_db               db               running    0.0.0.0:3306->3306/tcp
itt440_server_python    server-python    running    0.0.0.0:5001->5001/tcp
itt440_server_c         server-c         running    0.0.0.0:5002->5002/tcp
itt440_client_python    client-python    running    0.0.0.0:8080->8080/tcp
itt440_client_c         client-c         running
```

If any container shows `Exited`, check its logs (see Step 6).

---

## Step 6 — View Container Logs

```bash
# Watch all logs simultaneously
docker compose logs -f

# Watch a specific container
docker compose logs -f server-python
docker compose logs -f server-c
docker compose logs -f client-python
docker compose logs -f client-c
docker compose logs -f db
```

**What healthy logs look like:**

`server-python`:
```
[Server] Python Socket Server starting on port 5001 …
[DB] Connected to MySQL
[Server] DB connected. Background updater running every 30 s.
[Server] Listening on 0.0.0.0:5001
```

`server-c`:
```
[C-Server] Starting on port 5002 …
[DB] Connected to MySQL
[C-Server] Listening on 0.0.0.0:5002
```

`client-python`:
```
[Client] Connecting to server-python:5001
[Client] Connected to server-python:5001 as WebUser
[Client] Web UI available at http://0.0.0.0:8080
```

`client-c`:
```
[C-Client] Connected to server-c:5002
[C-Client][HH:MM:SS] {"type":"system","msg":"Connected to C server (port 5002)"}
```

---

## Step 7 — Use the Chat Application

1. Open your browser and go to: **http://localhost:8080**
2. Enter a username in the name field and click **Set Name**
3. Type a message in the input box and press **Enter** or click **Send**
4. To test multi-user: open another browser tab (or a different browser) and go to the same URL

### Toolbar buttons
| Button | What it does |
|---|---|
| 📊 Python Server Points | Fetches `python_server` row from `socket_stats` via the Python TCP server |
| 📊 C Server Points | Fetches `c_server` row from `socket_stats` via the Python TCP server |
| 👥 List Users | Lists all currently connected usernames |
| 🗑 Clear View | Clears your local message view (does not delete from DB) |

---

## Step 8 — Verify the Database

Connect to the MySQL container directly to inspect data:

```bash
docker exec -it itt440_db mysql -u appuser -papppass chatdb
```

Then run these SQL commands:

```sql
-- Check socket_stats table (updated every 30 seconds)
SELECT * FROM socket_stats;

-- Check chat messages
SELECT * FROM chat_messages ORDER BY created_at DESC LIMIT 10;

-- Describe the required table structure
DESCRIBE socket_stats;
```

Expected `socket_stats` output after a few minutes:
```
+----+----------------+--------+---------------------+
| id | user           | points | datetime_stamp      |
+----+----------------+--------+---------------------+
|  1 | python_server  |      3 | 2024-11-10 14:23:45 |
|  2 | c_server       |      2 | 2024-11-10 14:23:31 |
+----+----------------+--------+---------------------+
```

The `points` column increments by 1 every 30 seconds for each server. ✅

---

## Step 9 — Test Socket Connectivity Manually

Test the Python server directly with `netcat` or `telnet`:

```bash
# Using netcat (Linux/macOS)
nc localhost 5001

# Type this JSON and press Enter:
{"type":"JOIN","username":"testuser"}

# Then send a chat:
{"type":"CHAT","msg":"Hello from terminal!"}

# Request points:
{"type":"GETPOINTS","user":"python_server"}
```

Test the C server:
```bash
nc localhost 5002
{"type":"GETPOINTS","user":"c_server"}
```

---

## Step 10 — Stop and Clean Up

```bash
# Stop all containers (keeps data volume)
docker compose down

# Stop AND delete all data (fresh start)
docker compose down -v

# Rebuild after code changes
docker compose up --build -d
```

---

## Troubleshooting

### Container exits immediately
```bash
docker compose logs <service_name>
```
Look for error messages. Common issues:
- **DB not ready**: The `depends_on: db: condition: service_healthy` handles this, but MySQL can take 30–60 seconds on first boot. Wait and retry.
- **Port already in use**: Change the host port in `docker-compose.yml` (left side of `:`).

### "Cannot connect to DB"
MySQL takes time to initialise on first run. The servers retry 10 times with 3-second gaps. If it still fails:
```bash
docker compose restart server-python server-c
```

### Port conflict on Windows
If port 3306 is used by a local MySQL:
```yaml
# In docker-compose.yml, change:
ports:
  - "3307:3306"   # use 3307 on host instead
```

### View all Docker networks
```bash
docker network ls
docker network inspect itt440_chatnet
```

---

## Project Checklist (for submission)

- [x] **Docker installed** on Windows/Linux
- [x] **3 container types** deployed: database, server(s), client(s)
- [x] **All containers on same network** (`itt440_chatnet`) — can communicate by name
- [x] **MySQL container** with `socket_stats` table: `user`, `points`, `datetime_stamp`
- [x] **Python socket server** (port 5001, TCP) — updates DB every 30s
- [x] **C socket server** (port 5002, TCP) — updates DB every 30s
- [x] **Python socket client** — connects to Python server, serves web UI
- [x] **C socket client** — connects to C server, polls points every 30s
- [x] **Servers update different users** in DB (`python_server` vs `c_server`)
- [x] **Points increment** every 30 seconds
- [x] **Datetime timestamp** updates on each record change
- [x] **Port numbers > 1024** (5001, 5002, 8080)
- [x] **Client ↔ Server pairing** (Python client → Python server, C client → C server)
- [x] **Server queries DB** before returning point data to client

---

## How to Demo to Your Lecturer

1. Run `docker compose ps` — show all 5 containers running
2. Open http://localhost:8080 — send messages, show the chat works
3. Run `docker compose logs -f server-python` — show DB update messages every 30s
4. Run `docker exec -it itt440_db mysql -u appuser -papppass chatdb -e "SELECT * FROM socket_stats;"` — show points increasing
5. Click **📊 Python Server Points** in the UI — show data flowing from DB → server → client → browser

---

## Group Member Task Split (suggested)

| Member | Responsibility |
|---|---|
| Member 1 | Docker setup, `docker-compose.yml`, MySQL `init.sql` |
| Member 2 | Python socket server (`server.py`) |
| Member 3 | C socket server (`server.c`, `Dockerfile`) |
| Member 4 | Python socket client + Web UI (`client.py`) |
| Member 5 | C socket client (`client.c`) |
| Member 6 | Testing, documentation, demo slides |

---

*ITT440 Network Programming — Group Project | Docker Multi-User Chat Application*

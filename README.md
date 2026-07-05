# ITT440 Network Programming: Multi-User Chat Application

A containerized, multi-user chat application demonstrating TCP socket programming across multiple languages (C and Python). The system utilizes a distributed Docker architecture with automated background database polling and an asynchronous web-based command terminal.

## System Architecture

The project consists of 6 isolated containers communicating over a user-defined Docker bridge network (`chatnet`):

* **db (MySQL 8):** Central database storing socket connection statistics and chat histories.
* **server-python (Port 5001):** The primary Python TCP Socket Server. Relays chat messages, manages active connections via threading, and automatically updates the database every 30 seconds.
* **server-c (Port 5002):** The C TCP Socket Server. Manages independent TCP connections and updates its respective metrics in the database via the MySQL C API.
* **client-python (Port 8080):** Python Socket Client featuring a ThreadingHTTPServer. Serves the primary web UI and translates HTTP requests into TCP socket payloads.
* **client-python2 (Port 8081):** A secondary Python Socket Client deployed on a separate port to demonstrate isolated, simultaneous multi-user connectivity.
* **client-c:** A background C Socket Client that automatically polls the C Server for points every 30 seconds.

## Prerequisites

You must have the Docker engine running on your system before executing this project:
* **Windows:** Install Docker Desktop and ensure it is running in the background.
* **Linux:** Ensure the Docker daemon is active (`sudo systemctl start docker`).

## How to Run the Project

1. **Extract and Navigate:** Download the repository and open your terminal (PowerShell, CMD, or Bash) directly inside the project root directory (the folder containing the `docker-compose.yml` file).
2. **Build and Boot:** Execute the following command to download the base images, compile the C binaries, and start the cluster in the background:
   ```bash
   docker compose up --build -d

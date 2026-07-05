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

## How to Run the Project

1. **Wait for Initialization:** The MySQL database takes approximately 20 to 30 seconds to fully initialize on the first boot.
2. **Access the Application:** Open your web browser and navigate to the primary client interface:
   * **Primary User:** `http://localhost:8080`
   * **Secondary User (for multi-user testing):** `http://localhost:8081`

## Available Slash Commands

The web interface features a custom Command Terminal. Instead of clicking buttons, users can interact with the backend API by typing these commands directly into the chat input field:

* `/help` — Displays a list of all available slash commands in the terminal.
* `/users` — Queries the Python TCP server for a live array of all currently connected usernames.
* `/pts py` — Triggers a manual socket request to fetch the live Python server point total from the MySQL database, instantly updating the left sidebar.
* `/pts c` — Triggers a manual socket request to fetch the live C server point total from the MySQL database, instantly updating the left sidebar.
* `/clear` — Clears the local chat view (does not delete messages from the database).

## Verifying Background Operations

To prove the automated 30-second database polling is functioning correctly without UI interaction, you can view the live container logs directly in your terminal:

```bash
# Watch the Python server update the database
docker compose logs -f server-python

# Watch the C server update the database
docker compose logs -f server-c

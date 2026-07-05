/*
 * ITT440 – C Socket Client  (Container: client-c)
 * Connects to server-c:5002 (TCP)
 * Every 30 seconds: sends GETPOINTS, prints response
 * Also sends a CHAT message on startup as proof of connectivity
 *
 * V2 fix: mutex around shared server_fd.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>
#include <errno.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>

#define SERVER_HOST "server-c"
#define SERVER_PORT  5002
#define BUF_SIZE     4096
#define POLL_INTERVAL 30

static int server_fd = -1;
static pthread_mutex_t fd_lock = PTHREAD_MUTEX_INITIALIZER;

/* ── Thread-safe helpers ─────────────────────────────────────────────────── */
static int get_fd(void) {
    int fd;
    pthread_mutex_lock(&fd_lock);
    fd = server_fd;
    pthread_mutex_unlock(&fd_lock);
    return fd;
}

static void set_fd(int fd) {
    pthread_mutex_lock(&fd_lock);
    server_fd = fd;
    pthread_mutex_unlock(&fd_lock);
}

/* ── Connect with retry ──────────────────────────────────────────────────── */
static int connect_to_server(void) {
    struct addrinfo hints = {0}, *res;
    hints.ai_family   = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    char port_str[8];
    snprintf(port_str, sizeof(port_str), "%d", SERVER_PORT);

    for (int attempt = 0; attempt < 20; attempt++) {
        if (getaddrinfo(SERVER_HOST, port_str, &hints, &res) == 0) {
            int fd = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
            if (fd >= 0) {
                if (connect(fd, res->ai_addr, res->ai_addrlen) == 0) {
                    freeaddrinfo(res);
                    printf("[C-Client] Connected to %s:%d\n", SERVER_HOST, SERVER_PORT);
                    return fd;
                }
                close(fd);
            }
            freeaddrinfo(res);
        }
        fprintf(stderr, "[C-Client] Attempt %d failed. Retrying in 3s…\n", attempt+1);
        sleep(3);
    }
    return -1;
}

/* ── Send a JSON line ────────────────────────────────────────────────────── */
static int send_json(int fd, const char *json) {
    char buf[BUF_SIZE];
    snprintf(buf, sizeof(buf), "%s\n", json);
    ssize_t n = send(fd, buf, strlen(buf), MSG_NOSIGNAL);
    return (n > 0) ? 0 : -1;
}

/* ── Receive thread ──────────────────────────────────────────────────────── */
static void *recv_thread(void *arg) {
    (void)arg;
    char buf[BUF_SIZE];
    while (1) {
        int fd = get_fd();
        if (fd < 0) { sleep(1); continue; }

        ssize_t n = recv(fd, buf, sizeof(buf)-1, 0);
        if (n <= 0) {
            printf("[C-Client] Disconnected from server.\n");
            break;
        }
        buf[n] = '\0';
        char *nl = strrchr(buf, '\n');
        if (nl) *nl = '\0';
        time_t now = time(NULL);
        char ts[32];
        strftime(ts, sizeof(ts), "%H:%M:%S", localtime(&now));
        printf("[C-Client][%s] %s\n", ts, buf);
        fflush(stdout);
    }
    return NULL;
}

/* ── Main ────────────────────────────────────────────────────────────────── */
int main(void) {
    printf("[C-Client] Starting. Will connect to %s:%d\n", SERVER_HOST, SERVER_PORT);

    int fd = connect_to_server();
    if (fd < 0) {
        fprintf(stderr, "[C-Client] Cannot connect. Exiting.\n");
        return 1;
    }
    set_fd(fd);

    pthread_t rt;
    pthread_create(&rt, NULL, recv_thread, NULL);
    pthread_detach(rt);

    send_json(fd,
        "{\"type\":\"CHAT\",\"username\":\"c_client\","
        "\"msg\":\"C client connected and running!\"}");

    int cycle = 0;
    while (1) {
        sleep(POLL_INTERVAL);
        cycle++;

        int cur_fd = get_fd();
        if (cur_fd < 0) {
            printf("[C-Client] No connection. Attempting reconnect…\n");
            cur_fd = connect_to_server();
            if (cur_fd < 0) break;
            set_fd(cur_fd);
        }

        printf("[C-Client] Polling cycle %d – requesting c_server points…\n", cycle);
        if (send_json(cur_fd,
                "{\"type\":\"GETPOINTS\",\"user\":\"c_server\"}") < 0) {
            fprintf(stderr, "[C-Client] Send failed. Reconnecting…\n");
            close(cur_fd);
            set_fd(-1);
            continue;
        }

        if (cycle % 2 == 0)
            send_json(cur_fd,
                "{\"type\":\"GETPOINTS\",\"user\":\"python_server\"}");
    }

    printf("[C-Client] Exiting.\n");
    return 0;
}

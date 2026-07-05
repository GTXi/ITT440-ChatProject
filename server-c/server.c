/*
 * ITT440 – C Socket Server  (Container: server-c)
 * Port : 5002 (TCP)
 * Roles:
 *   1. Accept client connections
 *   2. Respond to GETPOINTS queries with JSON
 *   3. Update socket_stats (user='c_server') every 30 seconds via MySQL C API
 *   4. Broadcast chat messages to all connected clients
 *   5. Track connected usernames for LISTUSERS
 *
 * V2 fixes: SQL injection (mysql_real_escape_string), persistent DB connection,
 *           proper JSON key extraction, looped send(), JOIN + LISTUSERS support.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <time.h>
#include <errno.h>
#include <signal.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <mysql/mysql.h>

#define PORT          5002
#define MAX_CLIENTS   64
#define BUF_SIZE      4096
#define MAX_USERNAME  64

/* ── Globals ─────────────────────────────────────────────────────────────── */
static int      client_fds[MAX_CLIENTS];
static char     client_users[MAX_CLIENTS][MAX_USERNAME];
static pthread_mutex_t clients_lock = PTHREAD_MUTEX_INITIALIZER;

static MYSQL  *db_conn = NULL;
static pthread_mutex_t db_lock = PTHREAD_MUTEX_INITIALIZER;

static const char *DB_HOST = "db";
static const char *DB_USER = "appuser";
static const char *DB_PASS = "apppass";
static const char *DB_NAME = "chatdb";

/* ── JSON helper: extract the string value of a top-level key ────────────── */
static const char *json_extract_string(const char *json, const char *key,
                                        char *out, size_t out_size) {
    char search[128];
    snprintf(search, sizeof(search), "\"%s\"", key);
    const char *kp = strstr(json, search);
    if (!kp) return NULL;
    kp += strlen(search);

    while (*kp == ' ' || *kp == '\t' || *kp == '\n' || *kp == '\r') kp++;
    if (*kp != ':') return NULL;
    kp++;
    while (*kp == ' ' || *kp == '\t') kp++;
    if (*kp != '"') return NULL;
    kp++;

    size_t i = 0;
    while (*kp && *kp != '"' && i < out_size - 1) {
        if (*kp == '\\' && *(kp + 1)) kp++;
        out[i++] = *kp++;
    }
    out[i] = '\0';
    return out;
}

static int json_type_is(const char *json, const char *type_val) {
    char buf[64];
    const char *s = json_extract_string(json, "type", buf, sizeof(buf));
    return s && strcmp(s, type_val) == 0;
}

/* ── DB helpers ──────────────────────────────────────────────────────────── */
static int db_connect(void) {
    pthread_mutex_lock(&db_lock);
    if (db_conn) { pthread_mutex_unlock(&db_lock); return 0; }

    db_conn = mysql_init(NULL);
    if (!db_conn) {
        fprintf(stderr, "[DB] mysql_init failed\n");
        pthread_mutex_unlock(&db_lock);
        return -1;
    }

    for (int i = 0; i < 10; i++) {
        if (mysql_real_connect(db_conn, DB_HOST, DB_USER, DB_PASS,
                               DB_NAME, 3306, NULL, 0)) {
            printf("[DB] Connected to MySQL\n");
            pthread_mutex_unlock(&db_lock);
            return 0;
        }
        fprintf(stderr, "[DB] Attempt %d: %s\n", i + 1, mysql_error(db_conn));
        sleep(3);
    }
    mysql_close(db_conn);
    db_conn = NULL;
    pthread_mutex_unlock(&db_lock);
    return -1;
}

static void db_close(void) {
    pthread_mutex_lock(&db_lock);
    if (db_conn) { mysql_close(db_conn); db_conn = NULL; }
    pthread_mutex_unlock(&db_lock);
}

static int db_ensure_connected_locked(void) {
    if (db_conn) {
        if (mysql_ping(db_conn) == 0) return 0;
        mysql_close(db_conn);
        db_conn = NULL;
    }
    db_conn = mysql_init(NULL);
    if (!db_conn) return -1;
    if (mysql_real_connect(db_conn, DB_HOST, DB_USER, DB_PASS,
                           DB_NAME, 3306, NULL, 0)) {
        printf("[DB] Reconnected to MySQL\n");
        return 0;
    }
    fprintf(stderr, "[DB] Reconnect failed: %s\n", mysql_error(db_conn));
    mysql_close(db_conn);
    db_conn = NULL;
    return -1;
}

static void update_points_db(void) {
    const char *sql =
        "UPDATE socket_stats SET points = points + 1, "
        "datetime_stamp = NOW() WHERE user = 'c_server'";

    pthread_mutex_lock(&db_lock);
    if (db_ensure_connected_locked() != 0) {
        pthread_mutex_unlock(&db_lock);
        fprintf(stderr, "[DB] Update skipped – DB unreachable\n");
        return;
    }
    if (mysql_query(db_conn, sql))
        fprintf(stderr, "[DB] Update error: %s\n", mysql_error(db_conn));
    else {
        time_t now = time(NULL);
        printf("[DB] c_server points updated at %s", ctime(&now));
    }
    pthread_mutex_unlock(&db_lock);
}

static void get_points_db(char *out_buf, size_t out_len, const char *user) {
    pthread_mutex_lock(&db_lock);
    if (db_ensure_connected_locked() != 0) {
        pthread_mutex_unlock(&db_lock);
        snprintf(out_buf, out_len,
                 "{\"type\":\"points\",\"data\":{\"error\":\"db_unavailable\"}}\n");
        return;
    }

    char user_esc[128];
    unsigned long esc_len = mysql_real_escape_string(db_conn, user_esc,
                                                     user, strlen(user));
    user_esc[esc_len] = '\0';

    char sql[512];
    snprintf(sql, sizeof(sql),
             "SELECT user, points, datetime_stamp FROM socket_stats "
             "WHERE user = '%s'", user_esc);

    if (mysql_query(db_conn, sql)) {
        snprintf(out_buf, out_len,
                 "{\"type\":\"points\",\"data\":{\"error\":\"%s\"}}\n",
                 mysql_error(db_conn));
        pthread_mutex_unlock(&db_lock);
        return;
    }

    MYSQL_RES *res = mysql_store_result(db_conn);
    MYSQL_ROW  row = res ? mysql_fetch_row(res) : NULL;

    if (row && row[0] && row[1] && row[2])
        snprintf(out_buf, out_len,
                 "{\"type\":\"points\",\"data\":"
                 "{\"user\":\"%s\",\"points\":%s,\"datetime_stamp\":\"%s\"}}\n",
                 row[0], row[1], row[2]);
    else
        snprintf(out_buf, out_len,
                 "{\"type\":\"points\",\"data\":{\"error\":\"not_found\"}}\n");

    if (res) mysql_free_result(res);
    pthread_mutex_unlock(&db_lock);
}

/* ── Client bookkeeping ──────────────────────────────────────────────────── */
static int find_client_idx(int fd) {
    for (int i = 0; i < MAX_CLIENTS; i++)
        if (client_fds[i] == fd) return i;
    return -1;
}

static int add_client(int fd) {
    pthread_mutex_lock(&clients_lock);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (client_fds[i] == -1) {
            client_fds[i] = fd;
            client_users[i][0] = '\0';
            pthread_mutex_unlock(&clients_lock);
            return i;
        }
    }
    pthread_mutex_unlock(&clients_lock);
    return -1;
}

static void set_client_username(int fd, const char *username) {
    pthread_mutex_lock(&clients_lock);
    int idx = find_client_idx(fd);
    if (idx >= 0) {
        strncpy(client_users[idx], username, MAX_USERNAME - 1);
        client_users[idx][MAX_USERNAME - 1] = '\0';
    }
    pthread_mutex_unlock(&clients_lock);
}

static void remove_client(int fd) {
    pthread_mutex_lock(&clients_lock);
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (client_fds[i] == fd) {
            client_fds[i] = -1;
            client_users[i][0] = '\0';
            break;
        }
    }
    pthread_mutex_unlock(&clients_lock);
    close(fd);
}

/* ── Send helpers ────────────────────────────────────────────────────────── */
static void send_all(int fd, const char *data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, data + sent, len - sent, MSG_NOSIGNAL);
        if (n <= 0) break;
        sent += (size_t)n;
    }
}

static void broadcast(const char *msg, int exclude_fd) {
    size_t len = strlen(msg);

    /* Snapshot active fds under lock */
    int fds[MAX_CLIENTS];
    int count = 0;
    pthread_mutex_lock(&clients_lock);
    for (int i = 0; i < MAX_CLIENTS && count < MAX_CLIENTS; i++) {
        if (client_fds[i] != -1 && client_fds[i] != exclude_fd)
            fds[count++] = client_fds[i];
    }
    pthread_mutex_unlock(&clients_lock);

    for (int i = 0; i < count; i++)
        send_all(fds[i], msg, len);
}

static void build_users_json(char *out, size_t out_size) {
    pthread_mutex_lock(&clients_lock);
    out[0] = '\0';
    size_t pos = 0;
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (client_fds[i] != -1 && client_users[i][0]) {
            size_t ulen = strlen(client_users[i]);
            size_t needed = (pos ? 1 : 0) + ulen + 2; /* ,"name" */
            if (pos + needed + 2 >= out_size) break;
            if (pos) out[pos++] = ',';
            out[pos++] = '"';
            memcpy(out + pos, client_users[i], ulen);
            pos += ulen;
            out[pos++] = '"';
        }
    }
    pthread_mutex_unlock(&clients_lock);
}

/* ── Per-client thread ───────────────────────────────────────────────────── */
static void *client_handler(void *arg) {
    int   fd  = *(int *)arg;
    free(arg);

    if (add_client(fd) < 0) { close(fd); return NULL; }

    char buf[BUF_SIZE];
    char response[BUF_SIZE];

    const char *welcome =
        "{\"type\":\"system\",\"msg\":\"Connected to C server (port 5002)\"}\n";
    send_all(fd, welcome, strlen(welcome));

    while (1) {
        ssize_t n = recv(fd, buf, sizeof(buf) - 1, 0);
        if (n <= 0) break;
        buf[n] = '\0';

        char *nl = strrchr(buf, '\n');
        if (nl) *nl = '\0';

        printf("[C-Server] fd=%d: %s\n", fd, buf);

        if (json_type_is(buf, "JOIN")) {
            char username[64] = "Anonymous";
            json_extract_string(buf, "username", username, sizeof(username));
            set_client_username(fd, username);
            snprintf(response, sizeof(response),
                     "{\"type\":\"system\",\"msg\":\"%s has joined the C chat.\"}\n",
                     username);
            broadcast(response, fd);

        } else if (json_type_is(buf, "GETPOINTS")) {
            char user[64] = "c_server";
            json_extract_string(buf, "user", user, sizeof(user));
            get_points_db(response, sizeof(response), user);
            send_all(fd, response, strlen(response));

        } else if (json_type_is(buf, "CHAT")) {
            snprintf(response, sizeof(response), "%s\n", buf);
            broadcast(response, fd);
            send_all(fd, response, strlen(response));

        } else if (json_type_is(buf, "LISTUSERS")) {
            char users[1536];
            build_users_json(users, sizeof(users));
            snprintf(response, sizeof(response),
                     "{\"type\":\"users\",\"users\":[%s]}\n", users);
            send_all(fd, response, strlen(response));

        } else {
            snprintf(response, sizeof(response),
                     "{\"type\":\"system\",\"msg\":\"C server received: %s\"}\n",
                     buf);
            send_all(fd, response, strlen(response));
        }
    }

    printf("[C-Server] Client fd=%d disconnected\n", fd);
    remove_client(fd);
    return NULL;
}

/* ── Background DB updater ───────────────────────────────────────────────── */
static void *db_updater(void *arg) {
    (void)arg;
    while (1) {
        sleep(30);
        update_points_db();
    }
    return NULL;
}

/* ── Main ────────────────────────────────────────────────────────────────── */
int main(void) {
    /* Ignore SIGPIPE so we handle disconnects gracefully */
    signal(SIGPIPE, SIG_IGN);

    for (int i = 0; i < MAX_CLIENTS; i++) {
        client_fds[i] = -1;
        client_users[i][0] = '\0';
    }

    printf("[C-Server] Starting on port %d …\n", PORT);

    if (db_connect() != 0) {
        fprintf(stderr, "[C-Server] Cannot reach DB. Exiting.\n");
        return 1;
    }

    pthread_t upd_thread;
    pthread_create(&upd_thread, NULL, db_updater, NULL);
    pthread_detach(upd_thread);

    int server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) { perror("socket"); return 1; }

    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in addr = {
        .sin_family      = AF_INET,
        .sin_port        = htons(PORT),
        .sin_addr.s_addr = INADDR_ANY
    };

    if (bind(server_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind"); return 1;
    }
    listen(server_fd, 16);
    printf("[C-Server] Listening on 0.0.0.0:%d\n", PORT);

    while (1) {
        struct sockaddr_in cli_addr;
        socklen_t cli_len = sizeof(cli_addr);
        int cli_fd = accept(server_fd, (struct sockaddr *)&cli_addr, &cli_len);
        if (cli_fd < 0) { perror("accept"); continue; }

        printf("[C-Server] New client: %s:%d\n",
               inet_ntoa(cli_addr.sin_addr), ntohs(cli_addr.sin_port));

        int *fd_ptr = malloc(sizeof(int));
        *fd_ptr = cli_fd;
        pthread_t t;
        pthread_create(&t, NULL, client_handler, fd_ptr);
        pthread_detach(t);
    }

    db_close();
    return 0;
}

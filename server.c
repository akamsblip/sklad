
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <time.h>
#include <ctype.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <strings.h>

#define MAX_DEVICES 512

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static char status[32] = "sleep";
static time_t deadline = 0;
static char devices[MAX_DEVICES][64];
static int count = 0;

static void set_status(const char *s) {
    pthread_mutex_lock(&lock);
    snprintf(status, sizeof(status), "%s", s);
    deadline = time(NULL) + 300;
    pthread_mutex_unlock(&lock);
}

static void get_status(char *out, int *total) {
    pthread_mutex_lock(&lock);
    if (deadline && time(NULL) >= deadline) {
        strcpy(status, "sleep");
        deadline = 0;
    }
    strcpy(out, status);
    *total = count;
    pthread_mutex_unlock(&lock);
}

static void add_device(const char *id) {
    if (!*id || strlen(id) >= 64) return;
    for (const char *p=id; *p; p++)
        if (!isalnum((unsigned char)*p) && *p!='_' && *p!='-')
            return;

    pthread_mutex_lock(&lock);
    for (int i=0; i<count; i++) {
        if (!strcmp(devices[i], id)) {
            pthread_mutex_unlock(&lock);
            return;
        }
    }
    if (count < MAX_DEVICES)
        strcpy(devices[count++], id);
    pthread_mutex_unlock(&lock);
}

static void send_all(int fd, const char *s, int n) {
    int off = 0;
    while (off < n) {
        int r = send(fd, s + off, n - off, 0);
        if (r <= 0) break;
        off += r;
    }
}

static void respond(int fd, const char *type, const char *body) {
    char h[512];
    int n = strlen(body);
    int m = snprintf(h, sizeof(h),
        "HTTP/1.1 200 OK\r\nContent-Type: %s\r\n"
        "Content-Length: %d\r\nConnection: close\r\n"
        "Cache-Control: no-store\r\n\r\n", type, n);
    send_all(fd, h, m);
    send_all(fd, body, n);
}

static void page_status(int fd) {
    char s[32], body[1024];
    int c;
    get_status(s, &c);
    snprintf(body, sizeof(body),
        "<!doctype html><html><head><meta charset='utf-8'>"
        "<title>Polyvision</title></head><body>"
        "<h3>Polyvision</h3>"
        "<p>Статус: %s</p>"
        "<p>Устройств: %d</p>"
        "<form method='POST' action='/shutdown'>"
        "<input type='submit' value='Выключение'></form>"
        "<form method='POST' action='/alert-test'>"
        "<input type='submit' value='Детонация'></form>"
        "</body></html>", s, c);
    respond(fd, "text/html", body);
}

static void *client(void *arg) {
    int fd = *(int*)arg;
    free(arg);

    char b[8192] = {0};
    int n = recv(fd, b, sizeof(b)-1, 0);
    if (n <= 0) { close(fd); return NULL; }

    char method[16] = {0}, path[128] = {0};
    sscanf(b, "%15s %127s", method, path);

    char *save = NULL;
    char *line = strtok_r(b, "\r\n", &save);

    while ((line = strtok_r(NULL, "\r\n", &save))) {
        char *colon = strchr(line, ':');
        if (!colon) continue;
        *colon = 0;
        if (!strncasecmp(line, "zommm", 5)) {
            char *v = colon + 1;
            while (*v == ' ' || *v == '\t') v++;
            add_device(v);
        }
    }

    if (!strcmp(path, "/") && !strcmp(method, "GET")) {
        page_status(fd);
    } else if (!strcmp(path, "/status") && !strcmp(method, "GET")) {
        char s[32], json[128];
        int c;
        get_status(s, &c);
        snprintf(json, sizeof(json),
            "{\"status\":\"%s\",\"devices\":%d}", s, c);
        respond(fd, "application/json", json);
    } else if (!strcmp(method, "POST") &&
        (!strcmp(path, "/shutdown") || !strcmp(path, "/alert-test"))) {
        set_status(!strcmp(path, "/shutdown") ? "shutdown" : "alert-test");
        respond(fd, "text/plain; charset=utf-8", "OK: 300 seconds");
    } else {
        respond(fd, "text/plain", "Not found");
    }

    close(fd);
    return NULL;
}

static void *server(void *arg) {
    int port = *(int*)arg;
    free(arg);

    int s = socket(AF_INET, SOCK_STREAM, 0);
    int opt = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = INADDR_ANY;
    a.sin_port = htons(port);

    if (bind(s, (void*)&a, sizeof(a)) < 0 || listen(s, 16) < 0)
        return NULL;

    while (1) {
        int fd = accept(s, NULL, NULL);
        if (fd < 0) continue;

        int *p = malloc(sizeof(int));
        if (!p) { close(fd); continue; }
        *p = fd;

        pthread_t t;
        if (!pthread_create(&t, NULL, client, p))
            pthread_detach(t);
        else {
            free(p);
            close(fd);
        }
    }
    return NULL;
}

int main(void) {
    pthread_t a, b;
    int *p = malloc(sizeof(int));
    int *q = malloc(sizeof(int));
    if (!p || !q) return 1;

    *p = 9263;
    *q = 5001;

    if (pthread_create(&a, NULL, server, p)) return 1;
    if (pthread_create(&b, NULL, server, q)) return 1;

    pthread_join(a, NULL);
    pthread_join(b, NULL);
    return 0;
}

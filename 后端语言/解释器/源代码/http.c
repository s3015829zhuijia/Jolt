#include "http.h"

#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "jolt.h"
#include "tui.h"
#include "util.h"

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

typedef struct {
    char *method;
    char *path;
    char *body;
    size_t body_len;
} Request;

static int send_all(int fd, const char *data, size_t len) {
    while (len > 0) {
        ssize_t n = send(fd, data, len, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return 0;
        }
        data += n;
        len -= (size_t)n;
    }
    return 1;
}

static void respond(int fd, const char *status, const char *content_type,
                    const char *extra_header, const char *body, size_t body_len) {
    char header[1024];
    int n = snprintf(header, sizeof header,
                     "HTTP/1.1 %s\r\n"
                     "Content-Type: %s\r\n"
                     "Content-Length: %zu\r\n"
                     "%s"
                     "Connection: close\r\n\r\n",
                     status, content_type, body_len,
                     extra_header ? extra_header : "");
    if (n < 0 || (size_t)n >= sizeof header) return;
    if (!send_all(fd, header, (size_t)n)) return;
    if (body_len) send_all(fd, body, body_len);
}

static void respond_text(int fd, const char *status, const char *body,
                         const char *extra) {
    respond(fd, status, "text/plain; charset=utf-8", extra, body, strlen(body));
}

static char *find_header_end(char *data, size_t len) {
    if (len < 4) return NULL;
    for (size_t i = 0; i + 3 < len; i++)
        if (data[i] == '\r' && data[i + 1] == '\n' &&
            data[i + 2] == '\r' && data[i + 3] == '\n') return data + i + 4;
    return NULL;
}

static int read_request(int fd, Request *req) {
    memset(req, 0, sizeof *req);
    Buf raw;
    buf_init(&raw);
    char chunk[8192];
    char *body_start = NULL;
    size_t header_len = 0;
    for (;;) {
        ssize_t n = recv(fd, chunk, sizeof chunk, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            buf_free(&raw);
            return 0;
        }
        if (n == 0) break;
        buf_putn(&raw, chunk, (size_t)n);
        body_start = find_header_end(raw.data, raw.len);
        if (body_start) {
            header_len = (size_t)(body_start - raw.data);
            break;
        }
        if (raw.len > 1024 * 1024) {
            buf_free(&raw);
            return 0;
        }
    }
    if (!body_start || !raw.data) {
        buf_free(&raw);
        return 0;
    }
    char *head = xstrndup(raw.data, header_len);
    char method[16] = {0}, target[2048] = {0};
    if (sscanf(head, "%15s %2047s", method, target) != 2) {
        free(head);
        buf_free(&raw);
        return 0;
    }
    size_t content_length = 0;
    char *line = strstr(head, "\r\n");
    while (line) {
        line += 2;
        char *next = strstr(line, "\r\n");
        if (!next || next == line) break;
        if (!strncasecmp(line, "Content-Length:", 15)) {
            content_length = (size_t)strtoul(line + 15, NULL, 10);
            if (content_length > 16 * 1024 * 1024) content_length = 16 * 1024 * 1024;
        }
        line = next;
    }
    free(head);
    size_t have = raw.len - header_len;
    while (have < content_length) {
        ssize_t n = recv(fd, chunk, sizeof chunk, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        buf_putn(&raw, chunk, (size_t)n);
        have += (size_t)n;
        if (raw.len > 18 * 1024 * 1024) break;
    }
    if (have > content_length) have = content_length;
    req->method = xstrdup(method);
    req->path = xstrdup(target);
    req->body = xmalloc(have + 1);
    if (have) memcpy(req->body, raw.data + header_len, have);
    req->body[have] = '\0';
    req->body_len = have;
    buf_free(&raw);
    return 1;
}

static void request_free(Request *req) {
    free(req->method);
    free(req->path);
    free(req->body);
    memset(req, 0, sizeof *req);
}

static char *trim_event(const char *body) {
    const char *s = body, *e = body + strlen(body);
    while (s < e && isspace((unsigned char)*s)) s++;
    while (e > s && isspace((unsigned char)e[-1])) e--;
    return xstrndup(s, (size_t)(e - s));
}

static void handle_connection(int fd, Runtime **session) {
    Request req;
    if (!read_request(fd, &req)) return;
    if (!strcmp(req.method, "GET") && !strcmp(req.path, "/")) {
        respond_text(fd, "200 OK",
                     "Jolt TUI-Browser — starte 后端语言/解释器/jolt ui\n"
                     "TUI browser: 后端语言/解释器/jolt ui · native Fenster: 前端语言/浏览器/Jolt.app\n", NULL);
    } else if (!strcmp(req.method, "GET") && !strcmp(req.path, "/api/health")) {
        respond_text(fd, "200 OK", "ok", NULL);
    } else if (!strcmp(req.method, "GET") && !strcmp(req.path, "/api/ui")) {
        char *summary = tui_summary();
        respond_text(fd, "200 OK", summary, NULL);
        free(summary);
    } else if (!strcmp(req.method, "POST") && !strcmp(req.path, "/api/run")) {
        JoltResult result;
        jolt_run(req.body, &result);
        runtime_free(*session);
        *session = NULL;
        if (result.ok) {
            *session = result.runtime;
            result.runtime = NULL;
            respond_text(fd, "200 OK", result.output ? result.output : "",
                         "X-Lang-Status: ok\r\n");
        } else {
            Buf body;
            buf_init(&body);
            buf_puts(&body, result.error ? result.error : "Jolt-Fehler");
            buf_putc(&body, '\n');
            char *text = buf_detach(&body);
            respond_text(fd, "200 OK", text, "X-Lang-Status: error\r\n");
            free(text);
        }
        jolt_result_free(&result);
    } else if (!strcmp(req.method, "POST") && !strcmp(req.path, "/api/event")) {
        if (!*session) {
            respond_text(fd, "400 Bad Request", "no active session", NULL);
        } else {
            char *event = trim_event(req.body);
            size_t before = 0;
            runtime_output(*session, &before);
            char *error = NULL;
            int ok = runtime_dispatch_event(*session, event, &error);
            free(event);
            if (ok) {
                size_t after = 0;
                const char *output = runtime_output(*session, &after);
                size_t added = after >= before ? after - before : 0;
                char *fresh = xstrndup(output + (after >= before ? before : after), added);
                respond_text(fd, "200 OK", fresh, "X-Lang-Status: ok\r\n");
                free(fresh);
            } else {
                Buf body;
                buf_init(&body);
                buf_puts(&body, error ? error : "Jolt-Fehler");
                buf_putc(&body, '\n');
                char *text = buf_detach(&body);
                respond_text(fd, "200 OK", text, "X-Lang-Status: error\r\n");
                free(text);
            }
            free(error);
        }
    } else if (!strcmp(req.method, "GET") && !strcmp(req.path, "/api/state")) {
        if (*session) {
            char *json = runtime_state_json(*session);
            respond(fd, "200 OK", "application/json; charset=utf-8", NULL,
                    json, strlen(json));
            free(json);
        } else {
            const char *empty = "{\"ready\":false,\"events\":[],\"signals\":{}}";
            respond(fd, "200 OK", "application/json; charset=utf-8", NULL,
                    empty, strlen(empty));
        }
    } else if (!strcmp(req.method, "POST") && !strcmp(req.path, "/api/reset")) {
        runtime_free(*session);
        *session = NULL;
        respond_text(fd, "200 OK", "ok", NULL);
    } else {
        respond_text(fd, "404 Not Found", "not found", NULL);
    }
    request_free(&req);
}

int http_serve(void) {
    signal(SIGPIPE, SIG_IGN);
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0) {
        fprintf(stderr, "Jolt-Fehler: Socket kann nicht erstellt werden: %s\n",
                strerror(errno));
        return 1;
    }
    int yes = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(8110);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(listener, (struct sockaddr *)&addr, sizeof addr) < 0) {
        fprintf(stderr, "Jolt-Fehler: 127.0.0.1:8110 kann nicht belegt werden: %s\n",
                strerror(errno));
        close(listener);
        return 1;
    }
    if (listen(listener, 16) < 0) {
        fprintf(stderr, "Jolt-Fehler: listen fehlgeschlagen: %s\n", strerror(errno));
        close(listener);
        return 1;
    }
    printf("http://127.0.0.1:8110/\n");
    fflush(stdout);
    Runtime *session = NULL;
    for (;;) {
        int fd = accept(listener, NULL, NULL);
        if (fd < 0) {
            if (errno == EINTR) continue;
            break;
        }
        handle_connection(fd, &session);
        close(fd);
    }
    runtime_free(session);
    close(listener);
    return 0;
}

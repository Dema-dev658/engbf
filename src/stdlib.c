#include "engbf.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <direct.h>
#include <sys/stat.h>
#else
#include <arpa/inet.h>
#include <dirent.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifndef M_E
#define M_E 2.71828182845904523536
#endif

/* -------------------------------------------------------------------------
 * CALC expression evaluator (legacy v1/v2)
 * ------------------------------------------------------------------------- */

typedef struct {
    const char *src;
    size_t pos;
    bool has_error;
    char err_msg[256];
} CalcParser;

static void calc_ws(CalcParser *p) {
    while (p->src[p->pos] && isspace((unsigned char)p->src[p->pos])) p->pos++;
}

static double calc_expr(CalcParser *p);

static double calc_primary(CalcParser *p) {
    calc_ws(p);
    char ch = p->src[p->pos];
    if (ch == '(') {
        p->pos++;
        double v = calc_expr(p);
        calc_ws(p);
        if (p->src[p->pos] != ')') {
            p->has_error = true;
            snprintf(p->err_msg, sizeof(p->err_msg), "Expected ')' in CALC expression");
            return 0.0;
        }
        p->pos++;
        return v;
    }
    if (isdigit((unsigned char)ch) || ch == '.') {
        char *endp = NULL;
        double v = strtod(&p->src[p->pos], &endp);
        if (endp == &p->src[p->pos]) {
            p->has_error = true;
            snprintf(p->err_msg, sizeof(p->err_msg), "Invalid number in CALC expression");
            return 0.0;
        }
        p->pos = (size_t)(endp - p->src);
        return v;
    }
    p->has_error = true;
    snprintf(p->err_msg, sizeof(p->err_msg), "Unexpected character '%c' in CALC expression", ch ? ch : '?');
    return 0.0;
}

static double calc_unary(CalcParser *p) {
    calc_ws(p);
    if (p->src[p->pos] == '+') { p->pos++; return calc_unary(p); }
    if (p->src[p->pos] == '-') { p->pos++; return -calc_unary(p); }
    return calc_primary(p);
}

static double calc_term(CalcParser *p) {
    double left = calc_unary(p);
    while (!p->has_error) {
        calc_ws(p);
        char op = p->src[p->pos];
        if (op != '*' && op != '/') break;
        p->pos++;
        double right = calc_unary(p);
        if (p->has_error) return 0.0;
        if (op == '*') left *= right;
        else {
            if (right == 0.0) {
                p->has_error = true;
                snprintf(p->err_msg, sizeof(p->err_msg), "Division by zero in CALC expression");
                return 0.0;
            }
            left /= right;
        }
    }
    return left;
}

static double calc_expr(CalcParser *p) {
    double left = calc_term(p);
    while (!p->has_error) {
        calc_ws(p);
        char op = p->src[p->pos];
        if (op != '+' && op != '-') break;
        p->pos++;
        double right = calc_term(p);
        if (p->has_error) return 0.0;
        if (op == '+') left += right;
        else left -= right;
    }
    return left;
}

bool eval_calc_expr(const char *expr, double *out_val, char *err_buf, size_t err_size) {
    CalcParser p = { expr, 0, false, {0} };
    double r = calc_expr(&p);
    calc_ws(&p);
    if (!p.has_error && p.src[p.pos] != '\0') {
        p.has_error = true;
        snprintf(p.err_msg, sizeof(p.err_msg), "Unexpected trailing token '%c' in CALC expression", p.src[p.pos]);
    }
    if (p.has_error) {
        snprintf(err_buf, err_size, "%s", p.err_msg);
        return false;
    }
    *out_val = r;
    return true;
}

/* -------------------------------------------------------------------------
 * JSON Parser & Serializer
 * ------------------------------------------------------------------------- */

typedef struct {
    const char *src;
    size_t pos;
    bool err;
    char msg[256];
} JsonParser;

static void j_ws(JsonParser *p) {
    while (p->src[p->pos] && isspace((unsigned char)p->src[p->pos])) p->pos++;
}

static Val *j_parse_val(JsonParser *p);

static char *j_parse_str(JsonParser *p) {
    j_ws(p);
    if (p->src[p->pos] != '"') {
        p->err = true;
        snprintf(p->msg, sizeof(p->msg), "Expected '\"' in JSON");
        return NULL;
    }
    p->pos++;
    StrBuf sb; sb_init(&sb);
    while (p->src[p->pos]) {
        char c = p->src[p->pos++];
        if (c == '"') return sb.data ? sb.data : eb_strdup("");
        if (c == '\\') {
            char n = p->src[p->pos++];
            switch (n) {
                case '"': sb_append_char(&sb, '"'); break;
                case '\\': sb_append_char(&sb, '\\'); break;
                case '/': sb_append_char(&sb, '/'); break;
                case 'n': sb_append_char(&sb, '\n'); break;
                case 't': sb_append_char(&sb, '\t'); break;
                case 'r': sb_append_char(&sb, '\r'); break;
                case 'b': sb_append_char(&sb, '\b'); break;
                case 'f': sb_append_char(&sb, '\f'); break;
                default: sb_append_char(&sb, n); break;
            }
        } else {
            sb_append_char(&sb, c);
        }
    }
    sb_free(&sb);
    p->err = true;
    snprintf(p->msg, sizeof(p->msg), "Unterminated string in JSON");
    return NULL;
}

static Val *j_parse_val(JsonParser *p) {
    j_ws(p);
    char c = p->src[p->pos];
    if (c == '\0') { p->err = true; snprintf(p->msg, sizeof(p->msg), "Unexpected end of JSON"); return NULL; }
    if (c == '"') {
        char *s = j_parse_str(p);
        if (!s) return NULL;
        return val_str_take(s, strlen(s));
    }
    if (c == '{') {
        p->pos++;
        Val *d = val_dict_new();
        j_ws(p);
        if (p->src[p->pos] == '}') { p->pos++; return d; }
        for (;;) {
            char *k = j_parse_str(p);
            if (!k) { val_release(d); return NULL; }
            j_ws(p);
            if (p->src[p->pos] != ':') {
                free(k); val_release(d); p->err = true;
                snprintf(p->msg, sizeof(p->msg), "Expected ':' in JSON object");
                return NULL;
            }
            p->pos++;
            Val *v = j_parse_val(p);
            if (!v) { free(k); val_release(d); return NULL; }
            dict_set(d->as.dict, k, v);
            free(k);
            val_release(v);
            j_ws(p);
            if (p->src[p->pos] == ',') { p->pos++; continue; }
            if (p->src[p->pos] == '}') { p->pos++; return d; }
            val_release(d); p->err = true;
            snprintf(p->msg, sizeof(p->msg), "Expected ',' or '}' in JSON object");
            return NULL;
        }
    }
    if (c == '[') {
        p->pos++;
        Val *l = val_list_new();
        j_ws(p);
        if (p->src[p->pos] == ']') { p->pos++; return l; }
        for (;;) {
            Val *el = j_parse_val(p);
            if (!el) { val_release(l); return NULL; }
            list_push(l->as.list, el);
            val_release(el);
            j_ws(p);
            if (p->src[p->pos] == ',') { p->pos++; continue; }
            if (p->src[p->pos] == ']') { p->pos++; return l; }
            val_release(l); p->err = true;
            snprintf(p->msg, sizeof(p->msg), "Expected ',' or ']' in JSON array");
            return NULL;
        }
    }
    if (strncmp(&p->src[p->pos], "true", 4) == 0) { p->pos += 4; return val_bool(true); }
    if (strncmp(&p->src[p->pos], "false", 5) == 0) { p->pos += 5; return val_bool(false); }
    if (strncmp(&p->src[p->pos], "null", 4) == 0) { p->pos += 4; return val_none(); }
    if (c == '-' || isdigit((unsigned char)c)) {
        char *endp = NULL;
        double dv = strtod(&p->src[p->pos], &endp);
        bool is_float = false;
        for (const char *q = &p->src[p->pos]; q < endp; q++) {
            if (*q == '.' || *q == 'e' || *q == 'E') { is_float = true; break; }
        }
        p->pos = (size_t)(endp - p->src);
        return is_float ? val_float(dv) : val_int((long long)dv);
    }
    p->err = true;
    snprintf(p->msg, sizeof(p->msg), "Unexpected character '%c' in JSON", c);
    return NULL;
}

Val *eb_json_loads(VmState *vm, const char *src, int line) {
    JsonParser p = { src, 0, false, {0} };
    Val *v = j_parse_val(&p);
    if (p.err || !v) {
        val_release(v);
        vm_raise(vm, "ValueError", line, "JSONDecodeError: %s", p.msg);
        return NULL;
    }
    return v;
}

static bool j_dump_val(StrBuf *sb, const Val *v) {
    if (!v || v->kind == VAL_NONE) return sb_append_str(sb, "null");
    switch (v->kind) {
        case VAL_BOOL: return sb_append_str(sb, v->as.b ? "true" : "false");
        case VAL_INT: return sb_appendf(sb, "%lld", v->as.i);
        case VAL_FLOAT: return sb_appendf(sb, "%.12g", v->as.f);
        case VAL_STR: {
            char *esc = eb_json_escape(v->as.s.data);
            bool ok = sb_appendf(sb, "\"%s\"", esc);
            free(esc);
            return ok;
        }
        case VAL_LIST:
            sb_append_char(sb, '[');
            for (size_t i = 0; i < v->as.list->count; i++) {
                if (i > 0) sb_append_str(sb, ", ");
                if (!j_dump_val(sb, v->as.list->items[i])) return false;
            }
            return sb_append_char(sb, ']');
        case VAL_DICT:
            sb_append_char(sb, '{');
            for (size_t i = 0; i < v->as.dict->count; i++) {
                if (i > 0) sb_append_str(sb, ", ");
                char *ek = eb_json_escape(v->as.dict->entries[i].key);
                sb_appendf(sb, "\"%s\": ", ek);
                free(ek);
                if (!j_dump_val(sb, v->as.dict->entries[i].val)) return false;
            }
            return sb_append_char(sb, '}');
        default:
            return false;
    }
}

char *eb_json_dumps(const Val *v, bool *ok) {
    StrBuf sb; sb_init(&sb);
    *ok = j_dump_val(&sb, v);
    if (!*ok) { sb_free(&sb); return NULL; }
    return sb.data ? sb.data : eb_strdup("null");
}

/* -------------------------------------------------------------------------
 * HTTP Client (curl) & Native HTTP Static Server (WinSock2 / POSIX)
 * ------------------------------------------------------------------------- */

char *eb_http_request(const char *method, const char *url, const char *body, int *out_exit) {
    char *q_url = eb_shell_quote_arg(url);
    StrBuf cmd; sb_init(&cmd);
    if (strcmp(method, "POST") == 0 && body) {
        char *q_body = eb_shell_quote_arg(body);
        sb_appendf(&cmd, "curl -sS -X POST -H \"Content-Type: application/json\" -d %s %s", q_body, q_url);
        free(q_body);
    } else {
        sb_appendf(&cmd, "curl -sS %s", q_url);
    }
    free(q_url);

#ifdef _WIN32
    FILE *pipe = _popen(cmd.data, "r");
#else
    FILE *pipe = popen(cmd.data, "r");
#endif
    sb_free(&cmd);
    if (!pipe) {
        if (out_exit) *out_exit = -1;
        return eb_strdup("");
    }
    StrBuf resp; sb_init(&resp);
    char buf[1024];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), pipe)) > 0) {
        sb_append_mem(&resp, buf, n);
    }
#ifdef _WIN32
    int status = _pclose(pipe);
#else
    int status = pclose(pipe);
#endif
    if (out_exit) *out_exit = eb_normalize_exit_code(status);
    return resp.data ? resp.data : eb_strdup("");
}

static const char *mime_for_path(const char *p) {
    const char *dot = strrchr(p, '.');
    if (!dot) return "text/plain; charset=utf-8";
    if (eb_strcasecmp(dot, ".html") == 0 || eb_strcasecmp(dot, ".htm") == 0) return "text/html; charset=utf-8";
    if (eb_strcasecmp(dot, ".css") == 0) return "text/css; charset=utf-8";
    if (eb_strcasecmp(dot, ".js") == 0) return "application/javascript; charset=utf-8";
    if (eb_strcasecmp(dot, ".json") == 0) return "application/json; charset=utf-8";
    if (eb_strcasecmp(dot, ".png") == 0) return "image/png";
    if (eb_strcasecmp(dot, ".jpg") == 0 || eb_strcasecmp(dot, ".jpeg") == 0) return "image/jpeg";
    return "text/plain; charset=utf-8";
}

int eb_web_serve(int port, const char *folder, char *err_buf, size_t err_size) {
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        snprintf(err_buf, err_size, "WSAStartup failed");
        return -1;
    }
    SOCKET srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv == INVALID_SOCKET) {
        WSACleanup();
        snprintf(err_buf, err_size, "socket() failed");
        return -1;
    }
    BOOL opt = TRUE;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, (const char *)&opt, sizeof(opt));
#else
    int srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) {
        snprintf(err_buf, err_size, "socket() failed");
        return -1;
    }
    int opt = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
#endif

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons((uint16_t)port);

    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(srv, 16) != 0) {
        snprintf(err_buf, err_size, "Failed to bind/listen on port %d", port);
#ifdef _WIN32
        closesocket(srv);
        WSACleanup();
#else
        close(srv);
#endif
        return -1;
    }

    printf("[web.serve] Serving '%s' at http://localhost:%d (Ctrl+C to stop)\n", folder, port);
    fflush(stdout);

    for (;;) {
#ifdef _WIN32
        SOCKET cli = accept(srv, NULL, NULL);
        if (cli == INVALID_SOCKET) continue;
#else
        int cli = accept(srv, NULL, NULL);
        if (cli < 0) continue;
#endif
        char req[2048];
        int r = recv(cli, req, sizeof(req) - 1, 0);
        if (r > 0) {
            req[r] = '\0';
            char path[512] = "/";
            if (sscanf(req, "GET %511s", path) == 1) {
                char *q = strchr(path, '?');
                if (q) *q = '\0';
                if (strcmp(path, "/") == 0) strcpy(path, "/index.html");
                if (strstr(path, "..") != NULL) {
                    const char *resp = "HTTP/1.1 403 Forbidden\r\nContent-Length: 9\r\n\r\nForbidden";
                    send(cli, resp, (int)strlen(resp), 0);
                } else {
                    char full[1024];
                    snprintf(full, sizeof(full), "%s%s", folder, path);
                    size_t flen = 0;
                    char *data = eb_read_file_all(full, &flen);
                    if (!data) {
                        const char *resp = "HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\n\r\nNot Found";
                        send(cli, resp, (int)strlen(resp), 0);
                    } else {
                        char hdr[512];
                        int hlen = snprintf(hdr, sizeof(hdr),
                                            "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
                                            mime_for_path(full), flen);
                        send(cli, hdr, hlen, 0);
                        send(cli, data, (int)flen, 0);
                        free(data);
                    }
                }
            }
        }
#ifdef _WIN32
        closesocket(cli);
#else
        close(cli);
#endif
    }

#ifdef _WIN32
    closesocket(srv);
    WSACleanup();
#else
    close(srv);
#endif
    return 0;
}

/* -------------------------------------------------------------------------
 * Core Built-in Functions
 * ------------------------------------------------------------------------- */

static Val *bi_print(VmState *vm, Val **args, size_t argc, int line) {
    (void)vm; (void)line;
    for (size_t i = 0; i < argc; i++) {
        if (i > 0) putchar(' ');
        char *s = val_to_str(args[i]);
        fputs(s, stdout);
        free(s);
    }
    putchar('\n');
    fflush(stdout);
    return val_none();
}

static Val *bi_input(VmState *vm, Val **args, size_t argc, int line) {
    (void)vm; (void)line;
    if (argc >= 1) {
        char *p = val_to_str(args[0]);
        fputs(p, stdout);
        fflush(stdout);
        free(p);
    }
    char buf[4096];
    if (!fgets(buf, sizeof(buf), stdin)) return val_str("");
    size_t len = strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) buf[--len] = '\0';
    return val_str_len(buf, len);
}

static Val *bi_len(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 1) { vm_raise(vm, "TypeError", line, "len() takes exactly 1 argument"); return NULL; }
    Val *v = args[0];
    if (v->kind == VAL_STR) return val_int((long long)v->as.s.len);
    if (v->kind == VAL_LIST) return val_int((long long)v->as.list->count);
    if (v->kind == VAL_DICT) return val_int((long long)v->as.dict->count);
    vm_raise(vm, "TypeError", line, "object of type '%s' has no len()", val_type_name(v));
    return NULL;
}

static Val *bi_type(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 1) { vm_raise(vm, "TypeError", line, "type() takes exactly 1 argument"); return NULL; }
    char buf[128];
    snprintf(buf, sizeof(buf), "<class '%s'>", val_type_name(args[0]));
    return val_str(buf);
}

static Val *bi_int(VmState *vm, Val **args, size_t argc, int line) {
    if (argc == 0) return val_int(0);
    Val *v = args[0];
    if (v->kind == VAL_INT) return val_int(v->as.i);
    if (v->kind == VAL_FLOAT) return val_int((long long)v->as.f);
    if (v->kind == VAL_BOOL) return val_int(v->as.b ? 1 : 0);
    if (v->kind == VAL_STR) {
        char *endp = NULL;
        long long r = strtoll(v->as.s.data, &endp, 10);
        if (endp == v->as.s.data) { vm_raise(vm, "ValueError", line, "invalid literal for int()"); return NULL; }
        return val_int(r);
    }
    vm_raise(vm, "TypeError", line, "int() argument must be a string or a number");
    return NULL;
}

static Val *bi_float(VmState *vm, Val **args, size_t argc, int line) {
    if (argc == 0) return val_float(0.0);
    Val *v = args[0];
    if (v->kind == VAL_FLOAT) return val_float(v->as.f);
    if (v->kind == VAL_INT) return val_float((double)v->as.i);
    if (v->kind == VAL_BOOL) return val_float(v->as.b ? 1.0 : 0.0);
    if (v->kind == VAL_STR) {
        char *endp = NULL;
        double r = strtod(v->as.s.data, &endp);
        if (endp == v->as.s.data) { vm_raise(vm, "ValueError", line, "could not convert string to float"); return NULL; }
        return val_float(r);
    }
    vm_raise(vm, "TypeError", line, "float() argument must be a string or a number");
    return NULL;
}

static Val *bi_str(VmState *vm, Val **args, size_t argc, int line) {
    (void)vm; (void)line;
    if (argc == 0) return val_str("");
    char *s = val_to_str(args[0]);
    return val_str_take(s, strlen(s));
}

static Val *bi_bool(VmState *vm, Val **args, size_t argc, int line) {
    (void)vm; (void)line;
    return val_bool(argc >= 1 ? val_is_truthy(args[0]) : false);
}

static Val *bi_list(VmState *vm, Val **args, size_t argc, int line) {
    Val *res = val_list_new();
    if (argc == 0) return res;
    Val *a = args[0];
    if (a->kind == VAL_LIST) {
        for (size_t i = 0; i < a->as.list->count; i++) list_push(res->as.list, a->as.list->items[i]);
        return res;
    }
    if (a->kind == VAL_STR) {
        for (size_t i = 0; i < a->as.s.len; i++) {
            Val *c = val_str_len(&a->as.s.data[i], 1);
            list_push(res->as.list, c);
            val_release(c);
        }
        return res;
    }
    if (a->kind == VAL_DICT) {
        for (size_t i = 0; i < a->as.dict->count; i++) {
            Val *k = val_str(a->as.dict->entries[i].key);
            list_push(res->as.list, k);
            val_release(k);
        }
        return res;
    }
    val_release(res);
    vm_raise(vm, "TypeError", line, "'%s' object is not iterable", val_type_name(a));
    return NULL;
}

static Val *bi_dict(VmState *vm, Val **args, size_t argc, int line) {
    (void)vm; (void)line;
    Val *res = val_dict_new();
    if (argc >= 1 && args[0]->kind == VAL_DICT) {
        for (size_t i = 0; i < args[0]->as.dict->count; i++) {
            dict_set(res->as.dict, args[0]->as.dict->entries[i].key, args[0]->as.dict->entries[i].val);
        }
    }
    return res;
}

static Val *bi_range(VmState *vm, Val **args, size_t argc, int line) {
    if (argc < 1 || argc > 3) {
        vm_raise(vm, "TypeError", line, "range() expects 1 to 3 integer arguments");
        return NULL;
    }
    long long start = 0, stop = 0, step = 1;
    if (argc == 1) {
        stop = args[0]->as.i;
    } else if (argc == 2) {
        start = args[0]->as.i;
        stop = args[1]->as.i;
    } else {
        start = args[0]->as.i;
        stop = args[1]->as.i;
        step = args[2]->as.i;
    }
    if (step == 0) { vm_raise(vm, "ValueError", line, "range() step argument must not be zero"); return NULL; }
    Val *l = val_list_new();
    if (step > 0) {
        for (long long i = start; i < stop; i += step) {
            Val *v = val_int(i); list_push(l->as.list, v); val_release(v);
        }
    } else {
        for (long long i = start; i > stop; i += step) {
            Val *v = val_int(i); list_push(l->as.list, v); val_release(v);
        }
    }
    return l;
}

static Val *bi_abs(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 1) { vm_raise(vm, "TypeError", line, "abs() takes exactly 1 argument"); return NULL; }
    if (args[0]->kind == VAL_INT) return val_int(args[0]->as.i < 0 ? -args[0]->as.i : args[0]->as.i);
    if (args[0]->kind == VAL_FLOAT) return val_float(fabs(args[0]->as.f));
    vm_raise(vm, "TypeError", line, "bad operand type for abs()");
    return NULL;
}

static Val *bi_min(VmState *vm, Val **args, size_t argc, int line) {
    Val **items = args;
    size_t count = argc;
    if (argc == 1 && args[0]->kind == VAL_LIST) {
        items = args[0]->as.list->items;
        count = args[0]->as.list->count;
    }
    if (count == 0) { vm_raise(vm, "ValueError", line, "min() arg is an empty sequence"); return NULL; }
    Val *best = items[0];
    for (size_t i = 1; i < count; i++) {
        bool ok = false;
        if (val_compare(items[i], best, &ok) < 0 && ok) best = items[i];
    }
    return val_retain(best);
}

static Val *bi_max(VmState *vm, Val **args, size_t argc, int line) {
    Val **items = args;
    size_t count = argc;
    if (argc == 1 && args[0]->kind == VAL_LIST) {
        items = args[0]->as.list->items;
        count = args[0]->as.list->count;
    }
    if (count == 0) { vm_raise(vm, "ValueError", line, "max() arg is an empty sequence"); return NULL; }
    Val *best = items[0];
    for (size_t i = 1; i < count; i++) {
        bool ok = false;
        if (val_compare(items[i], best, &ok) > 0 && ok) best = items[i];
    }
    return val_retain(best);
}

static Val *bi_sum(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 1 || args[0]->kind != VAL_LIST) {
        vm_raise(vm, "TypeError", line, "sum() expects a list");
        return NULL;
    }
    double total = 0.0;
    bool is_float = false;
    EbList *l = args[0]->as.list;
    for (size_t i = 0; i < l->count; i++) {
        if (l->items[i]->kind == VAL_INT) total += (double)l->items[i]->as.i;
        else if (l->items[i]->kind == VAL_FLOAT) { total += l->items[i]->as.f; is_float = true; }
        else { vm_raise(vm, "TypeError", line, "sum() elements must be numeric"); return NULL; }
    }
    return is_float ? val_float(total) : val_int((long long)total);
}

static Val *bi_round(VmState *vm, Val **args, size_t argc, int line) {
    if (argc < 1 || argc > 2) { vm_raise(vm, "TypeError", line, "round() expects 1 or 2 arguments"); return NULL; }
    double v = args[0]->kind == VAL_INT ? (double)args[0]->as.i : args[0]->as.f;
    if (argc == 1) return val_int((long long)llround(v));
    double factor = pow(10.0, (double)args[1]->as.i);
    return val_float(round(v * factor) / factor);
}

static Val *bi_open(VmState *vm, Val **args, size_t argc, int line) {
    if (argc < 1 || args[0]->kind != VAL_STR) {
        vm_raise(vm, "TypeError", line, "open() expects a file path string");
        return NULL;
    }
    const char *path = args[0]->as.s.data;
    const char *mode = (argc >= 2 && args[1]->kind == VAL_STR) ? args[1]->as.s.data : "r";
    FILE *fp = fopen(path, mode);
    if (!fp) {
        vm_raise(vm, "FileNotFoundError", line, "No such file or cannot open: '%s'", path);
        return NULL;
    }
    return val_file_new(fp, path, mode);
}

static Val *bi_system(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 1 || args[0]->kind != VAL_STR) {
        vm_raise(vm, "TypeError", line, "system() expects 1 string argument");
        return NULL;
    }
    return val_int(eb_normalize_exit_code(system(args[0]->as.s.data)));
}

/* -------------------------------------------------------------------------
 * Standard Library Modules: os, json, time, random, math, http, web
 * ------------------------------------------------------------------------- */

static Val *mod_os_exists(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 1 || args[0]->kind != VAL_STR) { vm_raise(vm, "TypeError", line, "os.exists() expects 1 str"); return NULL; }
    struct stat st;
    return val_bool(stat(args[0]->as.s.data, &st) == 0);
}

static Val *mod_os_listdir(VmState *vm, Val **args, size_t argc, int line) {
    const char *path = (argc >= 1 && args[0]->kind == VAL_STR) ? args[0]->as.s.data : ".";
    Val *res = val_list_new();
#ifdef _WIN32
    char pattern[1024];
    snprintf(pattern, sizeof(pattern), "%s\\*", path);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        val_release(res);
        vm_raise(vm, "FileNotFoundError", line, "Cannot list directory: '%s'", path);
        return NULL;
    }
    do {
        if (strcmp(fd.cFileName, ".") != 0 && strcmp(fd.cFileName, "..") != 0) {
            Val *name = val_str(fd.cFileName);
            list_push(res->as.list, name);
            val_release(name);
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR *d = opendir(path);
    if (!d) {
        val_release(res);
        vm_raise(vm, "FileNotFoundError", line, "Cannot list directory: '%s'", path);
        return NULL;
    }
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") != 0 && strcmp(ent->d_name, "..") != 0) {
            Val *name = val_str(ent->d_name);
            list_push(res->as.list, name);
            val_release(name);
        }
    }
    closedir(d);
#endif
    return res;
}

static Val *mod_os_remove(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 1 || args[0]->kind != VAL_STR) { vm_raise(vm, "TypeError", line, "os.remove() expects 1 str"); return NULL; }
    if (remove(args[0]->as.s.data) != 0) {
        vm_raise(vm, "FileNotFoundError", line, "Cannot remove file: '%s'", args[0]->as.s.data);
        return NULL;
    }
    return val_none();
}

static Val *mod_os_getcwd(VmState *vm, Val **args, size_t argc, int line) {
    (void)vm; (void)args; (void)argc; (void)line;
    char buf[1024];
#ifdef _WIN32
    if (_getcwd(buf, sizeof(buf))) return val_str(buf);
#else
    if (getcwd(buf, sizeof(buf))) return val_str(buf);
#endif
    return val_str(".");
}

static Val *mod_json_loads(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 1 || args[0]->kind != VAL_STR) { vm_raise(vm, "TypeError", line, "json.loads() expects 1 str"); return NULL; }
    return eb_json_loads(vm, args[0]->as.s.data, line);
}

static Val *mod_json_dumps(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 1) { vm_raise(vm, "TypeError", line, "json.dumps() expects 1 argument"); return NULL; }
    bool ok = false;
    char *s = eb_json_dumps(args[0], &ok);
    if (!ok) { vm_raise(vm, "TypeError", line, "Object is not JSON serializable"); return NULL; }
    return val_str_take(s, strlen(s));
}

static Val *mod_time_now(VmState *vm, Val **args, size_t argc, int line) {
    (void)vm; (void)args; (void)argc; (void)line;
    return val_float((double)time(NULL));
}

static Val *mod_time_sleep(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 1) { vm_raise(vm, "TypeError", line, "time.sleep() expects 1 numeric argument"); return NULL; }
    double sec = args[0]->kind == VAL_INT ? (double)args[0]->as.i : args[0]->as.f;
    if (sec < 0) sec = 0;
#ifdef _WIN32
    Sleep((DWORD)(sec * 1000.0));
#else
    struct timespec ts;
    ts.tv_sec = (time_t)sec;
    ts.tv_nsec = (long)((sec - (double)ts.tv_sec) * 1e9);
    nanosleep(&ts, NULL);
#endif
    return val_none();
}

static void ensure_rng(VmState *vm) {
    if (!vm->rng_seeded) {
        srand((unsigned int)time(NULL));
        vm->rng_seeded = true;
    }
}

static Val *mod_random_randint(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 2 || args[0]->kind != VAL_INT || args[1]->kind != VAL_INT) {
        vm_raise(vm, "TypeError", line, "random.randint() expects 2 int arguments");
        return NULL;
    }
    ensure_rng(vm);
    long long a = args[0]->as.i, b = args[1]->as.i;
    if (b < a) { vm_raise(vm, "ValueError", line, "empty range for randint()"); return NULL; }
    long long r = a + (rand() % (int)(b - a + 1));
    return val_int(r);
}

static Val *mod_random_choice(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 1 || args[0]->kind != VAL_LIST || args[0]->as.list->count == 0) {
        vm_raise(vm, "ValueError", line, "random.choice() expects a non-empty list");
        return NULL;
    }
    ensure_rng(vm);
    size_t idx = (size_t)rand() % args[0]->as.list->count;
    return val_retain(args[0]->as.list->items[idx]);
}

static Val *mod_random_random(VmState *vm, Val **args, size_t argc, int line) {
    (void)args; (void)argc; (void)line;
    ensure_rng(vm);
    return val_float((double)rand() / (double)RAND_MAX);
}

static double num_arg(const Val *v) {
    return v->kind == VAL_INT ? (double)v->as.i : v->as.f;
}

static Val *mod_math_sqrt(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 1) { vm_raise(vm, "TypeError", line, "math.sqrt() expects 1 argument"); return NULL; }
    return val_float(sqrt(num_arg(args[0])));
}

static Val *mod_math_floor(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 1) { vm_raise(vm, "TypeError", line, "math.floor() expects 1 argument"); return NULL; }
    return val_int((long long)floor(num_arg(args[0])));
}

static Val *mod_math_ceil(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 1) { vm_raise(vm, "TypeError", line, "math.ceil() expects 1 argument"); return NULL; }
    return val_int((long long)ceil(num_arg(args[0])));
}

static Val *mod_math_sin(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 1) { vm_raise(vm, "TypeError", line, "math.sin() expects 1 argument"); return NULL; }
    return val_float(sin(num_arg(args[0])));
}

static Val *mod_math_cos(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 1) { vm_raise(vm, "TypeError", line, "math.cos() expects 1 argument"); return NULL; }
    return val_float(cos(num_arg(args[0])));
}

static Val *mod_math_pow(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 2) { vm_raise(vm, "TypeError", line, "math.pow() expects 2 arguments"); return NULL; }
    return val_float(pow(num_arg(args[0]), num_arg(args[1])));
}

static Val *mod_http_get(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 1 || args[0]->kind != VAL_STR) { vm_raise(vm, "TypeError", line, "http.get() expects 1 url str"); return NULL; }
    int rc = 0;
    char *resp = eb_http_request("GET", args[0]->as.s.data, NULL, &rc);
    return val_str_take(resp, strlen(resp));
}

static Val *mod_http_post(VmState *vm, Val **args, size_t argc, int line) {
    if (argc != 2 || args[0]->kind != VAL_STR) { vm_raise(vm, "TypeError", line, "http.post() expects (url, body)"); return NULL; }
    char *body = (args[1]->kind == VAL_STR) ? eb_strdup(args[1]->as.s.data) : NULL;
    if (!body) {
        bool ok = false;
        body = eb_json_dumps(args[1], &ok);
        if (!ok) { vm_raise(vm, "TypeError", line, "http.post() body must be str or JSON-serializable"); return NULL; }
    }
    int rc = 0;
    char *resp = eb_http_request("POST", args[0]->as.s.data, body, &rc);
    free(body);
    return val_str_take(resp, strlen(resp));
}

static Val *mod_web_serve(VmState *vm, Val **args, size_t argc, int line) {
    if (argc < 1 || args[0]->kind != VAL_INT) {
        vm_raise(vm, "TypeError", line, "web.serve() expects (port, folder='.')");
        return NULL;
    }
    int port = (int)args[0]->as.i;
    const char *folder = (argc >= 2 && args[1]->kind == VAL_STR) ? args[1]->as.s.data : ".";
    char err_buf[256];
    if (eb_web_serve(port, folder, err_buf, sizeof(err_buf)) != 0) {
        vm_raise(vm, "OSError", line, "%s", err_buf);
        return NULL;
    }
    return val_none();
}

static void reg_builtin(Env *g, const char *name, NativeFn fn) {
    Val *v = val_native_new(name, fn);
    env_define(g, name, v);
    val_release(v);
}

static void mod_add_fn(Val *mod, const char *name, NativeFn fn) {
    Val *v = val_native_new(name, fn);
    dict_set(mod->as.mod->exports, name, v);
    val_release(v);
}

static void mod_add_val(Val *mod, const char *name, Val *v) {
    dict_set(mod->as.mod->exports, name, v);
    val_release(v);
}

static void reg_module(VmState *vm, const char *name, Val *mod) {
    dict_set(vm->modules, name, mod);
    env_define(vm->globals, name, mod);
    val_release(mod);
}

void stdlib_register(VmState *vm) {
    Env *g = vm->globals;
    reg_builtin(g, "print", bi_print);
    reg_builtin(g, "input", bi_input);
    reg_builtin(g, "len", bi_len);
    reg_builtin(g, "type", bi_type);
    reg_builtin(g, "int", bi_int);
    reg_builtin(g, "float", bi_float);
    reg_builtin(g, "str", bi_str);
    reg_builtin(g, "bool", bi_bool);
    reg_builtin(g, "list", bi_list);
    reg_builtin(g, "dict", bi_dict);
    reg_builtin(g, "range", bi_range);
    reg_builtin(g, "abs", bi_abs);
    reg_builtin(g, "min", bi_min);
    reg_builtin(g, "max", bi_max);
    reg_builtin(g, "sum", bi_sum);
    reg_builtin(g, "round", bi_round);
    reg_builtin(g, "open", bi_open);
    reg_builtin(g, "system", bi_system);

    Val *os_mod = val_module_new("os");
    mod_add_fn(os_mod, "exists", mod_os_exists);
    mod_add_fn(os_mod, "listdir", mod_os_listdir);
    mod_add_fn(os_mod, "remove", mod_os_remove);
    mod_add_fn(os_mod, "getcwd", mod_os_getcwd);
    mod_add_fn(os_mod, "system", bi_system);
    reg_module(vm, "os", os_mod);

    Val *json_mod = val_module_new("json");
    mod_add_fn(json_mod, "loads", mod_json_loads);
    mod_add_fn(json_mod, "dumps", mod_json_dumps);
    reg_module(vm, "json", json_mod);

    Val *time_mod = val_module_new("time");
    mod_add_fn(time_mod, "now", mod_time_now);
    mod_add_fn(time_mod, "sleep", mod_time_sleep);
    reg_module(vm, "time", time_mod);

    Val *rnd_mod = val_module_new("random");
    mod_add_fn(rnd_mod, "randint", mod_random_randint);
    mod_add_fn(rnd_mod, "choice", mod_random_choice);
    mod_add_fn(rnd_mod, "random", mod_random_random);
    reg_module(vm, "random", rnd_mod);

    Val *math_mod = val_module_new("math");
    mod_add_fn(math_mod, "sqrt", mod_math_sqrt);
    mod_add_fn(math_mod, "floor", mod_math_floor);
    mod_add_fn(math_mod, "ceil", mod_math_ceil);
    mod_add_fn(math_mod, "sin", mod_math_sin);
    mod_add_fn(math_mod, "cos", mod_math_cos);
    mod_add_fn(math_mod, "pow", mod_math_pow);
    mod_add_val(math_mod, "pi", val_float(M_PI));
    mod_add_val(math_mod, "e", val_float(M_E));
    reg_module(vm, "math", math_mod);

    Val *http_mod = val_module_new("http");
    mod_add_fn(http_mod, "get", mod_http_get);
    mod_add_fn(http_mod, "post", mod_http_post);
    reg_module(vm, "http", http_mod);

    Val *web_mod = val_module_new("web");
    mod_add_fn(web_mod, "serve", mod_web_serve);
    reg_module(vm, "web", web_mod);
}

#define _POSIX_C_SOURCE 200809L

#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <process.h>
#else
#include <sys/wait.h>
#endif

#define ENGBF_VERSION "1.1.0"
#define TAPE_SIZE 30000

/* -------------------------------------------------------------------------
 * Portable helpers
 * ------------------------------------------------------------------------- */

static char *eb_strdup(const char *s) {
    size_t n = strlen(s);
    char *copy = (char *)malloc(n + 1);
    if (!copy) return NULL;
    memcpy(copy, s, n + 1);
    return copy;
}

static int eb_strcasecmp(const char *a, const char *b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++;
        b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static char *read_file_all(const char *path, size_t *out_len) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return NULL;

    size_t cap = 4096;
    size_t len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) {
        fclose(fp);
        return NULL;
    }

    for (;;) {
        if (len + 1 >= cap) {
            cap *= 2;
            char *grown = (char *)realloc(buf, cap);
            if (!grown) {
                free(buf);
                fclose(fp);
                return NULL;
            }
            buf = grown;
        }
        size_t n = fread(buf + len, 1, cap - len - 1, fp);
        len += n;
        if (n == 0) {
            if (ferror(fp)) {
                free(buf);
                fclose(fp);
                return NULL;
            }
            break;
        }
    }

    fclose(fp);
    buf[len] = '\0';
    if (out_len) *out_len = len;
    return buf;
}

static int normalize_exit_code(int status) {
#ifdef _WIN32
    return status;
#else
    if (status == -1) return -1;
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return status;
#endif
}

/* -------------------------------------------------------------------------
 * Arithmetic expression evaluator for CALC "expr"
 * ------------------------------------------------------------------------- */

typedef struct {
    const char *src;
    size_t pos;
    bool has_error;
    char err_msg[256];
} CalcParser;

static void calc_skip_ws(CalcParser *p) {
    while (p->src[p->pos] && isspace((unsigned char)p->src[p->pos])) {
        p->pos++;
    }
}

static double calc_parse_expr(CalcParser *p);

static double calc_parse_primary(CalcParser *p) {
    calc_skip_ws(p);
    char ch = p->src[p->pos];

    if (ch == '(') {
        p->pos++;
        double val = calc_parse_expr(p);
        calc_skip_ws(p);
        if (p->src[p->pos] != ')') {
            p->has_error = true;
            snprintf(p->err_msg, sizeof(p->err_msg), "Expected ')' in CALC expression");
            return 0.0;
        }
        p->pos++;
        return val;
    }

    if (isdigit((unsigned char)ch) || ch == '.') {
        char *endptr = NULL;
        double val = strtod(&p->src[p->pos], &endptr);
        if (endptr == &p->src[p->pos]) {
            p->has_error = true;
            snprintf(p->err_msg, sizeof(p->err_msg), "Invalid number in CALC expression");
            return 0.0;
        }
        p->pos = (size_t)(endptr - p->src);
        return val;
    }

    p->has_error = true;
    snprintf(p->err_msg, sizeof(p->err_msg), "Unexpected character '%c' in CALC expression", ch ? ch : '?');
    return 0.0;
}

static double calc_parse_unary(CalcParser *p) {
    calc_skip_ws(p);
    if (p->src[p->pos] == '+') {
        p->pos++;
        return calc_parse_unary(p);
    }
    if (p->src[p->pos] == '-') {
        p->pos++;
        return -calc_parse_unary(p);
    }
    return calc_parse_primary(p);
}

static double calc_parse_term(CalcParser *p) {
    double left = calc_parse_unary(p);
    while (!p->has_error) {
        calc_skip_ws(p);
        char op = p->src[p->pos];
        if (op != '*' && op != '/') break;
        p->pos++;
        double right = calc_parse_unary(p);
        if (p->has_error) return 0.0;
        if (op == '*') {
            left *= right;
        } else {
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

static double calc_parse_expr(CalcParser *p) {
    double left = calc_parse_term(p);
    while (!p->has_error) {
        calc_skip_ws(p);
        char op = p->src[p->pos];
        if (op != '+' && op != '-') break;
        p->pos++;
        double right = calc_parse_term(p);
        if (p->has_error) return 0.0;
        if (op == '+') left += right;
        else left -= right;
    }
    return left;
}

static bool eval_calc(const char *expr, double *out_val, char *err_buf, size_t err_size) {
    CalcParser p;
    p.src = expr;
    p.pos = 0;
    p.has_error = false;
    p.err_msg[0] = '\0';

    double result = calc_parse_expr(&p);
    calc_skip_ws(&p);
    if (!p.has_error && p.src[p.pos] != '\0') {
        p.has_error = true;
        snprintf(p.err_msg, sizeof(p.err_msg), "Unexpected trailing token '%c' in CALC expression", p.src[p.pos]);
    }

    if (p.has_error) {
        snprintf(err_buf, err_size, "%s", p.err_msg);
        return false;
    }
    *out_val = result;
    return true;
}

/* -------------------------------------------------------------------------
 * JSON & shell quoting helpers for BOT
 * ------------------------------------------------------------------------- */

static char *json_escape(const char *src) {
    size_t cap = strlen(src) * 2 + 16;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;

    size_t j = 0;
    for (size_t i = 0; src[i] != '\0'; i++) {
        unsigned char c = (unsigned char)src[i];
        if (j + 8 >= cap) {
            cap *= 2;
            char *grown = (char *)realloc(out, cap);
            if (!grown) {
                free(out);
                return NULL;
            }
            out = grown;
        }
        switch (c) {
            case '"':  out[j++] = '\\'; out[j++] = '"'; break;
            case '\\': out[j++] = '\\'; out[j++] = '\\'; break;
            case '\n': out[j++] = '\\'; out[j++] = 'n'; break;
            case '\r': out[j++] = '\\'; out[j++] = 'r'; break;
            case '\t': out[j++] = '\\'; out[j++] = 't'; break;
            default:
                if (c < 32) {
                    j += (size_t)snprintf(out + j, cap - j, "\\u%04x", c);
                } else {
                    out[j++] = (char)c;
                }
                break;
        }
    }
    out[j] = '\0';
    return out;
}

static char *shell_quote_arg(const char *src) {
    size_t cap = strlen(src) * 2 + 16;
    char *out = (char *)malloc(cap);
    if (!out) return NULL;

    size_t j = 0;
#ifdef _WIN32
    out[j++] = '"';
    for (size_t i = 0; src[i] != '\0'; i++) {
        if (j + 4 >= cap) {
            cap *= 2;
            char *grown = (char *)realloc(out, cap);
            if (!grown) { free(out); return NULL; }
            out = grown;
        }
        if (src[i] == '"') {
            out[j++] = '\\';
            out[j++] = '"';
        } else {
            out[j++] = src[i];
        }
    }
    out[j++] = '"';
#else
    out[j++] = '\'';
    for (size_t i = 0; src[i] != '\0'; i++) {
        if (j + 8 >= cap) {
            cap *= 2;
            char *grown = (char *)realloc(out, cap);
            if (!grown) { free(out); return NULL; }
            out = grown;
        }
        if (src[i] == '\'') {
            out[j++] = '\'';
            out[j++] = '\\';
            out[j++] = '\'';
            out[j++] = '\'';
        } else {
            out[j++] = src[i];
        }
    }
    out[j++] = '\'';
#endif
    out[j] = '\0';
    return out;
}

/* -------------------------------------------------------------------------
 * Instruction IR & Parser
 * ------------------------------------------------------------------------- */

typedef enum {
    OP_RIGHT,
    OP_LEFT,
    OP_UP,
    OP_DOWN,
    OP_SHOW,
    OP_ASK,
    OP_LOOP,
    OP_END,
    OP_CALC,
    OP_NOTE,
    OP_READ,
    OP_WEB,
    OP_RUN,
    OP_BOT
} OpKind;

typedef struct {
    OpKind kind;
    int line;
    size_t jump; /* Matching LOOP/END index */
    char *arg1;
    char *arg2;
} Instr;

typedef struct {
    Instr *items;
    size_t count;
    size_t cap;
} Program;

static void program_free(Program *prog) {
    for (size_t i = 0; i < prog->count; i++) {
        free(prog->items[i].arg1);
        free(prog->items[i].arg2);
    }
    free(prog->items);
    prog->items = NULL;
    prog->count = 0;
    prog->cap = 0;
}

static bool program_push(Program *prog, Instr ins) {
    if (prog->count == prog->cap) {
        size_t new_cap = prog->cap == 0 ? 64 : prog->cap * 2;
        Instr *grown = (Instr *)realloc(prog->items, new_cap * sizeof(Instr));
        if (!grown) return false;
        prog->items = grown;
        prog->cap = new_cap;
    }
    prog->items[prog->count++] = ins;
    return true;
}

typedef struct {
    const char *src;
    size_t len;
    size_t pos;
    int line;
} Scanner;

static void skip_ws_and_comments(Scanner *sc) {
    while (sc->pos < sc->len) {
        char ch = sc->src[sc->pos];
        if (ch == ' ' || ch == '\t' || ch == '\r') {
            sc->pos++;
        } else if (ch == '\n') {
            sc->line++;
            sc->pos++;
        } else if (ch == '#') {
            while (sc->pos < sc->len && sc->src[sc->pos] != '\n') {
                sc->pos++;
            }
        } else {
            break;
        }
    }
}

static char *read_quoted_string(Scanner *sc, const char *cmd_name, int cmd_line) {
    while (sc->pos < sc->len && (sc->src[sc->pos] == ' ' || sc->src[sc->pos] == '\t' || sc->src[sc->pos] == '\r')) {
        sc->pos++;
    }
    if (sc->pos >= sc->len || sc->src[sc->pos] != '"') {
        fprintf(stderr, "Error [line %d]: %s expects a double-quoted string argument\n", cmd_line, cmd_name);
        return NULL;
    }

    int start_line = sc->line;
    sc->pos++; /* skip opening quote */

    size_t cap = 64;
    size_t len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) {
        fprintf(stderr, "Error [line %d]: Out of memory\n", start_line);
        return NULL;
    }

    while (sc->pos < sc->len) {
        char ch = sc->src[sc->pos++];
        if (ch == '"') {
            buf[len] = '\0';
            return buf;
        }
        if (ch == '\n') {
            sc->line++;
        }
        char out_ch = ch;
        if (ch == '\\') {
            if (sc->pos >= sc->len) {
                free(buf);
                fprintf(stderr, "Error [line %d]: Unterminated escape sequence in string\n", start_line);
                return NULL;
            }
            char next = sc->src[sc->pos++];
            switch (next) {
                case 'n': out_ch = '\n'; break;
                case 't': out_ch = '\t'; break;
                case 'r': out_ch = '\r'; break;
                case '"': out_ch = '"'; break;
                case '\\': out_ch = '\\'; break;
                default: out_ch = next; break;
            }
        }
        if (len + 1 >= cap) {
            cap *= 2;
            char *grown = (char *)realloc(buf, cap);
            if (!grown) {
                free(buf);
                fprintf(stderr, "Error [line %d]: Out of memory\n", start_line);
                return NULL;
            }
            buf = grown;
        }
        buf[len++] = out_ch;
    }

    free(buf);
    fprintf(stderr, "Error [line %d]: Unterminated string literal\n", start_line);
    return NULL;
}

static bool parse_program(const char *source, Program *out) {
    out->items = NULL;
    out->count = 0;
    out->cap = 0;

    Scanner sc;
    sc.src = source;
    sc.len = strlen(source);
    sc.pos = 0;
    sc.line = 1;

    while (sc.pos < sc.len) {
        skip_ws_and_comments(&sc);
        if (sc.pos >= sc.len) break;

        int line = sc.line;
        char ch = sc.src[sc.pos];
        if (!isalpha((unsigned char)ch) && ch != '_') {
            fprintf(stderr, "Error [line %d]: Unexpected character '%c'\n", line, ch);
            program_free(out);
            return false;
        }

        size_t start = sc.pos;
        while (sc.pos < sc.len && (isalnum((unsigned char)sc.src[sc.pos]) || sc.src[sc.pos] == '_')) {
            sc.pos++;
        }
        size_t wlen = sc.pos - start;
        char word[64];
        if (wlen >= sizeof(word)) {
            fprintf(stderr, "Error [line %d]: Command name too long\n", line);
            program_free(out);
            return false;
        }
        memcpy(word, &sc.src[start], wlen);
        word[wlen] = '\0';

        Instr ins;
        memset(&ins, 0, sizeof(ins));
        ins.line = line;

        if (eb_strcasecmp(word, "RIGHT") == 0) {
            ins.kind = OP_RIGHT;
        } else if (eb_strcasecmp(word, "LEFT") == 0) {
            ins.kind = OP_LEFT;
        } else if (eb_strcasecmp(word, "UP") == 0) {
            ins.kind = OP_UP;
        } else if (eb_strcasecmp(word, "DOWN") == 0) {
            ins.kind = OP_DOWN;
        } else if (eb_strcasecmp(word, "SHOW") == 0) {
            ins.kind = OP_SHOW;
        } else if (eb_strcasecmp(word, "ASK") == 0) {
            ins.kind = OP_ASK;
        } else if (eb_strcasecmp(word, "LOOP") == 0) {
            ins.kind = OP_LOOP;
        } else if (eb_strcasecmp(word, "END") == 0) {
            ins.kind = OP_END;
        } else if (eb_strcasecmp(word, "CALC") == 0) {
            ins.kind = OP_CALC;
            ins.arg1 = read_quoted_string(&sc, "CALC", line);
            if (!ins.arg1) { program_free(out); return false; }
        } else if (eb_strcasecmp(word, "NOTE") == 0) {
            ins.kind = OP_NOTE;
            ins.arg1 = read_quoted_string(&sc, "NOTE", line);
            if (!ins.arg1) { program_free(out); return false; }
            ins.arg2 = read_quoted_string(&sc, "NOTE", line);
            if (!ins.arg2) { free(ins.arg1); program_free(out); return false; }
        } else if (eb_strcasecmp(word, "READ") == 0) {
            ins.kind = OP_READ;
            ins.arg1 = read_quoted_string(&sc, "READ", line);
            if (!ins.arg1) { program_free(out); return false; }
        } else if (eb_strcasecmp(word, "WEB") == 0) {
            ins.kind = OP_WEB;
            ins.arg1 = read_quoted_string(&sc, "WEB", line);
            if (!ins.arg1) { program_free(out); return false; }
            ins.arg2 = read_quoted_string(&sc, "WEB", line);
            if (!ins.arg2) { free(ins.arg1); program_free(out); return false; }
        } else if (eb_strcasecmp(word, "RUN") == 0) {
            ins.kind = OP_RUN;
            ins.arg1 = read_quoted_string(&sc, "RUN", line);
            if (!ins.arg1) { program_free(out); return false; }
        } else if (eb_strcasecmp(word, "BOT") == 0) {
            ins.kind = OP_BOT;
            ins.arg1 = read_quoted_string(&sc, "BOT", line);
            if (!ins.arg1) { program_free(out); return false; }
            ins.arg2 = read_quoted_string(&sc, "BOT", line);
            if (!ins.arg2) { free(ins.arg1); program_free(out); return false; }
        } else {
            fprintf(stderr, "Error [line %d]: Unknown command '%s'\n", line, word);
            program_free(out);
            return false;
        }

        if (!program_push(out, ins)) {
            free(ins.arg1);
            free(ins.arg2);
            fprintf(stderr, "Error [line %d]: Out of memory\n", line);
            program_free(out);
            return false;
        }
    }

    /* Pre-check matching LOOP / END pairs */
    size_t *stack = (size_t *)malloc((out->count + 1) * sizeof(size_t));
    if (!stack) {
        fprintf(stderr, "Error: Out of memory during LOOP/END validation\n");
        program_free(out);
        return false;
    }
    size_t top = 0;
    for (size_t i = 0; i < out->count; i++) {
        if (out->items[i].kind == OP_LOOP) {
            stack[top++] = i;
        } else if (out->items[i].kind == OP_END) {
            if (top == 0) {
                fprintf(stderr, "Error [line %d]: Unmatched 'END' without preceding 'LOOP'\n", out->items[i].line);
                free(stack);
                program_free(out);
                return false;
            }
            size_t open_idx = stack[--top];
            out->items[open_idx].jump = i;
            out->items[i].jump = open_idx;
        }
    }
    if (top > 0) {
        size_t unclosed = stack[top - 1];
        fprintf(stderr, "Error [line %d]: Unclosed 'LOOP' missing matching 'END'\n", out->items[unclosed].line);
        free(stack);
        program_free(out);
        return false;
    }
    free(stack);
    return true;
}

/* -------------------------------------------------------------------------
 * Persistent VM State & Execution Engine
 * ------------------------------------------------------------------------- */

typedef struct {
    unsigned char *tape;
    int ptr;
} VmState;

static bool vm_init(VmState *vm) {
    vm->tape = (unsigned char *)calloc(TAPE_SIZE, 1);
    if (!vm->tape) {
        fprintf(stderr, "Error: Out of memory allocating tape\n");
        return false;
    }
    vm->ptr = 0;
    return true;
}

static void vm_free(VmState *vm) {
    free(vm->tape);
    vm->tape = NULL;
    vm->ptr = 0;
}

static int execute_program(const Program *prog, VmState *vm) {
    for (size_t ip = 0; ip < prog->count; ip++) {
        const Instr *ins = &prog->items[ip];
        switch (ins->kind) {
            case OP_RIGHT:
                if (vm->ptr + 1 >= TAPE_SIZE) {
                    fprintf(stderr, "Error [line %d]: Memory pointer out of bounds (upper limit %d)\n", ins->line, TAPE_SIZE - 1);
                    return 1;
                }
                vm->ptr++;
                break;

            case OP_LEFT:
                if (vm->ptr - 1 < 0) {
                    fprintf(stderr, "Error [line %d]: Memory pointer out of bounds (below 0)\n", ins->line);
                    return 1;
                }
                vm->ptr--;
                break;

            case OP_UP:
                vm->tape[vm->ptr]++;
                break;

            case OP_DOWN:
                vm->tape[vm->ptr]--;
                break;

            case OP_SHOW:
                putchar((int)vm->tape[vm->ptr]);
                fflush(stdout);
                break;

            case OP_ASK: {
                int ch = getchar();
                vm->tape[vm->ptr] = (ch == EOF) ? 0 : (unsigned char)ch;
                break;
            }

            case OP_LOOP:
                if (vm->tape[vm->ptr] == 0) {
                    ip = ins->jump;
                }
                break;

            case OP_END:
                if (vm->tape[vm->ptr] != 0) {
                    ip = ins->jump;
                }
                break;

            case OP_CALC: {
                double val = 0.0;
                char err_buf[256];
                if (!eval_calc(ins->arg1, &val, err_buf, sizeof(err_buf))) {
                    fprintf(stderr, "Error [line %d]: %s\n", ins->line, err_buf);
                    return 1;
                }
                if (fabs(val) < 1e-12) val = 0.0;
                printf("%.12g\n", val);
                break;
            }

            case OP_NOTE: {
                FILE *fp = fopen(ins->arg1, "ab");
                if (!fp) {
                    fprintf(stderr, "Error [line %d]: Failed to open note file '%s'\n", ins->line, ins->arg1);
                    return 1;
                }
                fprintf(fp, "%s\n", ins->arg2);
                fclose(fp);
                printf("[NOTE] Saved to %s\n", ins->arg1);
                break;
            }

            case OP_READ: {
                char *content = read_file_all(ins->arg1, NULL);
                if (!content) {
                    fprintf(stderr, "Error [line %d]: File not found or unreadable: '%s'\n", ins->line, ins->arg1);
                    return 1;
                }
                fputs(content, stdout);
                if (content[0] != '\0' && content[strlen(content) - 1] != '\n') {
                    putchar('\n');
                }
                free(content);
                break;
            }

            case OP_WEB: {
                FILE *fp = fopen(ins->arg1, "wb");
                if (!fp) {
                    fprintf(stderr, "Error [line %d]: Failed to create HTML file '%s'\n", ins->line, ins->arg1);
                    return 1;
                }
                fputs(ins->arg2, fp);
                fclose(fp);
                printf("[WEB] Created %s\n", ins->arg1);
                break;
            }

            case OP_RUN: {
                int raw = system(ins->arg1);
                int code = normalize_exit_code(raw);
                printf("[RUN] Exit code: %d\n", code);
                break;
            }

            case OP_BOT: {
                char *escaped = json_escape(ins->arg2);
                if (!escaped) {
                    fprintf(stderr, "Error [line %d]: Out of memory\n", ins->line);
                    return 1;
                }
                size_t json_cap = strlen(escaped) + 32;
                char *payload = (char *)malloc(json_cap);
                if (!payload) {
                    free(escaped);
                    fprintf(stderr, "Error [line %d]: Out of memory\n", ins->line);
                    return 1;
                }
                snprintf(payload, json_cap, "{\"content\":\"%s\"}", escaped);
                free(escaped);

                char *q_payload = shell_quote_arg(payload);
                char *q_url = shell_quote_arg(ins->arg1);
                free(payload);
                if (!q_payload || !q_url) {
                    free(q_payload);
                    free(q_url);
                    fprintf(stderr, "Error [line %d]: Out of memory\n", ins->line);
                    return 1;
                }

                size_t cmd_cap = strlen(q_payload) + strlen(q_url) + 128;
                char *cmd = (char *)malloc(cmd_cap);
                if (!cmd) {
                    free(q_payload);
                    free(q_url);
                    fprintf(stderr, "Error [line %d]: Out of memory\n", ins->line);
                    return 1;
                }
                snprintf(cmd, cmd_cap,
                         "curl -sS -X POST -H \"Content-Type: application/json\" -d %s %s",
                         q_payload, q_url);
                free(q_payload);
                free(q_url);

                int raw = system(cmd);
                int code = normalize_exit_code(raw);
                free(cmd);
                printf("[BOT] Webhook request finished (exit code: %d)\n", code);
                break;
            }
        }
    }

    return 0;
}

static int run_source(const char *source, VmState *vm) {
    Program prog;
    if (!parse_program(source, &prog)) {
        return 1;
    }
    int rc = execute_program(&prog, vm);
    program_free(&prog);
    return rc;
}

/* -------------------------------------------------------------------------
 * REPL mode (engbf with no arguments)
 * ------------------------------------------------------------------------- */

static int count_loop_balance(const char *line) {
    int delta = 0;
    size_t i = 0;
    size_t len = strlen(line);
    bool in_str = false;

    while (i < len) {
        char ch = line[i];
        if (in_str) {
            if (ch == '\\' && i + 1 < len) {
                i += 2;
                continue;
            }
            if (ch == '"') in_str = false;
            i++;
            continue;
        }
        if (ch == '#') break;
        if (ch == '"') {
            in_str = true;
            i++;
            continue;
        }
        if (isalpha((unsigned char)ch) || ch == '_') {
            size_t start = i;
            while (i < len && (isalnum((unsigned char)line[i]) || line[i] == '_')) i++;
            size_t wlen = i - start;
            char word[64];
            if (wlen < sizeof(word)) {
                memcpy(word, &line[start], wlen);
                word[wlen] = '\0';
                if (eb_strcasecmp(word, "LOOP") == 0) delta++;
                else if (eb_strcasecmp(word, "END") == 0) delta--;
            }
            continue;
        }
        i++;
    }
    return delta;
}

static int run_repl(void) {
    VmState vm;
    if (!vm_init(&vm)) return 1;

    printf("engbf %s REPL (type 'exit' to quit)\n", ENGBF_VERSION);
    fflush(stdout);

    char line[4096];
    char *buffer = NULL;
    size_t buf_len = 0;
    int loop_depth = 0;

    for (;;) {
        printf(loop_depth > 0 ? "...   " : "engbf> ");
        fflush(stdout);

        if (!fgets(line, sizeof(line), stdin)) {
            putchar('\n');
            break;
        }

        /* Trim leading/trailing whitespace to detect exit/empty line */
        char *start = line;
        while (*start && isspace((unsigned char)*start)) start++;
        size_t slen = strlen(start);
        while (slen > 0 && isspace((unsigned char)start[slen - 1])) slen--;
        start[slen] = '\0';

        if (loop_depth == 0) {
            if (slen == 0) continue;
            if ((slen == 4 && eb_strcasecmp(start, "exit") == 0) ||
                (slen == 4 && eb_strcasecmp(start, "quit") == 0)) {
                break;
            }
            if (slen == 6 && eb_strcasecmp(start, "--help") == 0) {
                printf("Commands: RIGHT LEFT UP DOWN SHOW ASK LOOP END CALC NOTE READ WEB RUN BOT | exit\n");
                continue;
            }
        }

        /* Append line (with newline) to pending buffer */
        size_t add_len = strlen(line);
        char *grown = (char *)realloc(buffer, buf_len + add_len + 2);
        if (!grown) {
            fprintf(stderr, "Error: Out of memory in REPL\n");
            free(buffer);
            vm_free(&vm);
            return 1;
        }
        buffer = grown;
        memcpy(buffer + buf_len, line, add_len);
        buf_len += add_len;
        buffer[buf_len++] = '\n';
        buffer[buf_len] = '\0';

        loop_depth += count_loop_balance(line);
        if (loop_depth < 0) {
            /* Let parser report unmatched END with line number */
            loop_depth = 0;
        }

        if (loop_depth == 0) {
            bool had_show = false;
            Program prog;
            if (parse_program(buffer, &prog)) {
                for (size_t i = 0; i < prog.count; i++) {
                    if (prog.items[i].kind == OP_SHOW) had_show = true;
                }
                execute_program(&prog, &vm);
                if (had_show) {
                    putchar('\n');
                    fflush(stdout);
                }
                program_free(&prog);
            }
            free(buffer);
            buffer = NULL;
            buf_len = 0;
        }
    }

    free(buffer);
    vm_free(&vm);
    return 0;
}

/* -------------------------------------------------------------------------
 * CLI
 * ------------------------------------------------------------------------- */

static void print_help(const char *prog) {
    printf(
        "engbf %s - English Extended Brainfuck interpreter\n\n"
        "Usage:\n"
        "  %s                 Start interactive REPL mode\n"
        "  %s <file.eb>       Run an engbf script\n"
        "  %s -c \"<code>\"     Execute engbf command(s) directly\n"
        "  %s --version       Print version information\n"
        "  %s --help          Print this help message\n\n"
        "Basic commands (case-insensitive):\n"
        "  RIGHT             Move memory pointer right (30,000 cells)\n"
        "  LEFT              Move memory pointer left\n"
        "  UP                Increment current cell by 1\n"
        "  DOWN              Decrement current cell by 1\n"
        "  SHOW              Print current cell as ASCII character\n"
        "  ASK               Read 1 character into current cell\n"
        "  LOOP              Repeat while current cell != 0\n"
        "  END               End of LOOP block\n\n"
        "Extended commands:\n"
        "  CALC \"expr\"            Evaluate arithmetic (+, -, *, /, parentheses)\n"
        "  NOTE \"file\" \"text\"     Append a note line to file\n"
        "  READ \"file\"            Print file contents\n"
        "  WEB  \"file\" \"html\"     Create an HTML file\n"
        "  RUN  \"command\"         Run an external command and print exit code\n"
        "  BOT  \"url\"  \"msg\"      Send Discord webhook message via curl\n",
        ENGBF_VERSION, prog, prog, prog, prog, prog
    );
}

int main(int argc, char **argv) {
    /* Keep eb_strdup referenced cleanly */
    (void)eb_strdup;

    /* No arguments -> Interactive REPL */
    if (argc < 2) {
        return run_repl();
    }

    if (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-v") == 0) {
        printf("engbf %s\n", ENGBF_VERSION);
        return 0;
    }

    if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
        print_help(argv[0]);
        return 0;
    }

    /* Inline execution: engbf -c "CALC \"10+20\"" */
    if (strcmp(argv[1], "-c") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Error: -c requires a command string\n");
            return 1;
        }
        VmState vm;
        if (!vm_init(&vm)) return 1;
        int rc = run_source(argv[2], &vm);
        vm_free(&vm);
        return rc;
    }

    const char *path = argv[1];
    char *source = read_file_all(path, NULL);
    if (!source) {
        fprintf(stderr, "Error: File not found or unreadable: %s\n", path);
        return 1;
    }

    VmState vm;
    if (!vm_init(&vm)) {
        free(source);
        return 1;
    }
    int rc = run_source(source, &vm);
    free(source);
    vm_free(&vm);
    return rc;
}

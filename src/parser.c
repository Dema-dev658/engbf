#include "engbf.h"

#include <stdlib.h>
#include <string.h>

/* -------------------------------------------------------------------------
 * AST Alloc / Free
 * ------------------------------------------------------------------------- */

Expr *ast_expr_new(ExprKind kind, int line) {
    Expr *e = (Expr *)calloc(1, sizeof(Expr));
    if (e) {
        e->kind = kind;
        e->line = line;
    }
    return e;
}

Stmt *ast_stmt_new(StmtKind kind, int line) {
    Stmt *s = (Stmt *)calloc(1, sizeof(Stmt));
    if (s) {
        s->kind = kind;
        s->line = line;
    }
    return s;
}

void ast_expr_free(Expr *e) {
    if (!e) return;
    switch (e->kind) {
        case EXPR_NONE:
        case EXPR_BOOL:
        case EXPR_INT:
        case EXPR_FLOAT:
            break;
        case EXPR_STR:
        case EXPR_FSTR:
            free(e->as.s.data);
            break;
        case EXPR_IDENT:
            free(e->as.ident);
            break;
        case EXPR_LIST:
            for (size_t i = 0; i < e->as.list.count; i++) ast_expr_free(e->as.list.items[i]);
            free(e->as.list.items);
            break;
        case EXPR_DICT:
            for (size_t i = 0; i < e->as.dict.count; i++) {
                ast_expr_free(e->as.dict.items[i].key);
                ast_expr_free(e->as.dict.items[i].val);
            }
            free(e->as.dict.items);
            break;
        case EXPR_UNARY:
            free(e->as.unary.op);
            ast_expr_free(e->as.unary.operand);
            break;
        case EXPR_BINARY:
            free(e->as.binary.op);
            ast_expr_free(e->as.binary.left);
            ast_expr_free(e->as.binary.right);
            break;
        case EXPR_CALL:
            ast_expr_free(e->as.call.callee);
            for (size_t i = 0; i < e->as.call.argc; i++) ast_expr_free(e->as.call.args[i]);
            free(e->as.call.args);
            break;
        case EXPR_INDEX:
            ast_expr_free(e->as.index.target);
            ast_expr_free(e->as.index.index);
            break;
        case EXPR_SLICE:
            ast_expr_free(e->as.slice.target);
            ast_expr_free(e->as.slice.start);
            ast_expr_free(e->as.slice.stop);
            break;
        case EXPR_ATTR:
            ast_expr_free(e->as.attr.target);
            free(e->as.attr.attr);
            break;
    }
    free(e);
}

static void free_stmt_array(Stmt **items, size_t count) {
    for (size_t i = 0; i < count; i++) ast_stmt_free(items[i]);
    free(items);
}

void ast_stmt_free(Stmt *s) {
    if (!s) return;
    switch (s->kind) {
        case STMT_EXPR:
            ast_expr_free(s->as.expr);
            break;
        case STMT_ASSIGN:
            ast_expr_free(s->as.assign.target);
            ast_expr_free(s->as.assign.value);
            break;
        case STMT_MULTI_ASSIGN:
            for (size_t i = 0; i < s->as.multi_assign.target_count; i++)
                ast_expr_free(s->as.multi_assign.targets[i]);
            free(s->as.multi_assign.targets);
            for (size_t i = 0; i < s->as.multi_assign.value_count; i++)
                ast_expr_free(s->as.multi_assign.values[i]);
            free(s->as.multi_assign.values);
            break;
        case STMT_AUG_ASSIGN:
            ast_expr_free(s->as.aug_assign.target);
            free(s->as.aug_assign.op);
            ast_expr_free(s->as.aug_assign.value);
            break;
        case STMT_IF:
            for (size_t i = 0; i < s->as.if_stmt.branch_count; i++) {
                ast_expr_free(s->as.if_stmt.branches[i].cond);
                free_stmt_array(s->as.if_stmt.branches[i].body, s->as.if_stmt.branches[i].body_count);
            }
            free(s->as.if_stmt.branches);
            free_stmt_array(s->as.if_stmt.else_body, s->as.if_stmt.else_count);
            break;
        case STMT_WHILE:
            ast_expr_free(s->as.while_stmt.cond);
            free_stmt_array(s->as.while_stmt.body, s->as.while_stmt.body_count);
            break;
        case STMT_FOR:
            free(s->as.for_stmt.var_name);
            ast_expr_free(s->as.for_stmt.iter);
            free_stmt_array(s->as.for_stmt.body, s->as.for_stmt.body_count);
            break;
        case STMT_BREAK:
        case STMT_CONTINUE:
        case STMT_PASS:
            break;
        case STMT_RETURN:
            ast_expr_free(s->as.ret_expr);
            break;
        case STMT_DEF:
            free(s->as.def_stmt.name);
            for (size_t i = 0; i < s->as.def_stmt.param_count; i++) {
                free(s->as.def_stmt.params[i].name);
                ast_expr_free(s->as.def_stmt.params[i].default_expr);
            }
            free(s->as.def_stmt.params);
            free_stmt_array(s->as.def_stmt.body, s->as.def_stmt.body_count);
            break;
        case STMT_CLASS:
            free(s->as.class_stmt.name);
            free_stmt_array(s->as.class_stmt.body, s->as.class_stmt.body_count);
            break;
        case STMT_TRY:
            free_stmt_array(s->as.try_stmt.try_body, s->as.try_stmt.try_count);
            free(s->as.try_stmt.exc_type);
            free(s->as.try_stmt.exc_var);
            free_stmt_array(s->as.try_stmt.except_body, s->as.try_stmt.except_count);
            free_stmt_array(s->as.try_stmt.finally_body, s->as.try_stmt.finally_count);
            break;
        case STMT_RAISE:
            ast_expr_free(s->as.raise_expr);
            break;
        case STMT_IMPORT:
            free(s->as.import_stmt.module_name);
            free(s->as.import_stmt.symbol_name);
            break;
        case STMT_BF_CMD:
            free(s->as.bf.arg1);
            free(s->as.bf.arg2);
            free_stmt_array(s->as.bf.loop_body, s->as.bf.loop_count);
            break;
    }
    free(s);
}

void ast_program_free(Program *p) {
    if (!p) return;
    free_stmt_array(p->items, p->count);
    p->items = NULL;
    p->count = 0;
}

/* -------------------------------------------------------------------------
 * Parser State
 * ------------------------------------------------------------------------- */

typedef struct {
    const TokenList *tokens;
    size_t pos;
    char *err_buf;
    size_t err_size;
    int *err_line;
    bool has_error;
} Parser;

static void p_error(Parser *p, int line, const char *fmt, const char *arg) {
    if (p->has_error) return;
    p->has_error = true;
    *p->err_line = line;
    snprintf(p->err_buf, p->err_size, fmt, arg);
}

static const Token *cur(const Parser *p) {
    return &p->tokens->items[p->pos];
}

static const Token *peek(const Parser *p, size_t off) {
    size_t idx = p->pos + off;
    if (idx >= p->tokens->count) return &p->tokens->items[p->tokens->count - 1];
    return &p->tokens->items[idx];
}

static const Token *adv(Parser *p) {
    const Token *t = &p->tokens->items[p->pos];
    if (t->kind != TOK_EOF) p->pos++;
    return t;
}

static bool expect(Parser *p, TokenKind kind, const char *label) {
    if (cur(p)->kind != kind) {
        p_error(p, cur(p)->line, "SyntaxError: Expected %s", label);
        return false;
    }
    adv(p);
    return true;
}

static void skip_newlines(Parser *p) {
    while (cur(p)->kind == TOK_NEWLINE || cur(p)->kind == TOK_SEMICOLON) adv(p);
}

static void stmt_vec_push(Stmt ***vec, size_t *count, size_t *cap, Stmt *s) {
    if (*count == *cap) {
        size_t new_cap = (*cap == 0) ? 8 : (*cap * 2);
        Stmt **grown = (Stmt **)realloc(*vec, new_cap * sizeof(Stmt *));
        if (!grown) return;
        *vec = grown;
        *cap = new_cap;
    }
    (*vec)[(*count)++] = s;
}

static void expr_vec_push(Expr ***vec, size_t *count, size_t *cap, Expr *e) {
    if (*count == *cap) {
        size_t new_cap = (*cap == 0) ? 4 : (*cap * 2);
        Expr **grown = (Expr **)realloc(*vec, new_cap * sizeof(Expr *));
        if (!grown) return;
        *vec = grown;
        *cap = new_cap;
    }
    (*vec)[(*count)++] = e;
}

/* Check legacy v1/v2 Brainfuck command names */
static bool match_bf_word(const Token *t, BfOpKind *out_op) {
    if (t->kind != TOK_IDENT) return false;
    const char *w = t->lexeme;
    if (eb_strcasecmp(w, "RIGHT") == 0) { *out_op = BF_RIGHT; return true; }
    if (eb_strcasecmp(w, "LEFT") == 0) { *out_op = BF_LEFT; return true; }
    if (eb_strcasecmp(w, "UP") == 0) { *out_op = BF_UP; return true; }
    if (eb_strcasecmp(w, "DOWN") == 0) { *out_op = BF_DOWN; return true; }
    if (eb_strcasecmp(w, "SHOW") == 0) { *out_op = BF_SHOW; return true; }
    if (eb_strcasecmp(w, "ASK") == 0) { *out_op = BF_ASK; return true; }
    if (eb_strcasecmp(w, "LOOP") == 0) { *out_op = BF_LOOP; return true; }
    if (eb_strcasecmp(w, "CALC") == 0) { *out_op = BF_CALC; return true; }
    if (eb_strcasecmp(w, "NOTE") == 0) { *out_op = BF_NOTE; return true; }
    if (eb_strcasecmp(w, "READ") == 0) { *out_op = BF_READ; return true; }
    if (eb_strcasecmp(w, "WEB") == 0) { *out_op = BF_WEB; return true; }
    if (eb_strcasecmp(w, "RUN") == 0) { *out_op = BF_RUN; return true; }
    if (eb_strcasecmp(w, "BOT") == 0) { *out_op = BF_BOT; return true; }
    return false;
}

static bool is_bf_end(const Token *t) {
    return t->kind == TOK_IDENT && eb_strcasecmp(t->lexeme, "END") == 0;
}

/* Forward declarations */
static Expr *parse_expr(Parser *p);
static bool parse_stmt(Parser *p, Stmt ***out_vec, size_t *out_count, size_t *out_cap);

/* -------------------------------------------------------------------------
 * Expressions
 * ------------------------------------------------------------------------- */

static Expr *parse_primary(Parser *p) {
    const Token *t = cur(p);

    if (t->kind == TOK_NONE) { adv(p); return ast_expr_new(EXPR_NONE, t->line); }
    if (t->kind == TOK_TRUE || t->kind == TOK_FALSE) {
        adv(p);
        Expr *e = ast_expr_new(EXPR_BOOL, t->line);
        e->as.b = (t->kind == TOK_TRUE);
        return e;
    }
    if (t->kind == TOK_INT) {
        adv(p);
        Expr *e = ast_expr_new(EXPR_INT, t->line);
        e->as.i = strtoll(t->lexeme, NULL, 10);
        return e;
    }
    if (t->kind == TOK_FLOAT) {
        adv(p);
        Expr *e = ast_expr_new(EXPR_FLOAT, t->line);
        e->as.f = strtod(t->lexeme, NULL);
        return e;
    }
    if (t->kind == TOK_STR || t->kind == TOK_FSTR) {
        adv(p);
        Expr *e = ast_expr_new(t->kind == TOK_FSTR ? EXPR_FSTR : EXPR_STR, t->line);
        e->as.s.data = eb_strndup(t->lexeme, t->len);
        e->as.s.len = t->len;
        return e;
    }
    if (t->kind == TOK_IDENT) {
        adv(p);
        Expr *e = ast_expr_new(EXPR_IDENT, t->line);
        e->as.ident = eb_strdup(t->lexeme);
        return e;
    }
    if (t->kind == TOK_LPAREN) {
        adv(p);
        Expr *inner = parse_expr(p);
        if (!inner) return NULL;
        if (!expect(p, TOK_RPAREN, "')'")) { ast_expr_free(inner); return NULL; }
        return inner;
    }
    if (t->kind == TOK_LBRACKET) {
        int line = t->line;
        adv(p);
        Expr **items = NULL;
        size_t count = 0, cap = 0;
        if (cur(p)->kind != TOK_RBRACKET) {
            for (;;) {
                Expr *el = parse_expr(p);
                if (!el) {
                    for (size_t i = 0; i < count; i++) ast_expr_free(items[i]);
                    free(items);
                    return NULL;
                }
                expr_vec_push(&items, &count, &cap, el);
                if (cur(p)->kind == TOK_COMMA) {
                    adv(p);
                    if (cur(p)->kind == TOK_RBRACKET) break;
                    continue;
                }
                break;
            }
        }
        if (!expect(p, TOK_RBRACKET, "']'")) {
            for (size_t i = 0; i < count; i++) ast_expr_free(items[i]);
            free(items);
            return NULL;
        }
        Expr *e = ast_expr_new(EXPR_LIST, line);
        e->as.list.items = items;
        e->as.list.count = count;
        return e;
    }
    if (t->kind == TOK_LBRACE) {
        int line = t->line;
        adv(p);
        DictLitItem *items = NULL;
        size_t count = 0, cap = 0;
        if (cur(p)->kind != TOK_RBRACE) {
            for (;;) {
                Expr *k = parse_expr(p);
                if (!k) goto dict_fail;
                if (!expect(p, TOK_COLON, "':'")) { ast_expr_free(k); goto dict_fail; }
                Expr *v = parse_expr(p);
                if (!v) { ast_expr_free(k); goto dict_fail; }
                if (count == cap) {
                    size_t nc = cap == 0 ? 4 : cap * 2;
                    DictLitItem *g = (DictLitItem *)realloc(items, nc * sizeof(DictLitItem));
                    if (!g) { ast_expr_free(k); ast_expr_free(v); goto dict_fail; }
                    items = g; cap = nc;
                }
                items[count].key = k;
                items[count].val = v;
                count++;
                if (cur(p)->kind == TOK_COMMA) {
                    adv(p);
                    if (cur(p)->kind == TOK_RBRACE) break;
                    continue;
                }
                break;
            }
        }
        if (!expect(p, TOK_RBRACE, "'}'")) goto dict_fail;
        Expr *e = ast_expr_new(EXPR_DICT, line);
        e->as.dict.items = items;
        e->as.dict.count = count;
        return e;
    dict_fail:
        for (size_t i = 0; i < count; i++) {
            ast_expr_free(items[i].key);
            ast_expr_free(items[i].val);
        }
        free(items);
        return NULL;
    }

    p_error(p, t->line, "SyntaxError: Expected expression, got '%s'", token_kind_name(t->kind));
    return NULL;
}

static Expr *parse_postfix(Parser *p) {
    Expr *e = parse_primary(p);
    if (!e) return NULL;

    for (;;) {
        const Token *t = cur(p);
        if (t->kind == TOK_LPAREN) {
            int line = t->line;
            adv(p);
            Expr **args = NULL;
            size_t argc = 0, cap = 0;
            if (cur(p)->kind != TOK_RPAREN) {
                for (;;) {
                    Expr *a = parse_expr(p);
                    if (!a) {
                        for (size_t i = 0; i < argc; i++) ast_expr_free(args[i]);
                        free(args);
                        ast_expr_free(e);
                        return NULL;
                    }
                    expr_vec_push(&args, &argc, &cap, a);
                    if (cur(p)->kind == TOK_COMMA) {
                        adv(p);
                        if (cur(p)->kind == TOK_RPAREN) break;
                        continue;
                    }
                    break;
                }
            }
            if (!expect(p, TOK_RPAREN, "')'")) {
                for (size_t i = 0; i < argc; i++) ast_expr_free(args[i]);
                free(args);
                ast_expr_free(e);
                return NULL;
            }
            Expr *call = ast_expr_new(EXPR_CALL, line);
            call->as.call.callee = e;
            call->as.call.args = args;
            call->as.call.argc = argc;
            e = call;
        } else if (t->kind == TOK_LBRACKET) {
            int line = t->line;
            adv(p);
            Expr *first = NULL;
            if (cur(p)->kind != TOK_COLON) {
                first = parse_expr(p);
                if (!first) { ast_expr_free(e); return NULL; }
            }
            if (cur(p)->kind == TOK_COLON) {
                adv(p);
                Expr *stop = NULL;
                if (cur(p)->kind != TOK_RBRACKET) {
                    stop = parse_expr(p);
                    if (!stop) { ast_expr_free(first); ast_expr_free(e); return NULL; }
                }
                if (!expect(p, TOK_RBRACKET, "']'")) {
                    ast_expr_free(first); ast_expr_free(stop); ast_expr_free(e); return NULL;
                }
                Expr *sl = ast_expr_new(EXPR_SLICE, line);
                sl->as.slice.target = e;
                sl->as.slice.start = first;
                sl->as.slice.stop = stop;
                e = sl;
            } else {
                if (!expect(p, TOK_RBRACKET, "']'")) {
                    ast_expr_free(first); ast_expr_free(e); return NULL;
                }
                Expr *idx = ast_expr_new(EXPR_INDEX, line);
                idx->as.index.target = e;
                idx->as.index.index = first;
                e = idx;
            }
        } else if (t->kind == TOK_DOT) {
            int line = t->line;
            adv(p);
            if (cur(p)->kind != TOK_IDENT) {
                p_error(p, cur(p)->line, "SyntaxError: Expected attribute name, got '%s'", token_kind_name(cur(p)->kind));
                ast_expr_free(e);
                return NULL;
            }
            const Token *attr = adv(p);
            Expr *ae = ast_expr_new(EXPR_ATTR, line);
            ae->as.attr.target = e;
            ae->as.attr.attr = eb_strdup(attr->lexeme);
            e = ae;
        } else {
            break;
        }
    }
    return e;
}

static Expr *parse_power(Parser *p) {
    Expr *base = parse_postfix(p);
    if (!base) return NULL;
    if (cur(p)->kind == TOK_DSTAR) {
        int line = cur(p)->line;
        adv(p);
        Expr *exp = parse_power(p);
        if (!exp) { ast_expr_free(base); return NULL; }
        Expr *b = ast_expr_new(EXPR_BINARY, line);
        b->as.binary.op = eb_strdup("**");
        b->as.binary.left = base;
        b->as.binary.right = exp;
        return b;
    }
    return base;
}

static Expr *parse_unary(Parser *p) {
    if (cur(p)->kind == TOK_PLUS || cur(p)->kind == TOK_MINUS) {
        const Token *op = adv(p);
        Expr *operand = parse_unary(p);
        if (!operand) return NULL;
        Expr *u = ast_expr_new(EXPR_UNARY, op->line);
        u->as.unary.op = eb_strdup(op->lexeme);
        u->as.unary.operand = operand;
        return u;
    }
    return parse_power(p);
}

static Expr *parse_mul(Parser *p) {
    Expr *left = parse_unary(p);
    if (!left) return NULL;
    while (cur(p)->kind == TOK_STAR || cur(p)->kind == TOK_SLASH ||
           cur(p)->kind == TOK_DSLASH || cur(p)->kind == TOK_PERCENT) {
        const Token *op = adv(p);
        Expr *right = parse_unary(p);
        if (!right) { ast_expr_free(left); return NULL; }
        Expr *b = ast_expr_new(EXPR_BINARY, op->line);
        b->as.binary.op = eb_strdup(op->lexeme);
        b->as.binary.left = left;
        b->as.binary.right = right;
        left = b;
    }
    return left;
}

static Expr *parse_add(Parser *p) {
    Expr *left = parse_mul(p);
    if (!left) return NULL;
    while (cur(p)->kind == TOK_PLUS || cur(p)->kind == TOK_MINUS) {
        const Token *op = adv(p);
        Expr *right = parse_mul(p);
        if (!right) { ast_expr_free(left); return NULL; }
        Expr *b = ast_expr_new(EXPR_BINARY, op->line);
        b->as.binary.op = eb_strdup(op->lexeme);
        b->as.binary.left = left;
        b->as.binary.right = right;
        left = b;
    }
    return left;
}

static Expr *parse_cmp(Parser *p) {
    Expr *left = parse_add(p);
    if (!left) return NULL;
    for (;;) {
        const Token *t = cur(p);
        char *op_str = NULL;
        if (t->kind == TOK_EQEQ || t->kind == TOK_NEQ ||
            t->kind == TOK_LT || t->kind == TOK_LTE ||
            t->kind == TOK_GT || t->kind == TOK_GTE ||
            t->kind == TOK_IN) {
            op_str = eb_strdup(t->lexeme);
            adv(p);
        } else if (t->kind == TOK_NOT && peek(p, 1)->kind == TOK_IN) {
            op_str = eb_strdup("not in");
            adv(p); adv(p);
        } else {
            break;
        }
        Expr *right = parse_add(p);
        if (!right) { free(op_str); ast_expr_free(left); return NULL; }
        Expr *b = ast_expr_new(EXPR_BINARY, t->line);
        b->as.binary.op = op_str;
        b->as.binary.left = left;
        b->as.binary.right = right;
        left = b;
    }
    return left;
}

static Expr *parse_not(Parser *p) {
    if (cur(p)->kind == TOK_NOT) {
        const Token *op = adv(p);
        Expr *operand = parse_not(p);
        if (!operand) return NULL;
        Expr *u = ast_expr_new(EXPR_UNARY, op->line);
        u->as.unary.op = eb_strdup("not");
        u->as.unary.operand = operand;
        return u;
    }
    return parse_cmp(p);
}

static Expr *parse_and(Parser *p) {
    Expr *left = parse_not(p);
    if (!left) return NULL;
    while (cur(p)->kind == TOK_AND) {
        const Token *op = adv(p);
        Expr *right = parse_not(p);
        if (!right) { ast_expr_free(left); return NULL; }
        Expr *b = ast_expr_new(EXPR_BINARY, op->line);
        b->as.binary.op = eb_strdup("and");
        b->as.binary.left = left;
        b->as.binary.right = right;
        left = b;
    }
    return left;
}

static Expr *parse_expr(Parser *p) {
    Expr *left = parse_and(p);
    if (!left) return NULL;
    while (cur(p)->kind == TOK_OR) {
        const Token *op = adv(p);
        Expr *right = parse_and(p);
        if (!right) { ast_expr_free(left); return NULL; }
        Expr *b = ast_expr_new(EXPR_BINARY, op->line);
        b->as.binary.op = eb_strdup("or");
        b->as.binary.left = left;
        b->as.binary.right = right;
        left = b;
    }
    return left;
}

/* -------------------------------------------------------------------------
 * Suites & Statements
 * ------------------------------------------------------------------------- */

static bool parse_suite(Parser *p, Stmt ***out_body, size_t *out_count) {
    *out_body = NULL;
    *out_count = 0;
    size_t cap = 0;

    if (!expect(p, TOK_COLON, "':'")) return false;

    if (cur(p)->kind != TOK_NEWLINE) {
        /* Inline single-line suite: if x: return x */
        if (!parse_stmt(p, out_body, out_count, &cap)) {
            free_stmt_array(*out_body, *out_count);
            *out_body = NULL; *out_count = 0;
            return false;
        }
        return true;
    }

    skip_newlines(p);
    if (!expect(p, TOK_INDENT, "indented block")) return false;

    while (cur(p)->kind != TOK_DEDENT && cur(p)->kind != TOK_EOF) {
        skip_newlines(p);
        if (cur(p)->kind == TOK_DEDENT || cur(p)->kind == TOK_EOF) break;
        if (!parse_stmt(p, out_body, out_count, &cap)) {
            free_stmt_array(*out_body, *out_count);
            *out_body = NULL; *out_count = 0;
            return false;
        }
        skip_newlines(p);
    }

    if (!expect(p, TOK_DEDENT, "dedent")) {
        free_stmt_array(*out_body, *out_count);
        *out_body = NULL; *out_count = 0;
        return false;
    }
    return true;
}

static Stmt *parse_bf_loop(Parser *p, int line) {
    Stmt **body = NULL;
    size_t count = 0, cap = 0;

    while (cur(p)->kind != TOK_EOF) {
        while (cur(p)->kind == TOK_NEWLINE || cur(p)->kind == TOK_INDENT || cur(p)->kind == TOK_DEDENT) {
            adv(p);
        }
        if (cur(p)->kind == TOK_EOF) break;
        if (is_bf_end(cur(p))) {
            adv(p);
            Stmt *s = ast_stmt_new(STMT_BF_CMD, line);
            s->as.bf.op = BF_LOOP;
            s->as.bf.loop_body = body;
            s->as.bf.loop_count = count;
            return s;
        }
        if (!parse_stmt(p, &body, &count, &cap)) {
            free_stmt_array(body, count);
            return NULL;
        }
    }

    free_stmt_array(body, count);
    p_error(p, line, "SyntaxError: Unclosed 'LOOP' missing matching '%s'", "END");
    return NULL;
}

static bool is_valid_bf_statement_start(const Parser *p, BfOpKind *out_op) {
    if (!match_bf_word(cur(p), out_op)) return false;
    const TokenKind nk = peek(p, 1)->kind;
    /* Do NOT treat as BF command if used as a Python assignment/call/index/attr/op */
    if (nk == TOK_EQ || nk == TOK_PLUSEQ || nk == TOK_MINUSEQ || nk == TOK_STAREQ || nk == TOK_SLASHEQ ||
        nk == TOK_LPAREN || nk == TOK_LBRACKET || nk == TOK_DOT || nk == TOK_COMMA) {
        return false;
    }
    /* Commands taking quoted string args must be followed by TOK_STR */
    if (*out_op == BF_CALC || *out_op == BF_NOTE || *out_op == BF_READ ||
        *out_op == BF_WEB || *out_op == BF_RUN || *out_op == BF_BOT) {
        return nk == TOK_STR;
    }
    return true;
}

static bool parse_bf_cmd(Parser *p, Stmt ***out_vec, size_t *out_count, size_t *out_cap, BfOpKind op) {
    const Token *t = adv(p);
    if (op == BF_LOOP) {
        Stmt *loop = parse_bf_loop(p, t->line);
        if (!loop) return false;
        stmt_vec_push(out_vec, out_count, out_cap, loop);
        return true;
    }

    Stmt *s = ast_stmt_new(STMT_BF_CMD, t->line);
    s->as.bf.op = op;

    if (op == BF_CALC || op == BF_READ || op == BF_RUN) {
        if (cur(p)->kind != TOK_STR) {
            p_error(p, t->line, "SyntaxError: %s expects a quoted string argument", t->lexeme);
            ast_stmt_free(s);
            return false;
        }
        const Token *a1 = adv(p);
        s->as.bf.arg1 = eb_strndup(a1->lexeme, a1->len);
    } else if (op == BF_NOTE || op == BF_WEB || op == BF_BOT) {
        if (cur(p)->kind != TOK_STR) {
            p_error(p, t->line, "SyntaxError: %s expects first string argument", t->lexeme);
            ast_stmt_free(s);
            return false;
        }
        const Token *a1 = adv(p);
        s->as.bf.arg1 = eb_strndup(a1->lexeme, a1->len);
        if (cur(p)->kind != TOK_STR) {
            p_error(p, t->line, "SyntaxError: %s expects second string argument", t->lexeme);
            ast_stmt_free(s);
            return false;
        }
        const Token *a2 = adv(p);
        s->as.bf.arg2 = eb_strndup(a2->lexeme, a2->len);
    }

    stmt_vec_push(out_vec, out_count, out_cap, s);
    return true;
}

static bool parse_stmt(Parser *p, Stmt ***out_vec, size_t *out_count, size_t *out_cap) {
    const Token *t = cur(p);

    if (is_bf_end(t) && peek(p, 1)->kind != TOK_EQ && peek(p, 1)->kind != TOK_LPAREN) {
        p_error(p, t->line, "SyntaxError: Unmatched 'END' without preceding '%s'", "LOOP");
        return false;
    }

    /* Check v1/v2 Brainfuck command */
    BfOpKind bf_op;
    if (is_valid_bf_statement_start(p, &bf_op)) {
        if (!parse_bf_cmd(p, out_vec, out_count, out_cap, bf_op)) return false;
        /* Allow multiple BF commands on the same line: e.g. UP UP UP SHOW */
        while (is_valid_bf_statement_start(p, &bf_op)) {
            if (!parse_bf_cmd(p, out_vec, out_count, out_cap, bf_op)) return false;
        }
        return true;
    }

    if (t->kind == TOK_PASS) {
        adv(p);
        stmt_vec_push(out_vec, out_count, out_cap, ast_stmt_new(STMT_PASS, t->line));
        return true;
    }
    if (t->kind == TOK_BREAK) {
        adv(p);
        stmt_vec_push(out_vec, out_count, out_cap, ast_stmt_new(STMT_BREAK, t->line));
        return true;
    }
    if (t->kind == TOK_CONTINUE) {
        adv(p);
        stmt_vec_push(out_vec, out_count, out_cap, ast_stmt_new(STMT_CONTINUE, t->line));
        return true;
    }
    if (t->kind == TOK_RETURN) {
        adv(p);
        Stmt *s = ast_stmt_new(STMT_RETURN, t->line);
        if (cur(p)->kind != TOK_NEWLINE && cur(p)->kind != TOK_DEDENT &&
            cur(p)->kind != TOK_SEMICOLON && cur(p)->kind != TOK_EOF) {
            s->as.ret_expr = parse_expr(p);
            if (!s->as.ret_expr) { ast_stmt_free(s); return false; }
        }
        stmt_vec_push(out_vec, out_count, out_cap, s);
        return true;
    }
    if (t->kind == TOK_RAISE) {
        adv(p);
        Stmt *s = ast_stmt_new(STMT_RAISE, t->line);
        if (cur(p)->kind != TOK_NEWLINE && cur(p)->kind != TOK_DEDENT &&
            cur(p)->kind != TOK_SEMICOLON && cur(p)->kind != TOK_EOF) {
            s->as.raise_expr = parse_expr(p);
            if (!s->as.raise_expr) { ast_stmt_free(s); return false; }
        }
        stmt_vec_push(out_vec, out_count, out_cap, s);
        return true;
    }
    if (t->kind == TOK_IMPORT) {
        adv(p);
        if (cur(p)->kind != TOK_IDENT) {
            p_error(p, cur(p)->line, "SyntaxError: Expected module name after '%s'", "import");
            return false;
        }
        const Token *mod = adv(p);
        Stmt *s = ast_stmt_new(STMT_IMPORT, t->line);
        s->as.import_stmt.module_name = eb_strdup(mod->lexeme);
        stmt_vec_push(out_vec, out_count, out_cap, s);
        return true;
    }
    if (t->kind == TOK_FROM) {
        adv(p);
        if (cur(p)->kind != TOK_IDENT) {
            p_error(p, cur(p)->line, "SyntaxError: Expected module name after '%s'", "from");
            return false;
        }
        const Token *mod = adv(p);
        if (!expect(p, TOK_IMPORT, "'import'")) return false;
        if (cur(p)->kind != TOK_IDENT) {
            p_error(p, cur(p)->line, "SyntaxError: Expected symbol name after '%s'", "import");
            return false;
        }
        const Token *sym = adv(p);
        Stmt *s = ast_stmt_new(STMT_IMPORT, t->line);
        s->as.import_stmt.module_name = eb_strdup(mod->lexeme);
        s->as.import_stmt.symbol_name = eb_strdup(sym->lexeme);
        stmt_vec_push(out_vec, out_count, out_cap, s);
        return true;
    }
    if (t->kind == TOK_IF) {
        int if_line = t->line;
        IfBranch *branches = NULL;
        size_t bcount = 0, bcap = 0;
        Stmt **else_body = NULL;
        size_t else_count = 0;

        for (;;) {
            int bline = cur(p)->line;
            adv(p); /* if or elif */
            Expr *cond = parse_expr(p);
            if (!cond) goto if_fail;
            Stmt **body = NULL;
            size_t body_count = 0;
            if (!parse_suite(p, &body, &body_count)) { ast_expr_free(cond); goto if_fail; }

            if (bcount == bcap) {
                size_t nc = bcap == 0 ? 4 : bcap * 2;
                IfBranch *g = (IfBranch *)realloc(branches, nc * sizeof(IfBranch));
                if (!g) { ast_expr_free(cond); free_stmt_array(body, body_count); goto if_fail; }
                branches = g; bcap = nc;
            }
            branches[bcount].cond = cond;
            branches[bcount].body = body;
            branches[bcount].body_count = body_count;
            branches[bcount].line = bline;
            bcount++;

            skip_newlines(p);
            if (cur(p)->kind == TOK_ELIF) continue;
            break;
        }
        if (cur(p)->kind == TOK_ELSE) {
            adv(p);
            if (!parse_suite(p, &else_body, &else_count)) goto if_fail;
        }
        Stmt *s = ast_stmt_new(STMT_IF, if_line);
        s->as.if_stmt.branches = branches;
        s->as.if_stmt.branch_count = bcount;
        s->as.if_stmt.else_body = else_body;
        s->as.if_stmt.else_count = else_count;
        stmt_vec_push(out_vec, out_count, out_cap, s);
        return true;

    if_fail:
        for (size_t i = 0; i < bcount; i++) {
            ast_expr_free(branches[i].cond);
            free_stmt_array(branches[i].body, branches[i].body_count);
        }
        free(branches);
        free_stmt_array(else_body, else_count);
        return false;
    }
    if (t->kind == TOK_WHILE) {
        adv(p);
        Expr *cond = parse_expr(p);
        if (!cond) return false;
        Stmt **body = NULL;
        size_t body_count = 0;
        if (!parse_suite(p, &body, &body_count)) { ast_expr_free(cond); return false; }
        Stmt *s = ast_stmt_new(STMT_WHILE, t->line);
        s->as.while_stmt.cond = cond;
        s->as.while_stmt.body = body;
        s->as.while_stmt.body_count = body_count;
        stmt_vec_push(out_vec, out_count, out_cap, s);
        return true;
    }
    if (t->kind == TOK_FOR) {
        adv(p);
        if (cur(p)->kind != TOK_IDENT) {
            p_error(p, cur(p)->line, "SyntaxError: Expected loop variable name after '%s'", "for");
            return false;
        }
        const Token *var = adv(p);
        if (!expect(p, TOK_IN, "'in'")) return false;
        Expr *iter = parse_expr(p);
        if (!iter) return false;
        Stmt **body = NULL;
        size_t body_count = 0;
        if (!parse_suite(p, &body, &body_count)) { ast_expr_free(iter); return false; }
        Stmt *s = ast_stmt_new(STMT_FOR, t->line);
        s->as.for_stmt.var_name = eb_strdup(var->lexeme);
        s->as.for_stmt.iter = iter;
        s->as.for_stmt.body = body;
        s->as.for_stmt.body_count = body_count;
        stmt_vec_push(out_vec, out_count, out_cap, s);
        return true;
    }
    if (t->kind == TOK_DEF) {
        adv(p);
        if (cur(p)->kind != TOK_IDENT) {
            p_error(p, cur(p)->line, "SyntaxError: Expected function name after '%s'", "def");
            return false;
        }
        const Token *name = adv(p);
        if (!expect(p, TOK_LPAREN, "'('")) return false;
        ParamSpec *params = NULL;
        size_t pcount = 0, pcap = 0;
        if (cur(p)->kind != TOK_RPAREN) {
            for (;;) {
                if (cur(p)->kind != TOK_IDENT) {
                    p_error(p, cur(p)->line, "SyntaxError: Expected parameter name, got '%s'", token_kind_name(cur(p)->kind));
                    goto def_fail;
                }
                const Token *pn = adv(p);
                Expr *def_expr = NULL;
                if (cur(p)->kind == TOK_EQ) {
                    adv(p);
                    def_expr = parse_expr(p);
                    if (!def_expr) goto def_fail;
                }
                if (pcount == pcap) {
                    size_t nc = pcap == 0 ? 4 : pcap * 2;
                    ParamSpec *g = (ParamSpec *)realloc(params, nc * sizeof(ParamSpec));
                    if (!g) { ast_expr_free(def_expr); goto def_fail; }
                    params = g; pcap = nc;
                }
                params[pcount].name = eb_strdup(pn->lexeme);
                params[pcount].default_expr = def_expr;
                pcount++;
                if (cur(p)->kind == TOK_COMMA) {
                    adv(p);
                    if (cur(p)->kind == TOK_RPAREN) break;
                    continue;
                }
                break;
            }
        }
        if (!expect(p, TOK_RPAREN, "')'")) goto def_fail;
        Stmt **body = NULL;
        size_t body_count = 0;
        if (!parse_suite(p, &body, &body_count)) goto def_fail;

        Stmt *s = ast_stmt_new(STMT_DEF, t->line);
        s->as.def_stmt.name = eb_strdup(name->lexeme);
        s->as.def_stmt.params = params;
        s->as.def_stmt.param_count = pcount;
        s->as.def_stmt.body = body;
        s->as.def_stmt.body_count = body_count;
        stmt_vec_push(out_vec, out_count, out_cap, s);
        return true;

    def_fail:
        for (size_t i = 0; i < pcount; i++) {
            free(params[i].name);
            ast_expr_free(params[i].default_expr);
        }
        free(params);
        return false;
    }
    if (t->kind == TOK_CLASS) {
        adv(p);
        if (cur(p)->kind != TOK_IDENT) {
            p_error(p, cur(p)->line, "SyntaxError: Expected class name after '%s'", "class");
            return false;
        }
        const Token *name = adv(p);
        /* Allow optional empty parens class Foo(): */
        if (cur(p)->kind == TOK_LPAREN) {
            adv(p);
            if (!expect(p, TOK_RPAREN, "')'")) return false;
        }
        Stmt **body = NULL;
        size_t body_count = 0;
        if (!parse_suite(p, &body, &body_count)) return false;
        Stmt *s = ast_stmt_new(STMT_CLASS, t->line);
        s->as.class_stmt.name = eb_strdup(name->lexeme);
        s->as.class_stmt.body = body;
        s->as.class_stmt.body_count = body_count;
        stmt_vec_push(out_vec, out_count, out_cap, s);
        return true;
    }
    if (t->kind == TOK_TRY) {
        adv(p);
        Stmt *s = ast_stmt_new(STMT_TRY, t->line);
        if (!parse_suite(p, &s->as.try_stmt.try_body, &s->as.try_stmt.try_count)) {
            ast_stmt_free(s);
            return false;
        }
        skip_newlines(p);
        if (cur(p)->kind == TOK_EXCEPT) {
            s->as.try_stmt.has_except = true;
            adv(p);
            if (cur(p)->kind == TOK_IDENT) {
                const Token *et = adv(p);
                s->as.try_stmt.exc_type = eb_strdup(et->lexeme);
                if (cur(p)->kind == TOK_AS) {
                    adv(p);
                    if (cur(p)->kind != TOK_IDENT) {
                        p_error(p, cur(p)->line, "SyntaxError: Expected exception variable after '%s'", "as");
                        ast_stmt_free(s);
                        return false;
                    }
                    s->as.try_stmt.exc_var = eb_strdup(adv(p)->lexeme);
                }
            }
            if (!parse_suite(p, &s->as.try_stmt.except_body, &s->as.try_stmt.except_count)) {
                ast_stmt_free(s);
                return false;
            }
            skip_newlines(p);
        }
        if (cur(p)->kind == TOK_FINALLY) {
            adv(p);
            if (!parse_suite(p, &s->as.try_stmt.finally_body, &s->as.try_stmt.finally_count)) {
                ast_stmt_free(s);
                return false;
            }
        }
        if (!s->as.try_stmt.has_except && s->as.try_stmt.finally_count == 0) {
            p_error(p, t->line, "SyntaxError: 'try' requires '%s' or 'finally'", "except");
            ast_stmt_free(s);
            return false;
        }
        stmt_vec_push(out_vec, out_count, out_cap, s);
        return true;
    }

    /* Expression, assignment, augmented assignment, or multi-assignment */
    Expr *lhs = parse_expr(p);
    if (!lhs) return false;

    if (cur(p)->kind == TOK_COMMA) {
        /* Multi-assignment: a, b = 1, 2 */
        Expr **targets = NULL;
        size_t tcount = 0, tcap = 0;
        expr_vec_push(&targets, &tcount, &tcap, lhs);
        while (cur(p)->kind == TOK_COMMA) {
            adv(p);
            Expr *next_t = parse_expr(p);
            if (!next_t) {
                for (size_t i = 0; i < tcount; i++) ast_expr_free(targets[i]);
                free(targets);
                return false;
            }
            expr_vec_push(&targets, &tcount, &tcap, next_t);
        }
        if (!expect(p, TOK_EQ, "'='")) {
            for (size_t i = 0; i < tcount; i++) ast_expr_free(targets[i]);
            free(targets);
            return false;
        }
        Expr **vals = NULL;
        size_t vcount = 0, vcap = 0;
        for (;;) {
            Expr *v = parse_expr(p);
            if (!v) {
                for (size_t i = 0; i < tcount; i++) ast_expr_free(targets[i]);
                free(targets);
                for (size_t i = 0; i < vcount; i++) ast_expr_free(vals[i]);
                free(vals);
                return false;
            }
            expr_vec_push(&vals, &vcount, &vcap, v);
            if (cur(p)->kind == TOK_COMMA) { adv(p); continue; }
            break;
        }
        Stmt *s = ast_stmt_new(STMT_MULTI_ASSIGN, t->line);
        s->as.multi_assign.targets = targets;
        s->as.multi_assign.target_count = tcount;
        s->as.multi_assign.values = vals;
        s->as.multi_assign.value_count = vcount;
        stmt_vec_push(out_vec, out_count, out_cap, s);
        return true;
    }

    if (cur(p)->kind == TOK_EQ) {
        adv(p);
        Expr *rhs = parse_expr(p);
        if (!rhs) { ast_expr_free(lhs); return false; }
        Stmt *s = ast_stmt_new(STMT_ASSIGN, t->line);
        s->as.assign.target = lhs;
        s->as.assign.value = rhs;
        stmt_vec_push(out_vec, out_count, out_cap, s);
        return true;
    }

    if (cur(p)->kind == TOK_PLUSEQ || cur(p)->kind == TOK_MINUSEQ ||
        cur(p)->kind == TOK_STAREQ || cur(p)->kind == TOK_SLASHEQ) {
        const Token *op = adv(p);
        Expr *rhs = parse_expr(p);
        if (!rhs) { ast_expr_free(lhs); return false; }
        Stmt *s = ast_stmt_new(STMT_AUG_ASSIGN, t->line);
        s->as.aug_assign.target = lhs;
        s->as.aug_assign.op = eb_strndup(op->lexeme, 1);
        s->as.aug_assign.value = rhs;
        stmt_vec_push(out_vec, out_count, out_cap, s);
        return true;
    }

    Stmt *s = ast_stmt_new(STMT_EXPR, t->line);
    s->as.expr = lhs;
    stmt_vec_push(out_vec, out_count, out_cap, s);
    return true;
}

bool parser_parse(const TokenList *tokens, Program *out, char *err_buf, size_t err_size, int *err_line) {
    out->items = NULL;
    out->count = 0;
    size_t cap = 0;

    Parser p;
    p.tokens = tokens;
    p.pos = 0;
    p.err_buf = err_buf;
    p.err_size = err_size;
    p.err_line = err_line;
    p.has_error = false;

    skip_newlines(&p);
    while (cur(&p)->kind != TOK_EOF) {
        if (!parse_stmt(&p, &out->items, &out->count, &cap)) {
            ast_program_free(out);
            return false;
        }
        skip_newlines(&p);
    }
    return true;
}

bool parser_parse_expr_str(const char *expr_src, Expr **out, char *err_buf, size_t err_size, int *err_line) {
    TokenList tokens;
    if (!lexer_tokenize(expr_src, &tokens, err_buf, err_size, err_line)) {
        return false;
    }
    Parser p;
    p.tokens = &tokens;
    p.pos = 0;
    p.err_buf = err_buf;
    p.err_size = err_size;
    p.err_line = err_line;
    p.has_error = false;

    Expr *e = parse_expr(&p);
    token_list_free(&tokens);
    if (!e || p.has_error) {
        ast_expr_free(e);
        return false;
    }
    *out = e;
    return true;
}

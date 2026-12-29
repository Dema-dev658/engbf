#include "engbf.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define MAX_INDENT_DEPTH 128

typedef struct {
    const char *src;
    size_t len;
    size_t pos;
    int line;
    int col;
    int indent_stack[MAX_INDENT_DEPTH];
    int indent_top;
    int paren_depth;
} LexState;

static char lex_peek(const LexState *st) {
    return (st->pos < st->len) ? st->src[st->pos] : '\0';
}

static char lex_peek_n(const LexState *st, size_t n) {
    return (st->pos + n < st->len) ? st->src[st->pos + n] : '\0';
}

static char lex_advance(LexState *st) {
    char ch = st->src[st->pos++];
    if (ch == '\n') {
        st->line++;
        st->col = 1;
    } else {
        st->col++;
    }
    return ch;
}

static bool tok_push(TokenList *list, TokenKind kind, const char *s, size_t len, int line, int col, char *err_buf, size_t err_size, int *err_line) {
    if (list->count == list->cap) {
        size_t new_cap = list->cap == 0 ? 64 : list->cap * 2;
        Token *grown = (Token *)realloc(list->items, new_cap * sizeof(Token));
        if (!grown) {
            snprintf(err_buf, err_size, "MemoryError: Out of memory while lexing");
            *err_line = line;
            return false;
        }
        list->items = grown;
        list->cap = new_cap;
    }
    Token *t = &list->items[list->count++];
    t->kind = kind;
    t->lexeme = eb_strndup(s ? s : "", len);
    t->len = len;
    t->line = line;
    t->col = col;
    return true;
}

static TokenKind lookup_keyword(const char *s, size_t n) {
    switch (n) {
        case 2:
            if (memcmp(s, "if", 2) == 0) return TOK_IF;
            if (memcmp(s, "in", 2) == 0) return TOK_IN;
            if (memcmp(s, "or", 2) == 0) return TOK_OR;
            if (memcmp(s, "as", 2) == 0) return TOK_AS;
            break;
        case 3:
            if (memcmp(s, "for", 3) == 0) return TOK_FOR;
            if (memcmp(s, "def", 3) == 0) return TOK_DEF;
            if (memcmp(s, "try", 3) == 0) return TOK_TRY;
            if (memcmp(s, "and", 3) == 0) return TOK_AND;
            if (memcmp(s, "not", 3) == 0) return TOK_NOT;
            break;
        case 4:
            if (memcmp(s, "elif", 4) == 0) return TOK_ELIF;
            if (memcmp(s, "else", 4) == 0) return TOK_ELSE;
            if (memcmp(s, "pass", 4) == 0) return TOK_PASS;
            if (memcmp(s, "from", 4) == 0) return TOK_FROM;
            if (memcmp(s, "True", 4) == 0) return TOK_TRUE;
            if (memcmp(s, "None", 4) == 0) return TOK_NONE;
            break;
        case 5:
            if (memcmp(s, "while", 5) == 0) return TOK_WHILE;
            if (memcmp(s, "break", 5) == 0) return TOK_BREAK;
            if (memcmp(s, "class", 5) == 0) return TOK_CLASS;
            if (memcmp(s, "raise", 5) == 0) return TOK_RAISE;
            if (memcmp(s, "False", 5) == 0) return TOK_FALSE;
            break;
        case 6:
            if (memcmp(s, "return", 6) == 0) return TOK_RETURN;
            if (memcmp(s, "except", 6) == 0) return TOK_EXCEPT;
            if (memcmp(s, "import", 6) == 0) return TOK_IMPORT;
            break;
        case 7:
            if (memcmp(s, "finally", 7) == 0) return TOK_FINALLY;
            break;
        case 8:
            if (memcmp(s, "continue", 8) == 0) return TOK_CONTINUE;
            break;
        default:
            break;
    }
    return TOK_IDENT;
}

const char *token_kind_name(TokenKind kind) {
    switch (kind) {
        case TOK_IF: return "if";
        case TOK_ELIF: return "elif";
        case TOK_ELSE: return "else";
        case TOK_WHILE: return "while";
        case TOK_FOR: return "for";
        case TOK_IN: return "in";
        case TOK_BREAK: return "break";
        case TOK_CONTINUE: return "continue";
        case TOK_PASS: return "pass";
        case TOK_DEF: return "def";
        case TOK_RETURN: return "return";
        case TOK_CLASS: return "class";
        case TOK_TRY: return "try";
        case TOK_EXCEPT: return "except";
        case TOK_FINALLY: return "finally";
        case TOK_AS: return "as";
        case TOK_RAISE: return "raise";
        case TOK_IMPORT: return "import";
        case TOK_FROM: return "from";
        case TOK_TRUE: return "True";
        case TOK_FALSE: return "False";
        case TOK_NONE: return "None";
        case TOK_AND: return "and";
        case TOK_OR: return "or";
        case TOK_NOT: return "not";
        case TOK_IDENT: return "identifier";
        case TOK_INT: return "int";
        case TOK_FLOAT: return "float";
        case TOK_STR: return "string";
        case TOK_FSTR: return "f-string";
        case TOK_PLUS: return "+";
        case TOK_MINUS: return "-";
        case TOK_STAR: return "*";
        case TOK_SLASH: return "/";
        case TOK_DSLASH: return "//";
        case TOK_PERCENT: return "%";
        case TOK_DSTAR: return "**";
        case TOK_EQ: return "=";
        case TOK_PLUSEQ: return "+=";
        case TOK_MINUSEQ: return "-=";
        case TOK_STAREQ: return "*=";
        case TOK_SLASHEQ: return "/=";
        case TOK_EQEQ: return "==";
        case TOK_NEQ: return "!=";
        case TOK_LT: return "<";
        case TOK_LTE: return "<=";
        case TOK_GT: return ">";
        case TOK_GTE: return ">=";
        case TOK_LPAREN: return "(";
        case TOK_RPAREN: return ")";
        case TOK_LBRACKET: return "[";
        case TOK_RBRACKET: return "]";
        case TOK_LBRACE: return "{";
        case TOK_RBRACE: return "}";
        case TOK_COMMA: return ",";
        case TOK_COLON: return ":";
        case TOK_DOT: return ".";
        case TOK_SEMICOLON: return ";";
        case TOK_NEWLINE: return "newline";
        case TOK_INDENT: return "INDENT";
        case TOK_DEDENT: return "DEDENT";
        case TOK_EOF: return "EOF";
    }
    return "unknown";
}

void token_list_free(TokenList *list) {
    if (!list) return;
    for (size_t i = 0; i < list->count; i++) {
        free(list->items[i].lexeme);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0;
    list->cap = 0;
}

static bool lex_string(LexState *st, bool is_fstr, TokenList *out, char *err_buf, size_t err_size, int *err_line) {
    int start_line = st->line;
    int start_col = st->col;
    char quote = lex_advance(st);
    bool triple = false;
    if (lex_peek(st) == quote && lex_peek_n(st, 1) == quote) {
        triple = true;
        lex_advance(st);
        lex_advance(st);
    }

    StrBuf sb;
    sb_init(&sb);

    while (st->pos < st->len) {
        char ch = lex_peek(st);
        if (triple) {
            if (ch == quote && lex_peek_n(st, 1) == quote && lex_peek_n(st, 2) == quote) {
                lex_advance(st); lex_advance(st); lex_advance(st);
                bool ok = tok_push(out, is_fstr ? TOK_FSTR : TOK_STR, sb.data ? sb.data : "", sb.len,
                                   start_line, start_col, err_buf, err_size, err_line);
                sb_free(&sb);
                return ok;
            }
        } else {
            if (ch == quote) {
                lex_advance(st);
                bool ok = tok_push(out, is_fstr ? TOK_FSTR : TOK_STR, sb.data ? sb.data : "", sb.len,
                                   start_line, start_col, err_buf, err_size, err_line);
                sb_free(&sb);
                return ok;
            }
            if (ch == '\n') {
                sb_free(&sb);
                snprintf(err_buf, err_size, "SyntaxError: Unterminated string literal");
                *err_line = start_line;
                return false;
            }
        }

        if (ch == '\\') {
            lex_advance(st);
            if (st->pos >= st->len) {
                sb_free(&sb);
                snprintf(err_buf, err_size, "SyntaxError: Unterminated escape sequence");
                *err_line = st->line;
                return false;
            }
            char next = lex_advance(st);
            switch (next) {
                case 'n': sb_append_char(&sb, '\n'); break;
                case 't': sb_append_char(&sb, '\t'); break;
                case 'r': sb_append_char(&sb, '\r'); break;
                case '\\': sb_append_char(&sb, '\\'); break;
                case '"': sb_append_char(&sb, '"'); break;
                case '\'': sb_append_char(&sb, '\''); break;
                case '0': sb_append_char(&sb, '\0'); break;
                default:
                    sb_append_char(&sb, '\\');
                    sb_append_char(&sb, next);
                    break;
            }
        } else {
            sb_append_char(&sb, lex_advance(st));
        }
    }

    sb_free(&sb);
    snprintf(err_buf, err_size, "SyntaxError: Unterminated string literal");
    *err_line = start_line;
    return false;
}

static bool handle_indent(LexState *st, TokenList *out, char *err_buf, size_t err_size, int *err_line) {
    int line = st->line;
    int col = st->col;
    int width = 0;

    while (st->pos < st->len) {
        char ch = lex_peek(st);
        if (ch == ' ') {
            width++;
            lex_advance(st);
        } else if (ch == '\t') {
            width += 4;
            lex_advance(st);
        } else {
            break;
        }
    }

    char next = lex_peek(st);
    if (next == '\n' || next == '\r' || next == '#' || next == '\0') {
        if (next == '\r') lex_advance(st);
        return true;
    }

    int cur = st->indent_stack[st->indent_top];
    if (width > cur) {
        if (st->indent_top + 1 >= MAX_INDENT_DEPTH) {
            snprintf(err_buf, err_size, "IndentationError: Maximum indentation depth exceeded");
            *err_line = line;
            return false;
        }
        st->indent_stack[++st->indent_top] = width;
        return tok_push(out, TOK_INDENT, "", 0, line, col, err_buf, err_size, err_line);
    }

    while (width < st->indent_stack[st->indent_top]) {
        st->indent_top--;
        if (!tok_push(out, TOK_DEDENT, "", 0, line, col, err_buf, err_size, err_line)) {
            return false;
        }
    }

    if (width != st->indent_stack[st->indent_top]) {
        snprintf(err_buf, err_size, "IndentationError: unindent does not match any outer indentation level");
        *err_line = line;
        return false;
    }
    return true;
}

bool lexer_tokenize(const char *source, TokenList *out, char *err_buf, size_t err_size, int *err_line) {
    out->items = NULL;
    out->count = 0;
    out->cap = 0;

    LexState st;
    memset(&st, 0, sizeof(st));
    st.src = source;
    st.len = strlen(source);
    st.line = 1;
    st.col = 1;

    bool at_line_start = true;

    while (st.pos < st.len) {
        if (at_line_start && st.paren_depth == 0) {
            if (!handle_indent(&st, out, err_buf, err_size, err_line)) {
                token_list_free(out);
                return false;
            }
            at_line_start = false;
            if (st.pos >= st.len) break;
        }

        char ch = lex_peek(&st);

        if (ch == ' ' || ch == '\t' || ch == '\r') {
            lex_advance(&st);
            continue;
        }

        if (ch == '#') {
            while (st.pos < st.len && lex_peek(&st) != '\n') lex_advance(&st);
            continue;
        }

        if (ch == '\n') {
            int line = st.line, col = st.col;
            lex_advance(&st);
            if (st.paren_depth == 0) {
                if (out->count > 0 &&
                    out->items[out->count - 1].kind != TOK_NEWLINE &&
                    out->items[out->count - 1].kind != TOK_INDENT &&
                    out->items[out->count - 1].kind != TOK_DEDENT) {
                    if (!tok_push(out, TOK_NEWLINE, "\\n", 2, line, col, err_buf, err_size, err_line)) {
                        token_list_free(out);
                        return false;
                    }
                }
                at_line_start = true;
            }
            continue;
        }

        /* f-string: f"..." or f'...' */
        if ((ch == 'f' || ch == 'F') && (lex_peek_n(&st, 1) == '"' || lex_peek_n(&st, 1) == '\'')) {
            lex_advance(&st); /* consume 'f' */
            if (!lex_string(&st, true, out, err_buf, err_size, err_line)) {
                token_list_free(out);
                return false;
            }
            continue;
        }

        if (ch == '"' || ch == '\'') {
            if (!lex_string(&st, false, out, err_buf, err_size, err_line)) {
                token_list_free(out);
                return false;
            }
            continue;
        }

        /* Numbers */
        if (isdigit((unsigned char)ch) || (ch == '.' && isdigit((unsigned char)lex_peek_n(&st, 1)))) {
            int line = st.line, col = st.col;
            size_t start = st.pos;
            bool is_float = false;
            while (isdigit((unsigned char)lex_peek(&st))) lex_advance(&st);
            if (lex_peek(&st) == '.' && isdigit((unsigned char)lex_peek_n(&st, 1))) {
                is_float = true;
                lex_advance(&st);
                while (isdigit((unsigned char)lex_peek(&st))) lex_advance(&st);
            } else if (lex_peek(&st) == '.' && lex_peek_n(&st, 1) != '.') {
                is_float = true;
                lex_advance(&st);
            }
            if (lex_peek(&st) == 'e' || lex_peek(&st) == 'E') {
                is_float = true;
                lex_advance(&st);
                if (lex_peek(&st) == '+' || lex_peek(&st) == '-') lex_advance(&st);
                while (isdigit((unsigned char)lex_peek(&st))) lex_advance(&st);
            }
            if (!tok_push(out, is_float ? TOK_FLOAT : TOK_INT, &st.src[start], st.pos - start,
                          line, col, err_buf, err_size, err_line)) {
                token_list_free(out);
                return false;
            }
            continue;
        }

        /* Identifiers / keywords */
        if (isalpha((unsigned char)ch) || ch == '_') {
            int line = st.line, col = st.col;
            size_t start = st.pos;
            while (isalnum((unsigned char)lex_peek(&st)) || lex_peek(&st) == '_') lex_advance(&st);
            size_t len = st.pos - start;
            TokenKind kw = lookup_keyword(&st.src[start], len);
            if (!tok_push(out, kw, &st.src[start], len, line, col, err_buf, err_size, err_line)) {
                token_list_free(out);
                return false;
            }
            continue;
        }

        /* Multi-character operators */
        int line = st.line, col = st.col;
        char next = lex_peek_n(&st, 1);
        TokenKind kind = TOK_EOF;
        size_t adv = 0;

        if (ch == '/' && next == '/') { kind = TOK_DSLASH; adv = 2; }
        else if (ch == '*' && next == '*') { kind = TOK_DSTAR; adv = 2; }
        else if (ch == '+' && next == '=') { kind = TOK_PLUSEQ; adv = 2; }
        else if (ch == '-' && next == '=') { kind = TOK_MINUSEQ; adv = 2; }
        else if (ch == '*' && next == '=') { kind = TOK_STAREQ; adv = 2; }
        else if (ch == '/' && next == '=') { kind = TOK_SLASHEQ; adv = 2; }
        else if (ch == '=' && next == '=') { kind = TOK_EQEQ; adv = 2; }
        else if (ch == '!' && next == '=') { kind = TOK_NEQ; adv = 2; }
        else if (ch == '<' && next == '=') { kind = TOK_LTE; adv = 2; }
        else if (ch == '>' && next == '=') { kind = TOK_GTE; adv = 2; }
        else {
            adv = 1;
            switch (ch) {
                case '+': kind = TOK_PLUS; break;
                case '-': kind = TOK_MINUS; break;
                case '*': kind = TOK_STAR; break;
                case '/': kind = TOK_SLASH; break;
                case '%': kind = TOK_PERCENT; break;
                case '=': kind = TOK_EQ; break;
                case '<': kind = TOK_LT; break;
                case '>': kind = TOK_GT; break;
                case '(': kind = TOK_LPAREN; st.paren_depth++; break;
                case ')': kind = TOK_RPAREN; if (st.paren_depth > 0) st.paren_depth--; break;
                case '[': kind = TOK_LBRACKET; st.paren_depth++; break;
                case ']': kind = TOK_RBRACKET; if (st.paren_depth > 0) st.paren_depth--; break;
                case '{': kind = TOK_LBRACE; st.paren_depth++; break;
                case '}': kind = TOK_RBRACE; if (st.paren_depth > 0) st.paren_depth--; break;
                case ',': kind = TOK_COMMA; break;
                case ':': kind = TOK_COLON; break;
                case '.': kind = TOK_DOT; break;
                case ';': kind = TOK_SEMICOLON; break;
                default:
                    snprintf(err_buf, err_size, "SyntaxError: Unexpected character '%c'", ch);
                    *err_line = line;
                    token_list_free(out);
                    return false;
            }
        }

        const char *start = &st.src[st.pos];
        for (size_t k = 0; k < adv; k++) lex_advance(&st);
        if (!tok_push(out, kind, start, adv, line, col, err_buf, err_size, err_line)) {
            token_list_free(out);
            return false;
        }
    }

    if (out->count > 0 &&
        out->items[out->count - 1].kind != TOK_NEWLINE &&
        out->items[out->count - 1].kind != TOK_DEDENT &&
        st.indent_top > 0) {
        if (!tok_push(out, TOK_NEWLINE, "\\n", 2, st.line, st.col, err_buf, err_size, err_line)) {
            token_list_free(out);
            return false;
        }
    }
    while (st.indent_top > 0) {
        st.indent_top--;
        if (!tok_push(out, TOK_DEDENT, "", 0, st.line, st.col, err_buf, err_size, err_line)) {
            token_list_free(out);
            return false;
        }
    }

    if (!tok_push(out, TOK_EOF, "", 0, st.line, st.col, err_buf, err_size, err_line)) {
        token_list_free(out);
        return false;
    }
    return true;
}

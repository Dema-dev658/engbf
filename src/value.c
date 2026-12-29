#include "engbf.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <process.h>
#else
#include <sys/wait.h>
#endif

/* -------------------------------------------------------------------------
 * Portable helpers
 * ------------------------------------------------------------------------- */

char *eb_strdup(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s);
    char *copy = (char *)malloc(n + 1);
    if (!copy) return NULL;
    memcpy(copy, s, n + 1);
    return copy;
}

char *eb_strndup(const char *s, size_t n) {
    char *copy = (char *)malloc(n + 1);
    if (!copy) return NULL;
    if (n > 0) memcpy(copy, s, n);
    copy[n] = '\0';
    return copy;
}

int eb_strcasecmp(const char *a, const char *b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++;
        b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

char *eb_read_file_all(const char *path, size_t *out_len) {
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

int eb_normalize_exit_code(int status) {
#ifdef _WIN32
    return status;
#else
    if (status == -1) return -1;
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return status;
#endif
}

char *eb_json_escape(const char *src) {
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

char *eb_shell_quote_arg(const char *src) {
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
 * Dynamic String Buffer
 * ------------------------------------------------------------------------- */

void sb_init(StrBuf *sb) {
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

void sb_free(StrBuf *sb) {
    free(sb->data);
    sb->data = NULL;
    sb->len = 0;
    sb->cap = 0;
}

bool sb_reserve(StrBuf *sb, size_t extra) {
    if (sb->len + extra + 1 <= sb->cap) return true;
    size_t new_cap = sb->cap == 0 ? 64 : sb->cap;
    while (new_cap < sb->len + extra + 1) new_cap *= 2;
    char *grown = (char *)realloc(sb->data, new_cap);
    if (!grown) return false;
    sb->data = grown;
    sb->cap = new_cap;
    return true;
}

bool sb_append_char(StrBuf *sb, char c) {
    if (!sb_reserve(sb, 1)) return false;
    sb->data[sb->len++] = c;
    sb->data[sb->len] = '\0';
    return true;
}

bool sb_append_mem(StrBuf *sb, const char *s, size_t n) {
    if (!sb_reserve(sb, n)) return false;
    if (n > 0) memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
    return true;
}

bool sb_append_str(StrBuf *sb, const char *s) {
    if (!s) return true;
    return sb_append_mem(sb, s, strlen(s));
}

bool sb_appendf(StrBuf *sb, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int needed = vsnprintf(NULL, 0, fmt, args);
    va_end(args);
    if (needed < 0) return false;
    if (!sb_reserve(sb, (size_t)needed)) return false;
    va_start(args, fmt);
    vsnprintf(sb->data + sb->len, (size_t)needed + 1, fmt, args);
    va_end(args);
    sb->len += (size_t)needed;
    return true;
}

/* -------------------------------------------------------------------------
 * Values
 * ------------------------------------------------------------------------- */

static Val *val_alloc(ValKind kind) {
    Val *v = (Val *)calloc(1, sizeof(Val));
    if (!v) return NULL;
    v->kind = kind;
    v->refcount = 1;
    return v;
}

Val *val_none(void) { return val_alloc(VAL_NONE); }

Val *val_bool(bool b) {
    Val *v = val_alloc(VAL_BOOL);
    if (v) v->as.b = b;
    return v;
}

Val *val_int(long long i) {
    Val *v = val_alloc(VAL_INT);
    if (v) v->as.i = i;
    return v;
}

Val *val_float(double f) {
    Val *v = val_alloc(VAL_FLOAT);
    if (v) v->as.f = f;
    return v;
}

Val *val_str_len(const char *s, size_t len) {
    Val *v = val_alloc(VAL_STR);
    if (!v) return NULL;
    v->as.s.data = eb_strndup(s ? s : "", len);
    v->as.s.len = len;
    if (!v->as.s.data) {
        free(v);
        return NULL;
    }
    return v;
}

Val *val_str(const char *s) {
    const char *src = s ? s : "";
    return val_str_len(src, strlen(src));
}

Val *val_str_take(char *owned, size_t len) {
    Val *v = val_alloc(VAL_STR);
    if (!v) {
        free(owned);
        return NULL;
    }
    v->as.s.data = owned;
    v->as.s.len = len;
    return v;
}

static EbList *list_raw_new(void) {
    EbList *l = (EbList *)calloc(1, sizeof(EbList));
    if (l) l->refcount = 1;
    return l;
}

static void list_raw_free(EbList *l) {
    if (!l) return;
    for (size_t i = 0; i < l->count; i++) val_release(l->items[i]);
    free(l->items);
    free(l);
}

static EbDict *dict_raw_new(void) {
    EbDict *d = (EbDict *)calloc(1, sizeof(EbDict));
    if (d) d->refcount = 1;
    return d;
}

static void dict_raw_free(EbDict *d) {
    if (!d) return;
    for (size_t i = 0; i < d->count; i++) {
        free(d->entries[i].key);
        val_release(d->entries[i].val);
    }
    free(d->entries);
    free(d);
}

Val *val_list_new(void) {
    Val *v = val_alloc(VAL_LIST);
    if (!v) return NULL;
    v->as.list = list_raw_new();
    if (!v->as.list) { free(v); return NULL; }
    return v;
}

Val *val_dict_new(void) {
    Val *v = val_alloc(VAL_DICT);
    if (!v) return NULL;
    v->as.dict = dict_raw_new();
    if (!v->as.dict) { free(v); return NULL; }
    return v;
}

Val *val_func_new(const char *name, ParamSpec *params, size_t param_count,
                  Stmt **body, size_t body_count, Env *closure) {
    Val *v = val_alloc(VAL_FUNC);
    if (!v) return NULL;
    EbFunc *fn = (EbFunc *)calloc(1, sizeof(EbFunc));
    if (!fn) { free(v); return NULL; }
    fn->refcount = 1;
    fn->name = eb_strdup(name ? name : "<lambda>");
    fn->params = params;
    fn->param_count = param_count;
    fn->body = body;
    fn->body_count = body_count;
    fn->closure = closure; /* non-owning to avoid global env ref cycles */
    v->as.fn = fn;
    return v;
}

Val *val_native_new(const char *name, NativeFn fn) {
    Val *v = val_alloc(VAL_NATIVE_FN);
    if (!v) return NULL;
    v->as.native_fn.name = eb_strdup(name);
    v->as.native_fn.fn = fn;
    return v;
}

Val *val_class_new(const char *name) {
    Val *v = val_alloc(VAL_CLASS);
    if (!v) return NULL;
    EbClass *k = (EbClass *)calloc(1, sizeof(EbClass));
    if (!k) { free(v); return NULL; }
    k->refcount = 1;
    k->name = eb_strdup(name);
    k->methods = dict_raw_new();
    v->as.klass = k;
    return v;
}

static void class_raw_release(EbClass *k) {
    if (!k) return;
    k->refcount--;
    if (k->refcount <= 0) {
        free(k->name);
        dict_raw_free(k->methods);
        free(k);
    }
}

Val *val_instance_new(EbClass *klass) {
    Val *v = val_alloc(VAL_INSTANCE);
    if (!v) return NULL;
    EbInstance *inst = (EbInstance *)calloc(1, sizeof(EbInstance));
    if (!inst) { free(v); return NULL; }
    inst->refcount = 1;
    klass->refcount++;
    inst->klass = klass;
    inst->attrs = dict_raw_new();
    v->as.inst = inst;
    return v;
}

Val *val_bound_method_new(Val *self, Val *fn) {
    Val *v = val_alloc(VAL_BOUND_METHOD);
    if (!v) return NULL;
    v->as.bound.self = val_retain(self);
    v->as.bound.fn = val_retain(fn);
    return v;
}

Val *val_file_new(FILE *fp, const char *path, const char *mode) {
    Val *v = val_alloc(VAL_FILE);
    if (!v) return NULL;
    v->as.file.fp = fp;
    v->as.file.path = eb_strdup(path);
    v->as.file.mode = eb_strdup(mode);
    v->as.file.closed = false;
    return v;
}

Val *val_module_new(const char *name) {
    Val *v = val_alloc(VAL_MODULE);
    if (!v) return NULL;
    EbModule *m = (EbModule *)calloc(1, sizeof(EbModule));
    if (!m) { free(v); return NULL; }
    m->refcount = 1;
    m->name = eb_strdup(name);
    m->exports = dict_raw_new();
    v->as.mod = m;
    return v;
}

Val *val_retain(Val *v) {
    if (v) v->refcount++;
    return v;
}

void val_release(Val *v) {
    if (!v) return;
    v->refcount--;
    if (v->refcount > 0) return;

    switch (v->kind) {
        case VAL_NONE:
        case VAL_BOOL:
        case VAL_INT:
        case VAL_FLOAT:
            break;
        case VAL_STR:
            free(v->as.s.data);
            break;
        case VAL_LIST:
            v->as.list->refcount--;
            if (v->as.list->refcount <= 0) list_raw_free(v->as.list);
            break;
        case VAL_DICT:
            v->as.dict->refcount--;
            if (v->as.dict->refcount <= 0) dict_raw_free(v->as.dict);
            break;
        case VAL_FUNC:
            v->as.fn->refcount--;
            if (v->as.fn->refcount <= 0) {
                free(v->as.fn->name);
                free(v->as.fn);
            }
            break;
        case VAL_NATIVE_FN:
            free(v->as.native_fn.name);
            break;
        case VAL_CLASS:
            class_raw_release(v->as.klass);
            break;
        case VAL_INSTANCE:
            v->as.inst->refcount--;
            if (v->as.inst->refcount <= 0) {
                class_raw_release(v->as.inst->klass);
                dict_raw_free(v->as.inst->attrs);
                free(v->as.inst);
            }
            break;
        case VAL_BOUND_METHOD:
            val_release(v->as.bound.self);
            val_release(v->as.bound.fn);
            break;
        case VAL_FILE:
            if (!v->as.file.closed && v->as.file.fp) {
                fclose(v->as.file.fp);
            }
            free(v->as.file.path);
            free(v->as.file.mode);
            break;
        case VAL_MODULE:
            v->as.mod->refcount--;
            if (v->as.mod->refcount <= 0) {
                free(v->as.mod->name);
                dict_raw_free(v->as.mod->exports);
                free(v->as.mod);
            }
            break;
    }
    free(v);
}

bool val_is_truthy(const Val *v) {
    if (!v) return false;
    switch (v->kind) {
        case VAL_NONE: return false;
        case VAL_BOOL: return v->as.b;
        case VAL_INT: return v->as.i != 0;
        case VAL_FLOAT: return v->as.f != 0.0;
        case VAL_STR: return v->as.s.len > 0;
        case VAL_LIST: return v->as.list->count > 0;
        case VAL_DICT: return v->as.dict->count > 0;
        default: return true;
    }
}

bool val_equals(const Val *a, const Val *b) {
    if (!a || !b) return a == b;
    if (a->kind == VAL_NONE && b->kind == VAL_NONE) return true;
    if (a->kind == VAL_BOOL && b->kind == VAL_BOOL) return a->as.b == b->as.b;
    if ((a->kind == VAL_INT || a->kind == VAL_FLOAT) &&
        (b->kind == VAL_INT || b->kind == VAL_FLOAT)) {
        double da = (a->kind == VAL_INT) ? (double)a->as.i : a->as.f;
        double db = (b->kind == VAL_INT) ? (double)b->as.i : b->as.f;
        return da == db;
    }
    if (a->kind == VAL_STR && b->kind == VAL_STR) {
        return a->as.s.len == b->as.s.len &&
               memcmp(a->as.s.data, b->as.s.data, a->as.s.len) == 0;
    }
    if (a->kind == VAL_LIST && b->kind == VAL_LIST) {
        if (a->as.list->count != b->as.list->count) return false;
        for (size_t i = 0; i < a->as.list->count; i++) {
            if (!val_equals(a->as.list->items[i], b->as.list->items[i])) return false;
        }
        return true;
    }
    if (a->kind == VAL_DICT && b->kind == VAL_DICT) {
        if (a->as.dict->count != b->as.dict->count) return false;
        for (size_t i = 0; i < a->as.dict->count; i++) {
            Val *bv = dict_get(b->as.dict, a->as.dict->entries[i].key);
            if (!bv || !val_equals(a->as.dict->entries[i].val, bv)) return false;
        }
        return true;
    }
    if (a->kind == VAL_INSTANCE && b->kind == VAL_INSTANCE) {
        return a->as.inst == b->as.inst;
    }
    if (a->kind == VAL_CLASS && b->kind == VAL_CLASS) {
        return a->as.klass == b->as.klass;
    }
    return false;
}

const char *val_type_name(const Val *v) {
    if (!v) return "NoneType";
    switch (v->kind) {
        case VAL_NONE: return "NoneType";
        case VAL_BOOL: return "bool";
        case VAL_INT: return "int";
        case VAL_FLOAT: return "float";
        case VAL_STR: return "str";
        case VAL_LIST: return "list";
        case VAL_DICT: return "dict";
        case VAL_FUNC:
        case VAL_NATIVE_FN:
        case VAL_BOUND_METHOD:
            return "function";
        case VAL_CLASS: return "type";
        case VAL_INSTANCE: return v->as.inst->klass->name;
        case VAL_FILE: return "file";
        case VAL_MODULE: return "module";
    }
    return "unknown";
}

static void sb_append_val_repr(StrBuf *sb, const Val *v, bool quote_str) {
    if (!v || v->kind == VAL_NONE) {
        sb_append_str(sb, "None");
        return;
    }
    switch (v->kind) {
        case VAL_NONE: sb_append_str(sb, "None"); break;
        case VAL_BOOL: sb_append_str(sb, v->as.b ? "True" : "False"); break;
        case VAL_INT: sb_appendf(sb, "%lld", v->as.i); break;
        case VAL_FLOAT: sb_appendf(sb, "%.12g", v->as.f); break;
        case VAL_STR:
            if (quote_str) {
                sb_append_char(sb, '\'');
                sb_append_mem(sb, v->as.s.data, v->as.s.len);
                sb_append_char(sb, '\'');
            } else {
                sb_append_mem(sb, v->as.s.data, v->as.s.len);
            }
            break;
        case VAL_LIST:
            sb_append_char(sb, '[');
            for (size_t i = 0; i < v->as.list->count; i++) {
                if (i > 0) sb_append_str(sb, ", ");
                sb_append_val_repr(sb, v->as.list->items[i], true);
            }
            sb_append_char(sb, ']');
            break;
        case VAL_DICT:
            sb_append_char(sb, '{');
            for (size_t i = 0; i < v->as.dict->count; i++) {
                if (i > 0) sb_append_str(sb, ", ");
                sb_append_char(sb, '\'');
                sb_append_str(sb, v->as.dict->entries[i].key);
                sb_append_str(sb, "': ");
                sb_append_val_repr(sb, v->as.dict->entries[i].val, true);
            }
            sb_append_char(sb, '}');
            break;
        case VAL_FUNC:
            sb_appendf(sb, "<function %s>", v->as.fn->name);
            break;
        case VAL_NATIVE_FN:
            sb_appendf(sb, "<built-in function %s>", v->as.native_fn.name);
            break;
        case VAL_BOUND_METHOD:
            sb_append_str(sb, "<bound method>");
            break;
        case VAL_CLASS:
            sb_appendf(sb, "<class '%s'>", v->as.klass->name);
            break;
        case VAL_INSTANCE:
            sb_appendf(sb, "<%s object>", v->as.inst->klass->name);
            break;
        case VAL_FILE:
            sb_appendf(sb, "<file '%s' mode='%s'>", v->as.file.path, v->as.file.mode);
            break;
        case VAL_MODULE:
            sb_appendf(sb, "<module '%s'>", v->as.mod->name);
            break;
    }
}

char *val_to_str(const Val *v) {
    StrBuf sb;
    sb_init(&sb);
    sb_append_val_repr(&sb, v, false);
    return sb.data ? sb.data : eb_strdup("");
}

char *val_to_repr(const Val *v) {
    StrBuf sb;
    sb_init(&sb);
    sb_append_val_repr(&sb, v, true);
    return sb.data ? sb.data : eb_strdup("");
}

/* -------------------------------------------------------------------------
 * List & Dict operations
 * ------------------------------------------------------------------------- */

void list_push(EbList *l, Val *v) {
    if (l->count == l->cap) {
        size_t new_cap = l->cap == 0 ? 8 : l->cap * 2;
        Val **grown = (Val **)realloc(l->items, new_cap * sizeof(Val *));
        if (!grown) return;
        l->items = grown;
        l->cap = new_cap;
    }
    l->items[l->count++] = val_retain(v);
}

Val *list_pop(EbList *l, long long index, bool has_index, bool *ok) {
    if (l->count == 0) {
        *ok = false;
        return NULL;
    }
    long long idx = has_index ? index : (long long)l->count - 1;
    if (idx < 0) idx += (long long)l->count;
    if (idx < 0 || idx >= (long long)l->count) {
        *ok = false;
        return NULL;
    }
    Val *item = l->items[idx];
    for (size_t i = (size_t)idx; i + 1 < l->count; i++) {
        l->items[i] = l->items[i + 1];
    }
    l->count--;
    *ok = true;
    return item; /* transfers ownership */
}

int val_compare(const Val *a, const Val *b, bool *ok) {
    *ok = true;
    if ((a->kind == VAL_INT || a->kind == VAL_FLOAT) &&
        (b->kind == VAL_INT || b->kind == VAL_FLOAT)) {
        double da = (a->kind == VAL_INT) ? (double)a->as.i : a->as.f;
        double db = (b->kind == VAL_INT) ? (double)b->as.i : b->as.f;
        return (da < db) ? -1 : (da > db ? 1 : 0);
    }
    if (a->kind == VAL_STR && b->kind == VAL_STR) {
        return strcmp(a->as.s.data, b->as.s.data);
    }
    *ok = false;
    return 0;
}

bool dict_set(EbDict *d, const char *key, Val *v) {
    for (size_t i = 0; i < d->count; i++) {
        if (strcmp(d->entries[i].key, key) == 0) {
            Val *old = d->entries[i].val;
            d->entries[i].val = val_retain(v);
            val_release(old);
            return true;
        }
    }
    if (d->count == d->cap) {
        size_t new_cap = d->cap == 0 ? 8 : d->cap * 2;
        DictEntry *grown = (DictEntry *)realloc(d->entries, new_cap * sizeof(DictEntry));
        if (!grown) return false;
        d->entries = grown;
        d->cap = new_cap;
    }
    d->entries[d->count].key = eb_strdup(key);
    d->entries[d->count].val = val_retain(v);
    d->count++;
    return true;
}

Val *dict_get(const EbDict *d, const char *key) {
    if (!d || !key) return NULL;
    for (size_t i = 0; i < d->count; i++) {
        if (strcmp(d->entries[i].key, key) == 0) {
            return d->entries[i].val;
        }
    }
    return NULL;
}

bool dict_has(const EbDict *d, const char *key) {
    return dict_get(d, key) != NULL;
}

bool dict_delete(EbDict *d, const char *key) {
    for (size_t i = 0; i < d->count; i++) {
        if (strcmp(d->entries[i].key, key) == 0) {
            free(d->entries[i].key);
            val_release(d->entries[i].val);
            for (size_t j = i; j + 1 < d->count; j++) {
                d->entries[j] = d->entries[j + 1];
            }
            d->count--;
            return true;
        }
    }
    return false;
}

/* -------------------------------------------------------------------------
 * Environments
 * ------------------------------------------------------------------------- */

Env *env_new(Env *parent) {
    Env *e = (Env *)calloc(1, sizeof(Env));
    if (!e) return NULL;
    e->refcount = 1;
    e->parent = parent ? env_retain(parent) : NULL;
    e->vars = dict_raw_new();
    return e;
}

Env *env_retain(Env *e) {
    if (e) e->refcount++;
    return e;
}

void env_release(Env *e) {
    if (!e) return;
    e->refcount--;
    if (e->refcount > 0) return;
    dict_raw_free(e->vars);
    env_release(e->parent);
    free(e);
}

bool env_define(Env *e, const char *name, Val *v) {
    return dict_set(e->vars, name, v);
}

bool env_assign(Env *e, const char *name, Val *v) {
    /* Python semantics: assign directly in current frame */
    return dict_set(e->vars, name, v);
}

Val *env_get(Env *e, const char *name) {
    Env *cur = e;
    while (cur) {
        Val *v = dict_get(cur->vars, name);
        if (v) return v;
        cur = cur->parent;
    }
    return NULL;
}

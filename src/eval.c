#include "engbf.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

/* -------------------------------------------------------------------------
 * VM Lifecycle & Exceptions
 * ------------------------------------------------------------------------- */

bool vm_init(VmState *vm) {
    memset(vm, 0, sizeof(*vm));
    vm->tape = (unsigned char *)calloc(TAPE_SIZE, 1);
    if (!vm->tape) {
        fprintf(stderr, "MemoryError: Out of memory allocating tape\n");
        return false;
    }
    vm->ptr = 0;
    vm->globals = env_new(NULL);
    Val *mod_holder = val_dict_new();
    vm->modules = mod_holder->as.dict;
    vm->modules->refcount++;
    val_release(mod_holder);
    strcpy(vm->current_dir, ".");
    stdlib_register(vm);
    return true;
}

void vm_free(VmState *vm) {
    if (!vm) return;
    val_release(vm->return_val);
    vm->return_val = NULL;
    env_release(vm->globals);
    vm->globals = NULL;
    if (vm->modules) {
        for (size_t i = 0; i < vm->modules->count; i++) {
            free(vm->modules->entries[i].key);
            val_release(vm->modules->entries[i].val);
        }
        free(vm->modules->entries);
        free(vm->modules);
        vm->modules = NULL;
    }
    for (size_t i = 0; i < vm->kept_count; i++) {
        free(vm->kept_progs[i].name);
        ast_program_free(vm->kept_progs[i].prog);
        free(vm->kept_progs[i].prog);
    }
    free(vm->kept_progs);
    vm->kept_progs = NULL;
    vm->kept_count = 0;
    free(vm->tape);
    vm->tape = NULL;
}

void vm_set_script_dir(VmState *vm, const char *script_path) {
    if (!script_path) {
        strcpy(vm->current_dir, ".");
        return;
    }
    const char *s1 = strrchr(script_path, '/');
    const char *s2 = strrchr(script_path, '\\');
    const char *sep = s1 > s2 ? s1 : s2;
    if (!sep) {
        strcpy(vm->current_dir, ".");
        return;
    }
    size_t len = (size_t)(sep - script_path);
    if (len == 0) {
        strcpy(vm->current_dir, "/");
        return;
    }
    if (len >= sizeof(vm->current_dir)) len = sizeof(vm->current_dir) - 1;
    memcpy(vm->current_dir, script_path, len);
    vm->current_dir[len] = '\0';
}

void vm_keep_program(VmState *vm, const char *name, Program *prog) {
    if (vm->kept_count == vm->kept_cap) {
        size_t nc = vm->kept_cap == 0 ? 8 : vm->kept_cap * 2;
        KeptProgram *g = (KeptProgram *)realloc(vm->kept_progs, nc * sizeof(KeptProgram));
        if (!g) return;
        vm->kept_progs = g;
        vm->kept_cap = nc;
    }
    Program *copy = (Program *)malloc(sizeof(Program));
    if (!copy) return;
    *copy = *prog;
    prog->items = NULL;
    prog->count = 0;
    vm->kept_progs[vm->kept_count].name = eb_strdup(name ? name : "<chunk>");
    vm->kept_progs[vm->kept_count].prog = copy;
    vm->kept_count++;
}

void vm_raise(VmState *vm, const char *exc_type, int line, const char *fmt, ...) {
    vm->flow = FLOW_EXCEPTION;
    snprintf(vm->exc_type, sizeof(vm->exc_type), "%s", exc_type ? exc_type : "Exception");
    vm->exc_line = line;
    va_list args;
    va_start(args, fmt);
    vsnprintf(vm->exc_msg, sizeof(vm->exc_msg), fmt, args);
    va_end(args);
}

void vm_clear_exception(VmState *vm) {
    if (vm->flow == FLOW_EXCEPTION) vm->flow = FLOW_NONE;
    vm->exc_type[0] = '\0';
    vm->exc_msg[0] = '\0';
    vm->exc_line = 0;
}

static void print_exception(const VmState *vm) {
    if (vm->exc_line > 0) {
        fprintf(stderr, "%s [line %d]: %s\n",
                vm->exc_type[0] ? vm->exc_type : "Exception",
                vm->exc_line, vm->exc_msg);
    } else {
        fprintf(stderr, "%s: %s\n",
                vm->exc_type[0] ? vm->exc_type : "Exception",
                vm->exc_msg);
    }
}

/* -------------------------------------------------------------------------
 * Helpers for string/list/dict/file methods
 * ------------------------------------------------------------------------- */

static int qsort_cmp_ok = 1;
static int qsort_val_cmp(const void *pa, const void *pb) {
    const Val *a = *(const Val *const *)pa;
    const Val *b = *(const Val *const *)pb;
    bool ok = true;
    int r = val_compare(a, b, &ok);
    if (!ok) {
        qsort_cmp_ok = 0;
        return 0;
    }
    return r;
}

static Val *call_str_method(VmState *vm, Val *self, const char *method, Val **args, size_t argc, int line) {
    const char *s = self->as.s.data;
    size_t len = self->as.s.len;

    if (strcmp(method, "upper") == 0) {
        char *buf = eb_strndup(s, len);
        for (size_t i = 0; i < len; i++) buf[i] = (char)toupper((unsigned char)buf[i]);
        return val_str_take(buf, len);
    }
    if (strcmp(method, "lower") == 0) {
        char *buf = eb_strndup(s, len);
        for (size_t i = 0; i < len; i++) buf[i] = (char)tolower((unsigned char)buf[i]);
        return val_str_take(buf, len);
    }
    if (strcmp(method, "strip") == 0) {
        size_t a = 0, b = len;
        while (a < b && isspace((unsigned char)s[a])) a++;
        while (b > a && isspace((unsigned char)s[b - 1])) b--;
        return val_str_len(s + a, b - a);
    }
    if (strcmp(method, "startswith") == 0) {
        if (argc != 1 || args[0]->kind != VAL_STR) {
            vm_raise(vm, "TypeError", line, "str.startswith() expects 1 str argument");
            return NULL;
        }
        size_t pl = args[0]->as.s.len;
        return val_bool(len >= pl && memcmp(s, args[0]->as.s.data, pl) == 0);
    }
    if (strcmp(method, "endswith") == 0) {
        if (argc != 1 || args[0]->kind != VAL_STR) {
            vm_raise(vm, "TypeError", line, "str.endswith() expects 1 str argument");
            return NULL;
        }
        size_t pl = args[0]->as.s.len;
        return val_bool(len >= pl && memcmp(s + len - pl, args[0]->as.s.data, pl) == 0);
    }
    if (strcmp(method, "split") == 0) {
        Val *res = val_list_new();
        if (argc == 0) {
            size_t i = 0;
            while (i < len) {
                while (i < len && isspace((unsigned char)s[i])) i++;
                if (i >= len) break;
                size_t st = i;
                while (i < len && !isspace((unsigned char)s[i])) i++;
                Val *part = val_str_len(s + st, i - st);
                list_push(res->as.list, part);
                val_release(part);
            }
            return res;
        }
        if (argc != 1 || args[0]->kind != VAL_STR || args[0]->as.s.len == 0) {
            val_release(res);
            vm_raise(vm, "ValueError", line, "str.split() expects a non-empty separator string");
            return NULL;
        }
        const char *sep = args[0]->as.s.data;
        size_t slen = args[0]->as.s.len;
        const char *cur = s;
        const char *found;
        while ((found = strstr(cur, sep)) != NULL) {
            Val *part = val_str_len(cur, (size_t)(found - cur));
            list_push(res->as.list, part);
            val_release(part);
            cur = found + slen;
        }
        Val *tail = val_str(cur);
        list_push(res->as.list, tail);
        val_release(tail);
        return res;
    }
    if (strcmp(method, "replace") == 0) {
        if (argc != 2 || args[0]->kind != VAL_STR || args[1]->kind != VAL_STR) {
            vm_raise(vm, "TypeError", line, "str.replace() expects 2 str arguments");
            return NULL;
        }
        const char *old_s = args[0]->as.s.data;
        size_t old_l = args[0]->as.s.len;
        const char *new_s = args[1]->as.s.data;
        size_t new_l = args[1]->as.s.len;
        if (old_l == 0) return val_str_len(s, len);
        StrBuf sb; sb_init(&sb);
        const char *cur = s;
        const char *found;
        while ((found = strstr(cur, old_s)) != NULL) {
            sb_append_mem(&sb, cur, (size_t)(found - cur));
            sb_append_mem(&sb, new_s, new_l);
            cur = found + old_l;
        }
        sb_append_str(&sb, cur);
        size_t out_l = sb.len;
        char *out_d = sb.data ? sb.data : eb_strdup("");
        return val_str_take(out_d, out_l);
    }
    if (strcmp(method, "join") == 0) {
        if (argc != 1 || args[0]->kind != VAL_LIST) {
            vm_raise(vm, "TypeError", line, "str.join() expects a list argument");
            return NULL;
        }
        StrBuf sb; sb_init(&sb);
        EbList *l = args[0]->as.list;
        for (size_t i = 0; i < l->count; i++) {
            if (i > 0) sb_append_mem(&sb, s, len);
            if (l->items[i]->kind != VAL_STR) {
                sb_free(&sb);
                vm_raise(vm, "TypeError", line, "str.join() list elements must be strings");
                return NULL;
            }
            sb_append_mem(&sb, l->items[i]->as.s.data, l->items[i]->as.s.len);
        }
        size_t out_l = sb.len;
        char *out_d = sb.data ? sb.data : eb_strdup("");
        return val_str_take(out_d, out_l);
    }
    if (strcmp(method, "find") == 0) {
        if (argc != 1 || args[0]->kind != VAL_STR) {
            vm_raise(vm, "TypeError", line, "str.find() expects 1 str argument");
            return NULL;
        }
        const char *found = strstr(s, args[0]->as.s.data);
        return val_int(found ? (long long)(found - s) : -1);
    }

    vm_raise(vm, "AttributeError", line, "'str' object has no attribute '%s'", method);
    return NULL;
}

static Val *call_list_method(VmState *vm, Val *self, const char *method, Val **args, size_t argc, int line) {
    EbList *l = self->as.list;
    if (strcmp(method, "append") == 0) {
        if (argc != 1) { vm_raise(vm, "TypeError", line, "list.append() expects 1 argument"); return NULL; }
        list_push(l, args[0]);
        return val_none();
    }
    if (strcmp(method, "pop") == 0) {
        bool ok = false;
        long long idx = -1;
        bool has_idx = false;
        if (argc == 1) {
            if (args[0]->kind != VAL_INT) { vm_raise(vm, "TypeError", line, "list.pop() index must be int"); return NULL; }
            idx = args[0]->as.i;
            has_idx = true;
        } else if (argc > 1) {
            vm_raise(vm, "TypeError", line, "list.pop() expects at most 1 argument");
            return NULL;
        }
        Val *item = list_pop(l, idx, has_idx, &ok);
        if (!ok) {
            vm_raise(vm, "IndexError", line, "pop from empty list or index out of range");
            return NULL;
        }
        return item;
    }
    if (strcmp(method, "sort") == 0) {
        if (l->count > 1) {
            qsort_cmp_ok = 1;
            qsort(l->items, l->count, sizeof(Val *), qsort_val_cmp);
            if (!qsort_cmp_ok) {
                vm_raise(vm, "TypeError", line, "Cannot compare incompatible elements in list.sort()");
                return NULL;
            }
        }
        return val_none();
    }
    if (strcmp(method, "reverse") == 0) {
        for (size_t i = 0; i < l->count / 2; i++) {
            Val *tmp = l->items[i];
            l->items[i] = l->items[l->count - 1 - i];
            l->items[l->count - 1 - i] = tmp;
        }
        return val_none();
    }
    if (strcmp(method, "clear") == 0) {
        for (size_t i = 0; i < l->count; i++) val_release(l->items[i]);
        l->count = 0;
        return val_none();
    }

    vm_raise(vm, "AttributeError", line, "'list' object has no attribute '%s'", method);
    return NULL;
}

static Val *call_dict_method(VmState *vm, Val *self, const char *method, Val **args, size_t argc, int line) {
    EbDict *d = self->as.dict;
    if (strcmp(method, "keys") == 0) {
        Val *res = val_list_new();
        for (size_t i = 0; i < d->count; i++) {
            Val *k = val_str(d->entries[i].key);
            list_push(res->as.list, k);
            val_release(k);
        }
        return res;
    }
    if (strcmp(method, "values") == 0) {
        Val *res = val_list_new();
        for (size_t i = 0; i < d->count; i++) {
            list_push(res->as.list, d->entries[i].val);
        }
        return res;
    }
    if (strcmp(method, "items") == 0) {
        Val *res = val_list_new();
        for (size_t i = 0; i < d->count; i++) {
            Val *pair = val_list_new();
            Val *k = val_str(d->entries[i].key);
            list_push(pair->as.list, k);
            list_push(pair->as.list, d->entries[i].val);
            val_release(k);
            list_push(res->as.list, pair);
            val_release(pair);
        }
        return res;
    }
    if (strcmp(method, "get") == 0) {
        if (argc < 1 || argc > 2) { vm_raise(vm, "TypeError", line, "dict.get() expects 1 or 2 arguments"); return NULL; }
        char *ks = val_to_str(args[0]);
        Val *found = dict_get(d, ks);
        free(ks);
        if (found) return val_retain(found);
        return (argc == 2) ? val_retain(args[1]) : val_none();
    }
    if (strcmp(method, "pop") == 0) {
        if (argc < 1 || argc > 2) { vm_raise(vm, "TypeError", line, "dict.pop() expects 1 or 2 arguments"); return NULL; }
        char *ks = val_to_str(args[0]);
        Val *found = dict_get(d, ks);
        if (found) {
            Val *ret = val_retain(found);
            dict_delete(d, ks);
            free(ks);
            return ret;
        }
        free(ks);
        if (argc == 2) return val_retain(args[1]);
        vm_raise(vm, "KeyError", line, "Key not found in dict.pop()");
        return NULL;
    }

    vm_raise(vm, "AttributeError", line, "'dict' object has no attribute '%s'", method);
    return NULL;
}

static Val *call_file_method(VmState *vm, Val *self, const char *method, Val **args, size_t argc, int line) {
    if (strcmp(method, "read") == 0) {
        if (self->as.file.closed || !self->as.file.fp) {
            vm_raise(vm, "ValueError", line, "I/O operation on closed file");
            return NULL;
        }
        fseek(self->as.file.fp, 0, SEEK_END);
        long sz = ftell(self->as.file.fp);
        fseek(self->as.file.fp, 0, SEEK_SET);
        if (sz < 0) sz = 0;
        char *buf = (char *)malloc((size_t)sz + 1);
        size_t n = fread(buf, 1, (size_t)sz, self->as.file.fp);
        buf[n] = '\0';
        return val_str_take(buf, n);
    }
    if (strcmp(method, "write") == 0) {
        if (self->as.file.closed || !self->as.file.fp) {
            vm_raise(vm, "ValueError", line, "I/O operation on closed file");
            return NULL;
        }
        if (argc != 1) { vm_raise(vm, "TypeError", line, "file.write() expects 1 argument"); return NULL; }
        char *s = val_to_str(args[0]);
        size_t len = strlen(s);
        size_t w = fwrite(s, 1, len, self->as.file.fp);
        fflush(self->as.file.fp);
        free(s);
        return val_int((long long)w);
    }
    if (strcmp(method, "close") == 0) {
        if (!self->as.file.closed && self->as.file.fp) {
            fclose(self->as.file.fp);
            self->as.file.fp = NULL;
            self->as.file.closed = true;
        }
        return val_none();
    }

    vm_raise(vm, "AttributeError", line, "'file' object has no attribute '%s'", method);
    return NULL;
}

/* -------------------------------------------------------------------------
 * Calling functions / classes / bound methods
 * ------------------------------------------------------------------------- */

static Val *call_user_func(VmState *vm, EbFunc *fn, Val **args, size_t argc, int line) {
    if (vm->call_depth >= MAX_RECURSION_DEPTH) {
        vm_raise(vm, "RecursionError", line, "Maximum recursion depth exceeded in '%s'", fn->name);
        return NULL;
    }
    if (argc > fn->param_count) {
        vm_raise(vm, "TypeError", line, "%s() takes at most %zu arguments (%zu given)",
                 fn->name, fn->param_count, argc);
        return NULL;
    }

    Env *frame = env_new(fn->closure ? fn->closure : vm->globals);
    for (size_t i = 0; i < fn->param_count; i++) {
        Val *pv = NULL;
        if (i < argc) {
            pv = val_retain(args[i]);
        } else if (fn->params[i].default_expr) {
            pv = vm_eval_expr(vm, fn->params[i].default_expr, frame);
            if (!pv) {
                env_release(frame);
                return NULL;
            }
        } else {
            env_release(frame);
            vm_raise(vm, "TypeError", line, "%s() missing required argument '%s'",
                     fn->name, fn->params[i].name);
            return NULL;
        }
        env_define(frame, fn->params[i].name, pv);
        val_release(pv);
    }

    vm->call_depth++;
    vm_exec_stmts(vm, fn->body, fn->body_count, frame);
    vm->call_depth--;
    env_release(frame);

    if (vm->flow == FLOW_EXCEPTION) {
        return NULL;
    }
    if (vm->flow == FLOW_RETURN) {
        vm->flow = FLOW_NONE;
        Val *ret = vm->return_val ? vm->return_val : val_none();
        vm->return_val = NULL;
        return ret;
    }
    return val_none();
}

Val *vm_call_value(VmState *vm, Val *callee, Val **args, size_t argc, int line) {
    if (!callee) {
        vm_raise(vm, "TypeError", line, "None is not callable");
        return NULL;
    }
    if (callee->kind == VAL_NATIVE_FN) {
        return callee->as.native_fn.fn(vm, args, argc, line);
    }
    if (callee->kind == VAL_FUNC) {
        return call_user_func(vm, callee->as.fn, args, argc, line);
    }
    if (callee->kind == VAL_BOUND_METHOD) {
        Val **full_args = (Val **)malloc((argc + 1) * sizeof(Val *));
        full_args[0] = callee->as.bound.self;
        for (size_t i = 0; i < argc; i++) full_args[i + 1] = args[i];
        Val *res = vm_call_value(vm, callee->as.bound.fn, full_args, argc + 1, line);
        free(full_args);
        return res;
    }
    if (callee->kind == VAL_CLASS) {
        Val *inst = val_instance_new(callee->as.klass);
        Val *init = dict_get(callee->as.klass->methods, "__init__");
        if (init && init->kind == VAL_FUNC) {
            Val **full_args = (Val **)malloc((argc + 1) * sizeof(Val *));
            full_args[0] = inst;
            for (size_t i = 0; i < argc; i++) full_args[i + 1] = args[i];
            Val *r = call_user_func(vm, init->as.fn, full_args, argc + 1, line);
            free(full_args);
            if (!r) {
                val_release(inst);
                return NULL;
            }
            val_release(r);
        }
        return inst;
    }
    vm_raise(vm, "TypeError", line, "'%s' object is not callable", val_type_name(callee));
    return NULL;
}

/* -------------------------------------------------------------------------
 * f-string Evaluation
 * ------------------------------------------------------------------------- */

static Val *eval_fstring(VmState *vm, const char *raw, size_t len, Env *env, int line) {
    StrBuf sb;
    sb_init(&sb);
    size_t i = 0;

    while (i < len) {
        if (raw[i] == '{') {
            if (i + 1 < len && raw[i + 1] == '{') {
                sb_append_char(&sb, '{');
                i += 2;
                continue;
            }
            i++;
            size_t start = i;
            int depth = 1;
            while (i < len && depth > 0) {
                if (raw[i] == '{') depth++;
                else if (raw[i] == '}') depth--;
                if (depth > 0) i++;
            }
            if (depth != 0) {
                sb_free(&sb);
                vm_raise(vm, "SyntaxError", line, "f-string: expecting '}'");
                return NULL;
            }
            char *expr_src = eb_strndup(raw + start, i - start);
            i++; /* skip '}' */

            Expr *sub_expr = NULL;
            char err_buf[256];
            int err_line = line;
            if (!parser_parse_expr_str(expr_src, &sub_expr, err_buf, sizeof(err_buf), &err_line)) {
                free(expr_src);
                sb_free(&sb);
                vm_raise(vm, "SyntaxError", line, "%s", err_buf);
                return NULL;
            }
            free(expr_src);

            Val *val = vm_eval_expr(vm, sub_expr, env);
            ast_expr_free(sub_expr);
            if (!val) {
                sb_free(&sb);
                return NULL;
            }
            char *s = val_to_str(val);
            sb_append_str(&sb, s);
            free(s);
            val_release(val);
        } else if (raw[i] == '}' && i + 1 < len && raw[i + 1] == '}') {
            sb_append_char(&sb, '}');
            i += 2;
        } else {
            sb_append_char(&sb, raw[i++]);
        }
    }

    size_t out_len = sb.len;
    char *out = sb.data ? sb.data : eb_strdup("");
    return val_str_take(out, out_len);
}

/* -------------------------------------------------------------------------
 * Expression Evaluator
 * ------------------------------------------------------------------------- */

static Val *eval_binary(VmState *vm, const char *op, Val *l, Val *r, int line) {
    if (strcmp(op, "==") == 0) return val_bool(val_equals(l, r));
    if (strcmp(op, "!=") == 0) return val_bool(!val_equals(l, r));

    if (strcmp(op, "in") == 0 || strcmp(op, "not in") == 0) {
        bool found = false;
        if (r->kind == VAL_STR && l->kind == VAL_STR) {
            found = (strstr(r->as.s.data, l->as.s.data) != NULL);
        } else if (r->kind == VAL_LIST) {
            for (size_t i = 0; i < r->as.list->count; i++) {
                if (val_equals(l, r->as.list->items[i])) { found = true; break; }
            }
        } else if (r->kind == VAL_DICT) {
            char *ks = val_to_str(l);
            found = dict_has(r->as.dict, ks);
            free(ks);
        } else {
            vm_raise(vm, "TypeError", line, "argument of type '%s' is not iterable", val_type_name(r));
            return NULL;
        }
        return val_bool(strcmp(op, "in") == 0 ? found : !found);
    }

    if (strcmp(op, "+") == 0) {
        if (l->kind == VAL_INT && r->kind == VAL_INT) return val_int(l->as.i + r->as.i);
        if ((l->kind == VAL_INT || l->kind == VAL_FLOAT) && (r->kind == VAL_INT || r->kind == VAL_FLOAT)) {
            double a = l->kind == VAL_INT ? (double)l->as.i : l->as.f;
            double b = r->kind == VAL_INT ? (double)r->as.i : r->as.f;
            return val_float(a + b);
        }
        if (l->kind == VAL_STR && r->kind == VAL_STR) {
            size_t total = l->as.s.len + r->as.s.len;
            char *buf = (char *)malloc(total + 1);
            memcpy(buf, l->as.s.data, l->as.s.len);
            memcpy(buf + l->as.s.len, r->as.s.data, r->as.s.len);
            buf[total] = '\0';
            return val_str_take(buf, total);
        }
        if (l->kind == VAL_LIST && r->kind == VAL_LIST) {
            Val *nl = val_list_new();
            for (size_t i = 0; i < l->as.list->count; i++) list_push(nl->as.list, l->as.list->items[i]);
            for (size_t i = 0; i < r->as.list->count; i++) list_push(nl->as.list, r->as.list->items[i]);
            return nl;
        }
        vm_raise(vm, "TypeError", line, "Unsupported operand types for +: '%s' and '%s'",
                 val_type_name(l), val_type_name(r));
        return NULL;
    }

    if (strcmp(op, "*") == 0) {
        if (l->kind == VAL_STR && r->kind == VAL_INT) {
            long long n = r->as.i > 0 ? r->as.i : 0;
            StrBuf sb; sb_init(&sb);
            for (long long i = 0; i < n; i++) sb_append_mem(&sb, l->as.s.data, l->as.s.len);
            size_t ol = sb.len;
            return val_str_take(sb.data ? sb.data : eb_strdup(""), ol);
        }
        if (l->kind == VAL_INT && r->kind == VAL_STR) {
            long long n = l->as.i > 0 ? l->as.i : 0;
            StrBuf sb; sb_init(&sb);
            for (long long i = 0; i < n; i++) sb_append_mem(&sb, r->as.s.data, r->as.s.len);
            size_t ol = sb.len;
            return val_str_take(sb.data ? sb.data : eb_strdup(""), ol);
        }
    }

    if ((l->kind == VAL_INT || l->kind == VAL_FLOAT) && (r->kind == VAL_INT || r->kind == VAL_FLOAT)) {
        double a = l->kind == VAL_INT ? (double)l->as.i : l->as.f;
        double b = r->kind == VAL_INT ? (double)r->as.i : r->as.f;
        bool both_int = (l->kind == VAL_INT && r->kind == VAL_INT);

        if (strcmp(op, "-") == 0) return both_int ? val_int(l->as.i - r->as.i) : val_float(a - b);
        if (strcmp(op, "*") == 0) return both_int ? val_int(l->as.i * r->as.i) : val_float(a * b);
        if (strcmp(op, "/") == 0) {
            if (b == 0.0) { vm_raise(vm, "ZeroDivisionError", line, "division by zero"); return NULL; }
            return val_float(a / b);
        }
        if (strcmp(op, "//") == 0) {
            if (b == 0.0) { vm_raise(vm, "ZeroDivisionError", line, "integer division by zero"); return NULL; }
            return val_int((long long)floor(a / b));
        }
        if (strcmp(op, "%") == 0) {
            if (b == 0.0) { vm_raise(vm, "ZeroDivisionError", line, "modulo by zero"); return NULL; }
            if (both_int) return val_int(l->as.i % r->as.i);
            return val_float(fmod(a, b));
        }
        if (strcmp(op, "**") == 0) {
            double res = pow(a, b);
            if (both_int && r->as.i >= 0) return val_int((long long)llround(res));
            return val_float(res);
        }
        if (strcmp(op, "<") == 0) return val_bool(a < b);
        if (strcmp(op, "<=") == 0) return val_bool(a <= b);
        if (strcmp(op, ">") == 0) return val_bool(a > b);
        if (strcmp(op, ">=") == 0) return val_bool(a >= b);
    }

    if (l->kind == VAL_STR && r->kind == VAL_STR) {
        int c = strcmp(l->as.s.data, r->as.s.data);
        if (strcmp(op, "<") == 0) return val_bool(c < 0);
        if (strcmp(op, "<=") == 0) return val_bool(c <= 0);
        if (strcmp(op, ">") == 0) return val_bool(c > 0);
        if (strcmp(op, ">=") == 0) return val_bool(c >= 0);
    }

    vm_raise(vm, "TypeError", line, "Unsupported operand types for '%s': '%s' and '%s'",
             op, val_type_name(l), val_type_name(r));
    return NULL;
}

Val *vm_eval_expr(VmState *vm, Expr *expr, Env *env) {
    if (!expr || vm->flow == FLOW_EXCEPTION) return NULL;

    switch (expr->kind) {
        case EXPR_NONE: return val_none();
        case EXPR_BOOL: return val_bool(expr->as.b);
        case EXPR_INT: return val_int(expr->as.i);
        case EXPR_FLOAT: return val_float(expr->as.f);
        case EXPR_STR: return val_str_len(expr->as.s.data, expr->as.s.len);
        case EXPR_FSTR: return eval_fstring(vm, expr->as.s.data, expr->as.s.len, env, expr->line);

        case EXPR_IDENT: {
            Val *v = env_get(env, expr->as.ident);
            if (!v) {
                vm_raise(vm, "NameError", expr->line, "name '%s' is not defined", expr->as.ident);
                return NULL;
            }
            return val_retain(v);
        }

        case EXPR_LIST: {
            Val *list = val_list_new();
            for (size_t i = 0; i < expr->as.list.count; i++) {
                Val *el = vm_eval_expr(vm, expr->as.list.items[i], env);
                if (!el) { val_release(list); return NULL; }
                list_push(list->as.list, el);
                val_release(el);
            }
            return list;
        }

        case EXPR_DICT: {
            Val *dict = val_dict_new();
            for (size_t i = 0; i < expr->as.dict.count; i++) {
                Val *k = vm_eval_expr(vm, expr->as.dict.items[i].key, env);
                if (!k) { val_release(dict); return NULL; }
                Val *v = vm_eval_expr(vm, expr->as.dict.items[i].val, env);
                if (!v) { val_release(k); val_release(dict); return NULL; }
                char *ks = val_to_str(k);
                dict_set(dict->as.dict, ks, v);
                free(ks);
                val_release(k);
                val_release(v);
            }
            return dict;
        }

        case EXPR_UNARY: {
            Val *op = vm_eval_expr(vm, expr->as.unary.operand, env);
            if (!op) return NULL;
            if (strcmp(expr->as.unary.op, "not") == 0) {
                bool res = !val_is_truthy(op);
                val_release(op);
                return val_bool(res);
            }
            if (strcmp(expr->as.unary.op, "-") == 0) {
                if (op->kind == VAL_INT) { long long r = -op->as.i; val_release(op); return val_int(r); }
                if (op->kind == VAL_FLOAT) { double r = -op->as.f; val_release(op); return val_float(r); }
            }
            if (strcmp(expr->as.unary.op, "+") == 0) {
                if (op->kind == VAL_INT || op->kind == VAL_FLOAT) return op;
            }
            vm_raise(vm, "TypeError", expr->line, "bad operand type for unary %s: '%s'",
                     expr->as.unary.op, val_type_name(op));
            val_release(op);
            return NULL;
        }

        case EXPR_BINARY: {
            const char *op = expr->as.binary.op;
            if (strcmp(op, "and") == 0) {
                Val *l = vm_eval_expr(vm, expr->as.binary.left, env);
                if (!l) return NULL;
                if (!val_is_truthy(l)) return l;
                val_release(l);
                return vm_eval_expr(vm, expr->as.binary.right, env);
            }
            if (strcmp(op, "or") == 0) {
                Val *l = vm_eval_expr(vm, expr->as.binary.left, env);
                if (!l) return NULL;
                if (val_is_truthy(l)) return l;
                val_release(l);
                return vm_eval_expr(vm, expr->as.binary.right, env);
            }
            Val *l = vm_eval_expr(vm, expr->as.binary.left, env);
            if (!l) return NULL;
            Val *r = vm_eval_expr(vm, expr->as.binary.right, env);
            if (!r) { val_release(l); return NULL; }
            Val *res = eval_binary(vm, op, l, r, expr->line);
            val_release(l);
            val_release(r);
            return res;
        }

        case EXPR_ATTR: {
            Val *obj = vm_eval_expr(vm, expr->as.attr.target, env);
            if (!obj) return NULL;
            const char *attr = expr->as.attr.attr;
            Val *res = NULL;

            if (obj->kind == VAL_INSTANCE) {
                Val *a = dict_get(obj->as.inst->attrs, attr);
                if (a) { res = val_retain(a); }
                else {
                    Val *m = dict_get(obj->as.inst->klass->methods, attr);
                    if (m) res = val_bound_method_new(obj, m);
                }
            } else if (obj->kind == VAL_MODULE) {
                Val *e = dict_get(obj->as.mod->exports, attr);
                if (e) res = val_retain(e);
            } else if (obj->kind == VAL_DICT) {
                Val *e = dict_get(obj->as.dict, attr);
                if (e) res = val_retain(e);
            }
            if (!res) {
                vm_raise(vm, "AttributeError", expr->line, "'%s' object has no attribute '%s'",
                         val_type_name(obj), attr);
            }
            val_release(obj);
            return res;
        }

        case EXPR_CALL: {
            /* Fast-path for built-in type methods: obj.method(args...) */
            if (expr->as.call.callee->kind == EXPR_ATTR) {
                Expr *ae = expr->as.call.callee;
                Val *obj = vm_eval_expr(vm, ae->as.attr.target, env);
                if (!obj) return NULL;
                const char *method = ae->as.attr.attr;

                Val **args = NULL;
                if (expr->as.call.argc > 0) {
                    args = (Val **)calloc(expr->as.call.argc, sizeof(Val *));
                    for (size_t i = 0; i < expr->as.call.argc; i++) {
                        args[i] = vm_eval_expr(vm, expr->as.call.args[i], env);
                        if (!args[i]) {
                            for (size_t j = 0; j < i; j++) val_release(args[j]);
                            free(args);
                            val_release(obj);
                            return NULL;
                        }
                    }
                }

                Val *res = NULL;
                if (obj->kind == VAL_STR) {
                    res = call_str_method(vm, obj, method, args, expr->as.call.argc, expr->line);
                } else if (obj->kind == VAL_LIST) {
                    res = call_list_method(vm, obj, method, args, expr->as.call.argc, expr->line);
                } else if (obj->kind == VAL_DICT && !dict_get(obj->as.dict, method)) {
                    res = call_dict_method(vm, obj, method, args, expr->as.call.argc, expr->line);
                } else if (obj->kind == VAL_FILE) {
                    res = call_file_method(vm, obj, method, args, expr->as.call.argc, expr->line);
                } else {
                    /* Instance method / module function / callable attr */
                    Val *callable = NULL;
                    if (obj->kind == VAL_INSTANCE) {
                        Val *a = dict_get(obj->as.inst->attrs, method);
                        if (a) callable = val_retain(a);
                        else {
                            Val *m = dict_get(obj->as.inst->klass->methods, method);
                            if (m) callable = val_bound_method_new(obj, m);
                        }
                    } else if (obj->kind == VAL_MODULE) {
                        Val *e = dict_get(obj->as.mod->exports, method);
                        if (e) callable = val_retain(e);
                    } else if (obj->kind == VAL_DICT) {
                        Val *e = dict_get(obj->as.dict, method);
                        if (e) callable = val_retain(e);
                    }
                    if (!callable) {
                        vm_raise(vm, "AttributeError", expr->line, "'%s' object has no attribute '%s'",
                                 val_type_name(obj), method);
                    } else {
                        res = vm_call_value(vm, callable, args, expr->as.call.argc, expr->line);
                        val_release(callable);
                    }
                }

                for (size_t i = 0; i < expr->as.call.argc; i++) val_release(args[i]);
                free(args);
                val_release(obj);
                return res;
            }

            Val *callee = vm_eval_expr(vm, expr->as.call.callee, env);
            if (!callee) return NULL;
            Val **args = NULL;
            if (expr->as.call.argc > 0) {
                args = (Val **)calloc(expr->as.call.argc, sizeof(Val *));
                for (size_t i = 0; i < expr->as.call.argc; i++) {
                    args[i] = vm_eval_expr(vm, expr->as.call.args[i], env);
                    if (!args[i]) {
                        for (size_t j = 0; j < i; j++) val_release(args[j]);
                        free(args);
                        val_release(callee);
                        return NULL;
                    }
                }
            }
            Val *res = vm_call_value(vm, callee, args, expr->as.call.argc, expr->line);
            for (size_t i = 0; i < expr->as.call.argc; i++) val_release(args[i]);
            free(args);
            val_release(callee);
            return res;
        }

        case EXPR_INDEX: {
            Val *target = vm_eval_expr(vm, expr->as.index.target, env);
            if (!target) return NULL;
            Val *idx = vm_eval_expr(vm, expr->as.index.index, env);
            if (!idx) { val_release(target); return NULL; }
            Val *res = NULL;

            if (target->kind == VAL_LIST) {
                if (idx->kind != VAL_INT) {
                    vm_raise(vm, "TypeError", expr->line, "list indices must be integers");
                } else {
                    long long i = idx->as.i;
                    if (i < 0) i += (long long)target->as.list->count;
                    if (i < 0 || i >= (long long)target->as.list->count) {
                        vm_raise(vm, "IndexError", expr->line, "list index out of range");
                    } else {
                        res = val_retain(target->as.list->items[i]);
                    }
                }
            } else if (target->kind == VAL_STR) {
                if (idx->kind != VAL_INT) {
                    vm_raise(vm, "TypeError", expr->line, "string indices must be integers");
                } else {
                    long long i = idx->as.i;
                    if (i < 0) i += (long long)target->as.s.len;
                    if (i < 0 || i >= (long long)target->as.s.len) {
                        vm_raise(vm, "IndexError", expr->line, "string index out of range");
                    } else {
                        res = val_str_len(&target->as.s.data[i], 1);
                    }
                }
            } else if (target->kind == VAL_DICT) {
                char *ks = val_to_str(idx);
                Val *found = dict_get(target->as.dict, ks);
                if (!found) {
                    vm_raise(vm, "KeyError", expr->line, "Key '%s' not found", ks);
                } else {
                    res = val_retain(found);
                }
                free(ks);
            } else {
                vm_raise(vm, "TypeError", expr->line, "'%s' object is not subscriptable", val_type_name(target));
            }
            val_release(target);
            val_release(idx);
            return res;
        }

        case EXPR_SLICE: {
            Val *target = vm_eval_expr(vm, expr->as.slice.target, env);
            if (!target) return NULL;
            long long total = 0;
            if (target->kind == VAL_LIST) total = (long long)target->as.list->count;
            else if (target->kind == VAL_STR) total = (long long)target->as.s.len;
            else {
                vm_raise(vm, "TypeError", expr->line, "'%s' object is not sliceable", val_type_name(target));
                val_release(target);
                return NULL;
            }
            long long start = 0, stop = total;
            if (expr->as.slice.start) {
                Val *sv = vm_eval_expr(vm, expr->as.slice.start, env);
                if (!sv) { val_release(target); return NULL; }
                start = sv->as.i; val_release(sv);
            }
            if (expr->as.slice.stop) {
                Val *ev = vm_eval_expr(vm, expr->as.slice.stop, env);
                if (!ev) { val_release(target); return NULL; }
                stop = ev->as.i; val_release(ev);
            }
            if (start < 0) start += total;
            if (stop < 0) stop += total;
            if (start < 0) start = 0;
            if (stop > total) stop = total;
            if (stop < start) stop = start;

            Val *res = NULL;
            if (target->kind == VAL_LIST) {
                res = val_list_new();
                for (long long i = start; i < stop; i++) {
                    list_push(res->as.list, target->as.list->items[i]);
                }
            } else {
                res = val_str_len(target->as.s.data + start, (size_t)(stop - start));
            }
            val_release(target);
            return res;
        }
    }

    return val_none();
}

/* -------------------------------------------------------------------------
 * Assignment, Imports, Legacy BF Commands, Statements
 * ------------------------------------------------------------------------- */

static bool assign_target(VmState *vm, Expr *target, Val *val, Env *env, int line) {
    if (target->kind == EXPR_IDENT) {
        env_assign(env, target->as.ident, val);
        return true;
    }
    if (target->kind == EXPR_INDEX) {
        Val *obj = vm_eval_expr(vm, target->as.index.target, env);
        if (!obj) return false;
        Val *idx = vm_eval_expr(vm, target->as.index.index, env);
        if (!idx) { val_release(obj); return false; }

        bool ok = false;
        if (obj->kind == VAL_LIST) {
            if (idx->kind != VAL_INT) {
                vm_raise(vm, "TypeError", line, "list indices must be integers");
            } else {
                long long i = idx->as.i;
                if (i < 0) i += (long long)obj->as.list->count;
                if (i < 0 || i >= (long long)obj->as.list->count) {
                    vm_raise(vm, "IndexError", line, "list assignment index out of range");
                } else {
                    Val *old = obj->as.list->items[i];
                    obj->as.list->items[i] = val_retain(val);
                    val_release(old);
                    ok = true;
                }
            }
        } else if (obj->kind == VAL_DICT) {
            char *ks = val_to_str(idx);
            dict_set(obj->as.dict, ks, val);
            free(ks);
            ok = true;
        } else {
            vm_raise(vm, "TypeError", line, "'%s' object does not support item assignment", val_type_name(obj));
        }
        val_release(obj);
        val_release(idx);
        return ok;
    }
    if (target->kind == EXPR_ATTR) {
        Val *obj = vm_eval_expr(vm, target->as.attr.target, env);
        if (!obj) return false;
        bool ok = false;
        if (obj->kind == VAL_INSTANCE) {
            dict_set(obj->as.inst->attrs, target->as.attr.attr, val);
            ok = true;
        } else if (obj->kind == VAL_DICT) {
            dict_set(obj->as.dict, target->as.attr.attr, val);
            ok = true;
        } else {
            vm_raise(vm, "AttributeError", line, "'%s' object attribute '%s' cannot be assigned",
                     val_type_name(obj), target->as.attr.attr);
        }
        val_release(obj);
        return ok;
    }

    vm_raise(vm, "SyntaxError", line, "Cannot assign to expression");
    return false;
}

static bool load_module(VmState *vm, const char *mod_name, const char *sym_name, Env *env, int line) {
    /* Already loaded stdlib or cached module */
    Val *existing = dict_get(vm->modules, mod_name);
    if (!existing) {
        Val *in_glob = env_get(vm->globals, mod_name);
        if (in_glob && in_glob->kind == VAL_MODULE) existing = in_glob;
    }

    if (!existing) {
        char candidates[3][1280];
        snprintf(candidates[0], sizeof(candidates[0]), "%s.eb", mod_name);
        snprintf(candidates[1], sizeof(candidates[1]), "%s/%s.eb", vm->current_dir, mod_name);
        snprintf(candidates[2], sizeof(candidates[2]), "examples/%s.eb", mod_name);

        char *source = NULL;
        const char *found_path = NULL;
        for (int i = 0; i < 3; i++) {
            source = eb_read_file_all(candidates[i], NULL);
            if (source) { found_path = candidates[i]; break; }
        }
        if (!source) {
            vm_raise(vm, "ModuleNotFoundError", line, "No module named '%s'", mod_name);
            return false;
        }

        TokenList tokens;
        char err_buf[256];
        int err_line = line;
        if (!lexer_tokenize(source, &tokens, err_buf, sizeof(err_buf), &err_line)) {
            free(source);
            vm_raise(vm, "SyntaxError", err_line, "In module '%s': %s", mod_name, err_buf);
            return false;
        }
        free(source);

        Program prog;
        if (!parser_parse(&tokens, &prog, err_buf, sizeof(err_buf), &err_line)) {
            token_list_free(&tokens);
            vm_raise(vm, "SyntaxError", err_line, "In module '%s': %s", mod_name, err_buf);
            return false;
        }
        token_list_free(&tokens);

        Env *mod_env = env_new(vm->globals);
        vm_exec_stmts(vm, prog.items, prog.count, mod_env);
        if (vm->flow == FLOW_EXCEPTION) {
            env_release(mod_env);
            ast_program_free(&prog);
            return false;
        }

        Val *mod_val = val_module_new(mod_name);
        for (size_t i = 0; i < mod_env->vars->count; i++) {
            Val *ev = mod_env->vars->entries[i].val;
            if (ev->kind == VAL_FUNC && ev->as.fn->closure == mod_env) {
                ev->as.fn->closure = vm->globals;
            }
            dict_set(mod_val->as.mod->exports, mod_env->vars->entries[i].key, ev);
        }
        env_release(mod_env);
        vm_keep_program(vm, found_path, &prog);
        dict_set(vm->modules, mod_name, mod_val);
        existing = mod_val;
        val_release(mod_val);
    }

    if (sym_name) {
        Val *sym = dict_get(existing->as.mod->exports, sym_name);
        if (!sym) {
            vm_raise(vm, "ImportError", line, "cannot import name '%s' from '%s'", sym_name, mod_name);
            return false;
        }
        env_define(env, sym_name, sym);
    } else {
        env_define(env, mod_name, existing);
    }
    return true;
}

static bool exec_bf_cmd(VmState *vm, Stmt *s, Env *env) {
    switch (s->as.bf.op) {
        case BF_RIGHT:
            if (vm->ptr + 1 >= TAPE_SIZE) {
                vm_raise(vm, "IndexError", s->line, "Memory pointer out of bounds (upper limit %d)", TAPE_SIZE - 1);
                return false;
            }
            vm->ptr++;
            return true;
        case BF_LEFT:
            if (vm->ptr - 1 < 0) {
                vm_raise(vm, "IndexError", s->line, "Memory pointer out of bounds (below 0)");
                return false;
            }
            vm->ptr--;
            return true;
        case BF_UP: vm->tape[vm->ptr]++; return true;
        case BF_DOWN: vm->tape[vm->ptr]--; return true;
        case BF_SHOW:
            putchar((int)vm->tape[vm->ptr]);
            fflush(stdout);
            return true;
        case BF_ASK: {
            int ch = getchar();
            vm->tape[vm->ptr] = (ch == EOF) ? 0 : (unsigned char)ch;
            return true;
        }
        case BF_LOOP:
            while (vm->tape[vm->ptr] != 0) {
                if (!vm_exec_stmts(vm, s->as.bf.loop_body, s->as.bf.loop_count, env)) return false;
                if (vm->flow != FLOW_NONE) return true;
            }
            return true;
        case BF_CALC: {
            double val = 0.0;
            char err_buf[256];
            if (!eval_calc_expr(s->as.bf.arg1, &val, err_buf, sizeof(err_buf))) {
                vm_raise(vm, "ValueError", s->line, "%s", err_buf);
                return false;
            }
            if (fabs(val) < 1e-12) val = 0.0;
            printf("%.12g\n", val);
            return true;
        }
        case BF_NOTE: {
            FILE *fp = fopen(s->as.bf.arg1, "ab");
            if (!fp) {
                vm_raise(vm, "FileNotFoundError", s->line, "Failed to open note file '%s'", s->as.bf.arg1);
                return false;
            }
            fprintf(fp, "%s\n", s->as.bf.arg2);
            fclose(fp);
            printf("[NOTE] Saved to %s\n", s->as.bf.arg1);
            return true;
        }
        case BF_READ: {
            char *content = eb_read_file_all(s->as.bf.arg1, NULL);
            if (!content) {
                vm_raise(vm, "FileNotFoundError", s->line, "File not found or unreadable: '%s'", s->as.bf.arg1);
                return false;
            }
            fputs(content, stdout);
            if (content[0] != '\0' && content[strlen(content) - 1] != '\n') putchar('\n');
            free(content);
            return true;
        }
        case BF_WEB: {
            FILE *fp = fopen(s->as.bf.arg1, "wb");
            if (!fp) {
                vm_raise(vm, "OSError", s->line, "Failed to create HTML file '%s'", s->as.bf.arg1);
                return false;
            }
            fputs(s->as.bf.arg2, fp);
            fclose(fp);
            printf("[WEB] Created %s\n", s->as.bf.arg1);
            return true;
        }
        case BF_RUN: {
            int code = eb_normalize_exit_code(system(s->as.bf.arg1));
            printf("[RUN] Exit code: %d\n", code);
            return true;
        }
        case BF_BOT: {
            int exit_code = 0;
            char *escaped = eb_json_escape(s->as.bf.arg2);
            size_t jcap = strlen(escaped) + 32;
            char *payload = (char *)malloc(jcap);
            snprintf(payload, jcap, "{\"content\":\"%s\"}", escaped);
            free(escaped);
            char *resp = eb_http_request("POST", s->as.bf.arg1, payload, &exit_code);
            free(payload);
            free(resp);
            printf("[BOT] Webhook request finished (exit code: %d)\n", exit_code);
            return true;
        }
    }
    return true;
}

static bool exec_stmt(VmState *vm, Stmt *s, Env *env) {
    if (!s || vm->flow != FLOW_NONE) return false;

    switch (s->kind) {
        case STMT_PASS: return true;
        case STMT_BREAK: vm->flow = FLOW_BREAK; return true;
        case STMT_CONTINUE: vm->flow = FLOW_CONTINUE; return true;

        case STMT_BF_CMD:
            return exec_bf_cmd(vm, s, env);

        case STMT_EXPR: {
            Val *v = vm_eval_expr(vm, s->as.expr, env);
            if (!v) return false;
            val_release(v);
            return true;
        }

        case STMT_ASSIGN: {
            Val *v = vm_eval_expr(vm, s->as.assign.value, env);
            if (!v) return false;
            bool ok = assign_target(vm, s->as.assign.target, v, env, s->line);
            val_release(v);
            return ok;
        }

        case STMT_MULTI_ASSIGN: {
            if (s->as.multi_assign.value_count == 1 && s->as.multi_assign.target_count > 1) {
                Val *rhs = vm_eval_expr(vm, s->as.multi_assign.values[0], env);
                if (!rhs) return false;
                if (rhs->kind != VAL_LIST || rhs->as.list->count != s->as.multi_assign.target_count) {
                    val_release(rhs);
                    vm_raise(vm, "ValueError", s->line, "cannot unpack values in multi-assignment");
                    return false;
                }
                for (size_t i = 0; i < s->as.multi_assign.target_count; i++) {
                    if (!assign_target(vm, s->as.multi_assign.targets[i], rhs->as.list->items[i], env, s->line)) {
                        val_release(rhs);
                        return false;
                    }
                }
                val_release(rhs);
                return true;
            }
            if (s->as.multi_assign.target_count != s->as.multi_assign.value_count) {
                vm_raise(vm, "ValueError", s->line, "mismatch in multi-assignment count");
                return false;
            }
            Val **vals = (Val **)calloc(s->as.multi_assign.value_count, sizeof(Val *));
            for (size_t i = 0; i < s->as.multi_assign.value_count; i++) {
                vals[i] = vm_eval_expr(vm, s->as.multi_assign.values[i], env);
                if (!vals[i]) {
                    for (size_t j = 0; j < i; j++) val_release(vals[j]);
                    free(vals);
                    return false;
                }
            }
            bool ok = true;
            for (size_t i = 0; i < s->as.multi_assign.target_count; i++) {
                if (!assign_target(vm, s->as.multi_assign.targets[i], vals[i], env, s->line)) {
                    ok = false;
                    break;
                }
            }
            for (size_t i = 0; i < s->as.multi_assign.value_count; i++) val_release(vals[i]);
            free(vals);
            return ok;
        }

        case STMT_AUG_ASSIGN: {
            Val *cur = vm_eval_expr(vm, s->as.aug_assign.target, env);
            if (!cur) return false;
            Val *rhs = vm_eval_expr(vm, s->as.aug_assign.value, env);
            if (!rhs) { val_release(cur); return false; }
            Val *res = eval_binary(vm, s->as.aug_assign.op, cur, rhs, s->line);
            val_release(cur);
            val_release(rhs);
            if (!res) return false;
            bool ok = assign_target(vm, s->as.aug_assign.target, res, env, s->line);
            val_release(res);
            return ok;
        }

        case STMT_IF: {
            for (size_t i = 0; i < s->as.if_stmt.branch_count; i++) {
                Val *c = vm_eval_expr(vm, s->as.if_stmt.branches[i].cond, env);
                if (!c) return false;
                bool truthy = val_is_truthy(c);
                val_release(c);
                if (truthy) {
                    return vm_exec_stmts(vm, s->as.if_stmt.branches[i].body,
                                         s->as.if_stmt.branches[i].body_count, env);
                }
            }
            if (s->as.if_stmt.else_count > 0) {
                return vm_exec_stmts(vm, s->as.if_stmt.else_body, s->as.if_stmt.else_count, env);
            }
            return true;
        }

        case STMT_WHILE: {
            for (;;) {
                Val *c = vm_eval_expr(vm, s->as.while_stmt.cond, env);
                if (!c) return false;
                bool truthy = val_is_truthy(c);
                val_release(c);
                if (!truthy) break;
                vm_exec_stmts(vm, s->as.while_stmt.body, s->as.while_stmt.body_count, env);
                if (vm->flow == FLOW_BREAK) { vm->flow = FLOW_NONE; break; }
                if (vm->flow == FLOW_CONTINUE) { vm->flow = FLOW_NONE; continue; }
                if (vm->flow != FLOW_NONE) return false;
            }
            return true;
        }

        case STMT_FOR: {
            Val *iter = vm_eval_expr(vm, s->as.for_stmt.iter, env);
            if (!iter) return false;
            if (iter->kind == VAL_LIST) {
                for (size_t i = 0; i < iter->as.list->count; i++) {
                    env_define(env, s->as.for_stmt.var_name, iter->as.list->items[i]);
                    vm_exec_stmts(vm, s->as.for_stmt.body, s->as.for_stmt.body_count, env);
                    if (vm->flow == FLOW_BREAK) { vm->flow = FLOW_NONE; break; }
                    if (vm->flow == FLOW_CONTINUE) { vm->flow = FLOW_NONE; continue; }
                    if (vm->flow != FLOW_NONE) { val_release(iter); return false; }
                }
            } else if (iter->kind == VAL_STR) {
                for (size_t i = 0; i < iter->as.s.len; i++) {
                    Val *ch = val_str_len(&iter->as.s.data[i], 1);
                    env_define(env, s->as.for_stmt.var_name, ch);
                    val_release(ch);
                    vm_exec_stmts(vm, s->as.for_stmt.body, s->as.for_stmt.body_count, env);
                    if (vm->flow == FLOW_BREAK) { vm->flow = FLOW_NONE; break; }
                    if (vm->flow == FLOW_CONTINUE) { vm->flow = FLOW_NONE; continue; }
                    if (vm->flow != FLOW_NONE) { val_release(iter); return false; }
                }
            } else if (iter->kind == VAL_DICT) {
                for (size_t i = 0; i < iter->as.dict->count; i++) {
                    Val *k = val_str(iter->as.dict->entries[i].key);
                    env_define(env, s->as.for_stmt.var_name, k);
                    val_release(k);
                    vm_exec_stmts(vm, s->as.for_stmt.body, s->as.for_stmt.body_count, env);
                    if (vm->flow == FLOW_BREAK) { vm->flow = FLOW_NONE; break; }
                    if (vm->flow == FLOW_CONTINUE) { vm->flow = FLOW_NONE; continue; }
                    if (vm->flow != FLOW_NONE) { val_release(iter); return false; }
                }
            } else {
                vm_raise(vm, "TypeError", s->line, "'%s' object is not iterable", val_type_name(iter));
                val_release(iter);
                return false;
            }
            val_release(iter);
            return true;
        }

        case STMT_RETURN: {
            Val *ret = s->as.ret_expr ? vm_eval_expr(vm, s->as.ret_expr, env) : val_none();
            if (!ret) return false;
            val_release(vm->return_val);
            vm->return_val = ret;
            vm->flow = FLOW_RETURN;
            return true;
        }

        case STMT_DEF: {
            Val *fn = val_func_new(s->as.def_stmt.name, s->as.def_stmt.params,
                                   s->as.def_stmt.param_count, s->as.def_stmt.body,
                                   s->as.def_stmt.body_count, env);
            env_define(env, s->as.def_stmt.name, fn);
            val_release(fn);
            return true;
        }

        case STMT_CLASS: {
            Val *cls = val_class_new(s->as.class_stmt.name);
            for (size_t i = 0; i < s->as.class_stmt.body_count; i++) {
                Stmt *m = s->as.class_stmt.body[i];
                if (m->kind == STMT_DEF) {
                    Val *fn = val_func_new(m->as.def_stmt.name, m->as.def_stmt.params,
                                           m->as.def_stmt.param_count, m->as.def_stmt.body,
                                           m->as.def_stmt.body_count, env);
                    dict_set(cls->as.klass->methods, m->as.def_stmt.name, fn);
                    val_release(fn);
                }
            }
            env_define(env, s->as.class_stmt.name, cls);
            val_release(cls);
            return true;
        }

        case STMT_TRY: {
            vm_exec_stmts(vm, s->as.try_stmt.try_body, s->as.try_stmt.try_count, env);
            if (vm->flow == FLOW_EXCEPTION && s->as.try_stmt.has_except) {
                bool match = true;
                if (s->as.try_stmt.exc_type &&
                    strcmp(s->as.try_stmt.exc_type, "Exception") != 0 &&
                    strcmp(s->as.try_stmt.exc_type, vm->exc_type) != 0) {
                    match = false;
                }
                if (match) {
                    char msg_copy[640];
                    snprintf(msg_copy, sizeof(msg_copy), "%s: %s", vm->exc_type, vm->exc_msg);
                    vm_clear_exception(vm);
                    if (s->as.try_stmt.exc_var) {
                        Val *ev = val_str(msg_copy);
                        env_define(env, s->as.try_stmt.exc_var, ev);
                        val_release(ev);
                    }
                    vm_exec_stmts(vm, s->as.try_stmt.except_body, s->as.try_stmt.except_count, env);
                }
            }
            if (s->as.try_stmt.finally_count > 0) {
                FlowKind saved_flow = vm->flow;
                Val *saved_ret = vm->return_val;
                vm->flow = FLOW_NONE;
                vm->return_val = NULL;
                vm_exec_stmts(vm, s->as.try_stmt.finally_body, s->as.try_stmt.finally_count, env);
                if (vm->flow == FLOW_NONE) {
                    vm->flow = saved_flow;
                    vm->return_val = saved_ret;
                } else {
                    val_release(saved_ret);
                }
            }
            return vm->flow != FLOW_EXCEPTION;
        }

        case STMT_RAISE: {
            if (!s->as.raise_expr) {
                vm_raise(vm, "RuntimeError", s->line, "Exception raised");
                return false;
            }
            Val *v = vm_eval_expr(vm, s->as.raise_expr, env);
            if (!v) return false;
            char *msg = val_to_str(v);
            vm_raise(vm, "Exception", s->line, "%s", msg);
            free(msg);
            val_release(v);
            return false;
        }

        case STMT_IMPORT:
            return load_module(vm, s->as.import_stmt.module_name,
                               s->as.import_stmt.symbol_name, env, s->line);
    }

    return true;
}

bool vm_exec_stmts(VmState *vm, Stmt **stmts, size_t count, Env *env) {
    for (size_t i = 0; i < count; i++) {
        exec_stmt(vm, stmts[i], env);
        if (vm->flow != FLOW_NONE) {
            return vm->flow != FLOW_EXCEPTION;
        }
    }
    return true;
}

int vm_exec_source(VmState *vm, const char *source, const char *source_name, bool print_repl_expr) {
    TokenList tokens;
    char err_buf[256];
    int err_line = 1;

    if (!lexer_tokenize(source, &tokens, err_buf, sizeof(err_buf), &err_line)) {
        fprintf(stderr, "%s [line %d]\n", err_buf, err_line);
        return 1;
    }

    Program prog;
    if (!parser_parse(&tokens, &prog, err_buf, sizeof(err_buf), &err_line)) {
        token_list_free(&tokens);
        fprintf(stderr, "%s [line %d]\n", err_buf, err_line);
        return 1;
    }
    token_list_free(&tokens);

    vm->flow = FLOW_NONE;
    if (print_repl_expr && prog.count == 1 && prog.items[0]->kind == STMT_EXPR) {
        Val *v = vm_eval_expr(vm, prog.items[0]->as.expr, vm->globals);
        if (vm->flow == FLOW_EXCEPTION) {
            print_exception(vm);
            vm_clear_exception(vm);
            ast_program_free(&prog);
            return 1;
        }
        if (v && v->kind != VAL_NONE) {
            char *r = val_to_repr(v);
            printf("%s\n", r);
            free(r);
        }
        val_release(v);
        ast_program_free(&prog);
        return 0;
    }

    bool has_defs = false;
    bool had_show = false;
    for (size_t i = 0; i < prog.count; i++) {
        if (prog.items[i]->kind == STMT_DEF || prog.items[i]->kind == STMT_CLASS) has_defs = true;
        if (prog.items[i]->kind == STMT_BF_CMD && prog.items[i]->as.bf.op == BF_SHOW) had_show = true;
    }

    vm_exec_stmts(vm, prog.items, prog.count, vm->globals);
    if (vm->flow == FLOW_EXCEPTION) {
        print_exception(vm);
        vm_clear_exception(vm);
        if (!has_defs) ast_program_free(&prog);
        else vm_keep_program(vm, source_name, &prog);
        return 1;
    }
    if (print_repl_expr && had_show) {
        putchar('\n');
        fflush(stdout);
    }

    if (has_defs) {
        vm_keep_program(vm, source_name, &prog);
    } else {
        ast_program_free(&prog);
    }
    return 0;
}

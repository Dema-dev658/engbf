#ifndef ENGBF_H
#define ENGBF_H

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define ENGBF_VERSION "3.0.0"
#define TAPE_SIZE 30000
#define MAX_RECURSION_DEPTH 500

/* -------------------------------------------------------------------------
 * Portable helpers
 * ------------------------------------------------------------------------- */

char *eb_strdup(const char *s);
char *eb_strndup(const char *s, size_t n);
int eb_strcasecmp(const char *a, const char *b);
char *eb_read_file_all(const char *path, size_t *out_len);
int eb_normalize_exit_code(int status);
char *eb_json_escape(const char *src);
char *eb_shell_quote_arg(const char *src);

/* -------------------------------------------------------------------------
 * Dynamic String Buffer
 * ------------------------------------------------------------------------- */

typedef struct {
    char *data;
    size_t len;
    size_t cap;
} StrBuf;

void sb_init(StrBuf *sb);
void sb_free(StrBuf *sb);
bool sb_reserve(StrBuf *sb, size_t extra);
bool sb_append_char(StrBuf *sb, char c);
bool sb_append_mem(StrBuf *sb, const char *s, size_t n);
bool sb_append_str(StrBuf *sb, const char *s);
bool sb_appendf(StrBuf *sb, const char *fmt, ...);

/* -------------------------------------------------------------------------
 * Runtime Value System
 * ------------------------------------------------------------------------- */

typedef enum {
    VAL_NONE,
    VAL_BOOL,
    VAL_INT,
    VAL_FLOAT,
    VAL_STR,
    VAL_LIST,
    VAL_DICT,
    VAL_FUNC,
    VAL_NATIVE_FN,
    VAL_CLASS,
    VAL_INSTANCE,
    VAL_BOUND_METHOD,
    VAL_FILE,
    VAL_MODULE
} ValKind;

typedef struct Val Val;
typedef struct EbList EbList;
typedef struct EbDict EbDict;
typedef struct EbFunc EbFunc;
typedef struct EbClass EbClass;
typedef struct EbInstance EbInstance;
typedef struct EbModule EbModule;
typedef struct Env Env;
typedef struct VmState VmState;
typedef struct Stmt Stmt;
typedef struct Expr Expr;

typedef Val *(*NativeFn)(VmState *vm, Val **args, size_t argc, int line);

struct EbList {
    int refcount;
    Val **items;
    size_t count;
    size_t cap;
};

typedef struct {
    char *key;
    Val *val;
} DictEntry;

struct EbDict {
    int refcount;
    DictEntry *entries;
    size_t count;
    size_t cap;
};

typedef struct {
    char *name;
    Expr *default_expr; /* borrowed from AST, NULL if required */
} ParamSpec;

struct EbFunc {
    int refcount;
    char *name;
    ParamSpec *params; /* borrowed from AST */
    size_t param_count;
    Stmt **body;       /* borrowed from AST */
    size_t body_count;
    Env *closure;      /* borrowed/retained global or defining env */
};

struct EbClass {
    int refcount;
    char *name;
    EbDict *methods;   /* maps method name -> VAL_FUNC */
};

struct EbInstance {
    int refcount;
    EbClass *klass;
    EbDict *attrs;
};

struct EbModule {
    int refcount;
    char *name;
    EbDict *exports;
};

struct Val {
    ValKind kind;
    int refcount;
    union {
        bool b;
        long long i;
        double f;
        struct {
            char *data;
            size_t len;
        } s;
        EbList *list;
        EbDict *dict;
        EbFunc *fn;
        struct {
            char *name;
            NativeFn fn;
        } native_fn;
        EbClass *klass;
        EbInstance *inst;
        struct {
            Val *self;
            Val *fn;
        } bound;
        struct {
            FILE *fp;
            char *path;
            char *mode;
            bool closed;
        } file;
        EbModule *mod;
    } as;
};

/* Value constructors & refcount */
Val *val_none(void);
Val *val_bool(bool b);
Val *val_int(long long i);
Val *val_float(double f);
Val *val_str_len(const char *s, size_t len);
Val *val_str(const char *s);
Val *val_str_take(char *owned, size_t len);
Val *val_list_new(void);
Val *val_dict_new(void);
Val *val_func_new(const char *name, ParamSpec *params, size_t param_count,
                  Stmt **body, size_t body_count, Env *closure);
Val *val_native_new(const char *name, NativeFn fn);
Val *val_class_new(const char *name);
Val *val_instance_new(EbClass *klass);
Val *val_bound_method_new(Val *self, Val *fn);
Val *val_file_new(FILE *fp, const char *path, const char *mode);
Val *val_module_new(const char *name);

Val *val_retain(Val *v);
void val_release(Val *v);

/* Value helpers */
bool val_is_truthy(const Val *v);
bool val_equals(const Val *a, const Val *b);
const char *val_type_name(const Val *v);
char *val_to_str(const Val *v);
char *val_to_repr(const Val *v);

/* List helpers */
void list_push(EbList *l, Val *v);
Val *list_pop(EbList *l, long long index, bool has_index, bool *ok);
int val_compare(const Val *a, const Val *b, bool *ok);

/* Dict helpers */
bool dict_set(EbDict *d, const char *key, Val *v);
Val *dict_get(const EbDict *d, const char *key); /* returns borrowed pointer or NULL */
bool dict_has(const EbDict *d, const char *key);
bool dict_delete(EbDict *d, const char *key);

/* -------------------------------------------------------------------------
 * Scope / Environment
 * ------------------------------------------------------------------------- */

struct Env {
    int refcount;
    Env *parent;
    EbDict *vars;
};

Env *env_new(Env *parent);
Env *env_retain(Env *e);
void env_release(Env *e);
bool env_define(Env *e, const char *name, Val *v);
bool env_assign(Env *e, const char *name, Val *v);
Val *env_get(Env *e, const char *name); /* borrowed or NULL */

/* -------------------------------------------------------------------------
 * Lexer
 * ------------------------------------------------------------------------- */

typedef enum {
    /* Python keywords */
    TOK_IF,
    TOK_ELIF,
    TOK_ELSE,
    TOK_WHILE,
    TOK_FOR,
    TOK_IN,
    TOK_BREAK,
    TOK_CONTINUE,
    TOK_PASS,
    TOK_DEF,
    TOK_RETURN,
    TOK_CLASS,
    TOK_TRY,
    TOK_EXCEPT,
    TOK_FINALLY,
    TOK_AS,
    TOK_RAISE,
    TOK_IMPORT,
    TOK_FROM,
    TOK_TRUE,
    TOK_FALSE,
    TOK_NONE,
    TOK_AND,
    TOK_OR,
    TOK_NOT,

    /* Identifiers & literals */
    TOK_IDENT,
    TOK_INT,
    TOK_FLOAT,
    TOK_STR,
    TOK_FSTR,

    /* Operators & punctuation */
    TOK_PLUS,
    TOK_MINUS,
    TOK_STAR,
    TOK_SLASH,
    TOK_DSLASH,   /* // */
    TOK_PERCENT,
    TOK_DSTAR,    /* ** */
    TOK_EQ,       /* = */
    TOK_PLUSEQ,   /* += */
    TOK_MINUSEQ,  /* -= */
    TOK_STAREQ,   /* *= */
    TOK_SLASHEQ,  /* /= */
    TOK_EQEQ,     /* == */
    TOK_NEQ,      /* != */
    TOK_LT,
    TOK_LTE,
    TOK_GT,
    TOK_GTE,
    TOK_LPAREN,
    TOK_RPAREN,
    TOK_LBRACKET,
    TOK_RBRACKET,
    TOK_LBRACE,
    TOK_RBRACE,
    TOK_COMMA,
    TOK_COLON,
    TOK_DOT,
    TOK_SEMICOLON,

    /* Layout */
    TOK_NEWLINE,
    TOK_INDENT,
    TOK_DEDENT,
    TOK_EOF
} TokenKind;

typedef struct {
    TokenKind kind;
    char *lexeme;
    size_t len;
    int line;
    int col;
} Token;

typedef struct {
    Token *items;
    size_t count;
    size_t cap;
} TokenList;

const char *token_kind_name(TokenKind kind);
void token_list_free(TokenList *list);
bool lexer_tokenize(const char *source, TokenList *out, char *err_buf, size_t err_size, int *err_line);

/* -------------------------------------------------------------------------
 * AST
 * ------------------------------------------------------------------------- */

typedef enum {
    EXPR_NONE,
    EXPR_BOOL,
    EXPR_INT,
    EXPR_FLOAT,
    EXPR_STR,
    EXPR_FSTR,
    EXPR_IDENT,
    EXPR_LIST,
    EXPR_DICT,
    EXPR_UNARY,
    EXPR_BINARY,
    EXPR_CALL,
    EXPR_INDEX,
    EXPR_SLICE,
    EXPR_ATTR
} ExprKind;

typedef struct {
    Expr *key;
    Expr *val;
} DictLitItem;

struct Expr {
    ExprKind kind;
    int line;
    union {
        bool b;
        long long i;
        double f;
        struct {
            char *data;
            size_t len;
        } s;
        char *ident;
        struct {
            Expr **items;
            size_t count;
        } list;
        struct {
            DictLitItem *items;
            size_t count;
        } dict;
        struct {
            char *op;
            Expr *operand;
        } unary;
        struct {
            char *op;
            Expr *left;
            Expr *right;
        } binary;
        struct {
            Expr *callee;
            Expr **args;
            size_t argc;
        } call;
        struct {
            Expr *target;
            Expr *index;
        } index;
        struct {
            Expr *target;
            Expr *start; /* may be NULL */
            Expr *stop;  /* may be NULL */
        } slice;
        struct {
            Expr *target;
            char *attr;
        } attr;
    } as;
};

typedef enum {
    STMT_EXPR,
    STMT_ASSIGN,
    STMT_MULTI_ASSIGN,
    STMT_AUG_ASSIGN,
    STMT_IF,
    STMT_WHILE,
    STMT_FOR,
    STMT_BREAK,
    STMT_CONTINUE,
    STMT_PASS,
    STMT_RETURN,
    STMT_DEF,
    STMT_CLASS,
    STMT_TRY,
    STMT_RAISE,
    STMT_IMPORT,
    /* Legacy v1/v2 commands */
    STMT_BF_CMD
} StmtKind;

typedef struct {
    Expr *cond;
    Stmt **body;
    size_t body_count;
    int line;
} IfBranch;

typedef enum {
    BF_RIGHT,
    BF_LEFT,
    BF_UP,
    BF_DOWN,
    BF_SHOW,
    BF_ASK,
    BF_LOOP,
    BF_CALC,
    BF_NOTE,
    BF_READ,
    BF_WEB,
    BF_RUN,
    BF_BOT
} BfOpKind;

struct Stmt {
    StmtKind kind;
    int line;
    union {
        Expr *expr;
        struct {
            Expr *target; /* IDENT, INDEX, or ATTR */
            Expr *value;
        } assign;
        struct {
            Expr **targets;
            size_t target_count;
            Expr **values;
            size_t value_count;
        } multi_assign;
        struct {
            Expr *target;
            char *op; /* "+", "-", "*", "/" */
            Expr *value;
        } aug_assign;
        struct {
            IfBranch *branches;
            size_t branch_count;
            Stmt **else_body;
            size_t else_count;
        } if_stmt;
        struct {
            Expr *cond;
            Stmt **body;
            size_t body_count;
        } while_stmt;
        struct {
            char *var_name;
            Expr *iter;
            Stmt **body;
            size_t body_count;
        } for_stmt;
        Expr *ret_expr; /* NULL for bare return */
        struct {
            char *name;
            ParamSpec *params;
            size_t param_count;
            Stmt **body;
            size_t body_count;
        } def_stmt;
        struct {
            char *name;
            Stmt **body;
            size_t body_count;
        } class_stmt;
        struct {
            Stmt **try_body;
            size_t try_count;
            bool has_except;
            char *exc_type; /* optional */
            char *exc_var;  /* optional */
            Stmt **except_body;
            size_t except_count;
            Stmt **finally_body;
            size_t finally_count;
        } try_stmt;
        Expr *raise_expr; /* NULL for bare raise */
        struct {
            char *module_name;
            char *symbol_name; /* NULL for plain import */
        } import_stmt;
        struct {
            BfOpKind op;
            char *arg1;
            char *arg2;
            Stmt **loop_body;
            size_t loop_count;
        } bf;
    } as;
};

typedef struct {
    Stmt **items;
    size_t count;
} Program;

Expr *ast_expr_new(ExprKind kind, int line);
Stmt *ast_stmt_new(StmtKind kind, int line);
void ast_expr_free(Expr *e);
void ast_stmt_free(Stmt *s);
void ast_program_free(Program *p);

bool parser_parse(const TokenList *tokens, Program *out, char *err_buf, size_t err_size, int *err_line);
bool parser_parse_expr_str(const char *expr_src, Expr **out, char *err_buf, size_t err_size, int *err_line);

/* -------------------------------------------------------------------------
 * VM State & Execution
 * ------------------------------------------------------------------------- */

typedef enum {
    FLOW_NONE,
    FLOW_BREAK,
    FLOW_CONTINUE,
    FLOW_RETURN,
    FLOW_EXCEPTION
} FlowKind;

typedef struct {
    char *name;
    Program *prog;
} KeptProgram;

struct VmState {
    unsigned char *tape;
    int ptr;

    Env *globals;
    EbDict *modules;
    KeptProgram *kept_progs;
    size_t kept_count;
    size_t kept_cap;

    FlowKind flow;
    Val *return_val;

    char exc_type[64];
    char exc_msg[512];
    int exc_line;

    int call_depth;
    char current_dir[1024];
    bool rng_seeded;
};

bool vm_init(VmState *vm);
void vm_free(VmState *vm);
void vm_set_script_dir(VmState *vm, const char *script_path);
void vm_keep_program(VmState *vm, const char *name, Program *prog);
void vm_raise(VmState *vm, const char *exc_type, int line, const char *fmt, ...);
void vm_clear_exception(VmState *vm);

int vm_exec_source(VmState *vm, const char *source, const char *source_name, bool print_repl_expr);
Val *vm_eval_expr(VmState *vm, Expr *expr, Env *env);
Val *vm_call_value(VmState *vm, Val *callee, Val **args, size_t argc, int line);
bool vm_exec_stmts(VmState *vm, Stmt **stmts, size_t count, Env *env);

/* -------------------------------------------------------------------------
 * Standard Library & Builtins
 * ------------------------------------------------------------------------- */

void stdlib_register(VmState *vm);
bool eval_calc_expr(const char *expr, double *out_val, char *err_buf, size_t err_size);
char *eb_http_request(const char *method, const char *url, const char *body, int *out_exit);
int eb_web_serve(int port, const char *folder, char *err_buf, size_t err_size);

/* JSON helpers */
Val *eb_json_loads(VmState *vm, const char *src, int line);
char *eb_json_dumps(const Val *v, bool *ok);

#endif /* ENGBF_H */

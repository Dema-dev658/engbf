#include "engbf.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static void print_help(const char *prog) {
    printf(
        "engbf %s - Python-level General-Purpose Language + Extended Brainfuck\n\n"
        "Usage:\n"
        "  %s                 Start interactive REPL mode (engbf>)\n"
        "  %s <file.eb>       Run an engbf script\n"
        "  %s -c \"<code>\"     Execute engbf code directly\n"
        "  %s --version       Print version information\n"
        "  %s --help          Print this help message\n\n"
        "Python-level features:\n"
        "  Types & data       int, float, str, bool (True/False), None, list, dict, f-strings\n"
        "  Control flow       if/elif/else, while, for x in iter, range(), break, continue, pass\n"
        "  Functions & OOP    def f(a, b=10):, recursion, class Person:, __init__, methods\n"
        "  Exceptions         try / except Exception as e / finally / raise\n"
        "  Modules            import <module>, from <module> import <name>\n"
        "  Stdlib             os, json, time, random, math, http, web (WinSock2/POSIX)\n\n"
        "Legacy v1/v2 commands (100%% compatible, case-insensitive):\n"
        "  RIGHT LEFT UP DOWN SHOW ASK LOOP END\n"
        "  CALC \"expr\"  NOTE \"file\" \"text\"  READ \"file\"  WEB \"file\" \"html\"  RUN \"cmd\"  BOT \"url\" \"msg\"\n",
        ENGBF_VERSION, prog, prog, prog, prog, prog
    );
}

static bool starts_block(const char *trimmed) {
    size_t len = strlen(trimmed);
    if (len > 0 && trimmed[len - 1] == ':') return true;
    const char *first = trimmed;
    while (*first && isspace((unsigned char)*first)) first++;
    if (eb_strcasecmp(first, "LOOP") == 0) return true;
    return false;
}

static int run_repl(void) {
    VmState vm;
    if (!vm_init(&vm)) return 1;

    printf("engbf %s REPL (type 'exit()' or 'quit()' to quit)\n", ENGBF_VERSION);
    fflush(stdout);

    char line[4096];
    StrBuf block;
    sb_init(&block);
    bool in_block = false;
    int bf_loop_depth = 0;

    for (;;) {
        printf(in_block ? "...> " : "engbf> ");
        fflush(stdout);

        if (!fgets(line, sizeof(line), stdin)) {
            if (in_block && block.len > 0) {
                vm_exec_source(&vm, block.data, "<repl>", true);
            }
            putchar('\n');
            break;
        }

        char *start = line;
        while (*start && (*start == ' ' || *start == '\t')) start++;
        size_t slen = strlen(start);
        while (slen > 0 && (start[slen - 1] == '\n' || start[slen - 1] == '\r' ||
                            start[slen - 1] == ' ' || start[slen - 1] == '\t')) {
            slen--;
        }
        char saved = start[slen];
        start[slen] = '\0';

        if (!in_block) {
            if (slen == 0) {
                start[slen] = saved;
                continue;
            }
            if (strcmp(start, "exit") == 0 || strcmp(start, "exit()") == 0 ||
                strcmp(start, "quit") == 0 || strcmp(start, "quit()") == 0) {
                break;
            }
            if (strcmp(start, "--help") == 0) {
                print_help("engbf");
                continue;
            }
        }

        /* Track BF LOOP/END balance */
        if (eb_strcasecmp(start, "LOOP") == 0) bf_loop_depth++;
        else if (eb_strcasecmp(start, "END") == 0 && bf_loop_depth > 0) bf_loop_depth--;

        bool is_blank = (slen == 0);
        bool opens = starts_block(start);
        start[slen] = saved;

        if (!in_block) {
            if (opens || bf_loop_depth > 0) {
                in_block = true;
                sb_append_str(&block, line);
                continue;
            }
            vm_exec_source(&vm, line, "<repl>", true);
        } else {
            if (is_blank && bf_loop_depth == 0) {
                vm_exec_source(&vm, block.data ? block.data : "", "<repl>", true);
                sb_free(&block);
                in_block = false;
            } else {
                sb_append_str(&block, line);
                if (bf_loop_depth == 0 && strstr(line, "END") != NULL && is_blank) {
                    vm_exec_source(&vm, block.data, "<repl>", true);
                    sb_free(&block);
                    in_block = false;
                }
            }
        }
    }

    sb_free(&block);
    vm_free(&vm);
    return 0;
}

int main(int argc, char **argv) {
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

    if (strcmp(argv[1], "-c") == 0) {
        if (argc < 3) {
            fprintf(stderr, "Error: -c requires a code string\n");
            return 1;
        }
        VmState vm;
        if (!vm_init(&vm)) return 1;
        int rc = vm_exec_source(&vm, argv[2], "<string>", false);
        vm_free(&vm);
        return rc;
    }

    const char *path = argv[1];
    char *source = eb_read_file_all(path, NULL);
    if (!source) {
        fprintf(stderr, "FileNotFoundError: File not found or unreadable: %s\n", path);
        return 1;
    }

    VmState vm;
    if (!vm_init(&vm)) {
        free(source);
        return 1;
    }
    vm_set_script_dir(&vm, path);
    int rc = vm_exec_source(&vm, source, path, false);
    free(source);
    vm_free(&vm);
    return rc;
}

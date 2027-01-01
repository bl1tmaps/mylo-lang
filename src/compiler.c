#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdbool.h>
#include "mylolib.h"
#include "vm.h"
#include "utils.h"
#include "defines.h"
#include "compiler.h"
#include <setjmp.h>
#include <stdint.h>
// --- Tokenizer & Structures ---

typedef enum {
    TK_FN, TK_CFN, TK_IF, TK_FOR, TK_RET, TK_PRINT, TK_IN, TK_STRUCT, TK_ELSE,
    TK_ELIF,
    TK_MOD, TK_IMPORT, TK_FOREVER,
    TK_ID, TK_NUM, TK_STR, TK_RANGE,
    TK_LPAREN, TK_RPAREN, TK_LBRACE, TK_RBRACE,
    TK_LBRACKET, TK_RBRACKET,
    TK_PLUS, TK_MINUS,
    TK_LT, TK_GT, TK_LE, TK_GE, TK_EQ, TK_NEQ,
    TK_EQ_ASSIGN, TK_QUESTION,
    TK_EOF, TK_FSTR, TK_BSTR,
    TK_COLON, TK_COMMA, TK_DOT,
    TK_SCOPE, // ::
    TK_ARROW, // ->
    TK_BREAK, TK_CONTINUE,
    TK_ENUM,
    TK_MODULE_PATH,
    TK_TRUE, TK_FALSE,
    TK_MUL, TK_DIV, TK_MOD_OP,
    TK_EMBED,
    TK_TYPE_DEF,
    TK_REGION,
    TK_CLEAR,
    TK_MONITOR,
    TK_DEBUGGER,
    TK_OR,
    TK_AND,
    TK_ADD_ASSIGN, TK_SUB_ASSIGN, TK_MUL_ASSIGN, TK_DIV_ASSIGN, TK_MOD_ASSIGN,
    TK_INC, TK_DEC
} MyloTokenType;

// Token Names for pretty printing
const char *TOKEN_NAMES[] = {
    "fn", "cfn", "if", "for", "ret", "print", "in", "struct", "else", "elif",
    "mod", "import", "forever",
    "Identifier", "Number", "String", "Range (...)",
    "(", ")", "{", "}", "[", "]",
    "+", "-", "<", ">", "<=", ">=", "==", "!=",
    "=", "?",
    "End of File", "Format String", "Byte String",
    ":", ",", ".", "::", "->",
    "break", "continue", "enum", "module_path",
    "true", "false", "*", "/", "%",
    "embed", "Type Definition", "region", "clear", "monitor",
    "debugger","||","&&",
    "+=", "-=", "*=", "/=", "%=", "++", "--",
};

// Mylo Exit Function
extern void mylo_exit(int code);

void match(MyloTokenType t);

const char *get_token_name(MyloTokenType t) {
    if (t < 0 || t > TK_DEC) return "Unknown";
    return TOKEN_NAMES[t];
}

typedef struct {
    MyloTokenType type;
    char text[MAX_STRING_LENGTH];
    double val_float;
    int line;
    char *start;
    int length;
} Token;

typedef struct {
    int id;
    bool is_array;
} TypeInfo;

FFIBlock ffi_blocks[MAX_NATIVES];
int ffi_count = 0;
int bound_ffi_count = 0;
char current_file_dir[1024] = ".";

static char *src;
static char *current_file_start = NULL;
static Token curr;
static Token prev_token;
static bool inside_function = false;
static char current_namespace[MAX_IDENTIFIER] = "";
static int line = 1;
// NOTE: Compiler still uses a global VM instance for bytecode generation
// In a full multi-instance compilation scenario, this would be passed around.
// For now, we update it to be a struct instance, not a pointer to global scope.
static VM* compiling_vm = NULL;

char search_paths[MAX_SEARCH_PATHS][MAX_STRING_LENGTH];
int search_path_count = 0;

char c_headers[MAX_C_HEADERS][MAX_STRING_LENGTH];
int c_header_count = 0;

static char imported_files[1024][MAX_STRING_LENGTH];
static int imported_file_count = 0;

typedef struct {
    int break_patches[MAX_JUMPS_PER_LOOP];
    int break_count;
    int continue_patches[MAX_JUMPS_PER_LOOP];
    int continue_count;
    int scope_depth; // <-- NEW: Scope depth at loop body entry
    int local_count; // <-- NEW: Locals at loop body entry
} LoopControl;

LoopControl loop_stack[MAX_LOOP_NESTING];
int loop_depth = 0;
int current_scope_depth = 0; // <-- NEW: Compiler-wide scope tracker
static bool last_expr_was_range = false;

Symbol globals[MAX_GLOBALS];
int global_count = 0;
int max_global_count = 0;

typedef struct {
    char name[MAX_IDENTIFIER];
    int addr;
    int start_ip;
    int end_ip;
    int scope_depth;
} GlobalDebugSym;

GlobalDebugSym global_debug_symbols[MAX_GLOBALS];

typedef struct {
    char name[MAX_IDENTIFIER];
    int var_idx;
    bool is_local;
} CompilerRegion;

static CompilerRegion compiler_regions[MAX_ARENAS];
static int compiler_region_count = 0;

static void register_compiler_region(const char* name, int var_idx, bool is_local) {
    if (compiler_region_count < MAX_ARENAS) {
        strcpy(compiler_regions[compiler_region_count].name, name);
        compiler_regions[compiler_region_count].var_idx = var_idx;
        compiler_regions[compiler_region_count].is_local = is_local;
        compiler_region_count++;
    }
}

static CompilerRegion* find_compiler_region(const char* name) {
    for (int i = 0; i < compiler_region_count; i++) {
        if (strcmp(compiler_regions[i].name, name) == 0) {
            return &compiler_regions[i];
        }
    }
    return NULL;
}

static CompilerRegion* get_region_for_namespaced_name(const char* name) {
    for (int i = 0; i < compiler_region_count; i++) {
        int len = strlen(compiler_regions[i].name);
        if (strncmp(name, compiler_regions[i].name, len) == 0 && name[len] == '_') {
            return &compiler_regions[i];
        }
    }
    return NULL;
}

LocalSymbol locals[MAX_GLOBALS];
int local_count = 0;

DebugSym debug_symbols[MAX_DEBUG_SYMBOLS];
int debug_symbol_count = 0;

FuncDebugInfo funcs[MAX_GLOBALS];
int func_count = 0;

struct StructDef {
    char name[MAX_IDENTIFIER];
    char fields[MAX_FIELDS][MAX_IDENTIFIER];
    int field_types[MAX_FIELDS]; // Added to store type IDs
    bool field_is_array[MAX_FIELDS];
    int field_count;
    char methods[MAX_METHODS][MAX_IDENTIFIER];
    int method_count;
} struct_defs[MAX_STRUCTS];

int struct_count = 0;

const char* compiler_struct_name(int id) {
    return (id >= 0 && id < struct_count) ? struct_defs[id].name : NULL;
}

const char* compiler_struct_field(int id, int field) {
    if (id < 0 || id >= struct_count || field < 0 || field >= struct_defs[id].field_count) return NULL;
    return struct_defs[id].fields[field];
}

EnumEntry enum_entries[MAX_ENUM_MEMBERS];
int enum_entry_count = 0;

void parse_internal(char *source, bool is_import);
void parse_struct_literal(int struct_idx);
void parse_map_literal();
void expression();
void statement();
void range_expr();
void parse_function_body(char* registered_name, char* mangled_name, int implicit_self_type);

void print_line_slice(char *start, char *end) {
    while (start < end) { fputc(*start, stderr); start++; }
    fputc('\n', stderr);
}

void print_error_context() {
    if (!current_file_start || !curr.start) return;

    char *line_start = curr.start;
    while (line_start > current_file_start && *(line_start - 1) != '\n') {
        line_start--;
    }

    char *line_end = curr.start;
    while (*line_end && *line_end != '\n') {
        line_end++;
    }

    if (line_start > current_file_start) {
        char *prev_line_end = line_start - 1;
        if (prev_line_end > current_file_start && *prev_line_end == '\r') prev_line_end--;

        char *prev_line_start = prev_line_end;
        while (prev_line_start > current_file_start && *(prev_line_start - 1) != '\n') {
            prev_line_start--;
        }

        if (prev_line_end >= prev_line_start) {
            fsetTerminalColor(stderr, MyloFgWhite, MyloBgColorDefault);
            fprintf(stderr, "    ");
            print_line_slice(prev_line_start, prev_line_end);
        }
    }

    fsetTerminalColor(stderr, MyloFgBlue, MyloBgColorDefault);
    fprintf(stderr, "    ");
    print_line_slice(line_start, line_end);

    fprintf(stderr, "    ");
    int offset = (int) (curr.start - line_start);

    for (int i = 0; i < offset; i++) {
        char c = line_start[i];
        if (c == '\t') fputc('\t', stderr);
        else fputc(' ', stderr);
    }

    fsetTerminalColor(stderr, MyloFgRed, MyloBgColorDefault);
    int len = curr.length;
    if (len <= 0) len = 1;
    for (int i = 0; i < len; i++) fputc('^', stderr);
    fprintf(stderr, "\n");

    if (*line_end) {
        char *next_line_start = line_end + 1;
        if (*next_line_start) {
            char *next_line_end = next_line_start;
            while (*next_line_end && *next_line_end != '\n') next_line_end++;

            fsetTerminalColor(stderr, MyloFgWhite, MyloBgColorDefault);
            fprintf(stderr, "    ");
            print_line_slice(next_line_start, next_line_end);
        }
    }

    fresetTerminal(stderr);
}

void error(const char *fmt, ...) {
    fprintf(stderr, "\n");
    print_error_context();
    fprintf(stderr, "\n");

    char buffer[1024];
    va_list args;
    va_start(args, fmt);
    int offset = snprintf(buffer, 1024, "[Line %d] Error: ", curr.line > 0 ? curr.line : line);
    vsnprintf(buffer + offset, 1024 - offset, fmt, args);
    va_end(args);

    if (MyloConfig.debug_mode && MyloConfig.error_callback) {
        MyloConfig.error_callback(buffer);
        if (MyloConfig.repl_jmp_buf) longjmp(*(jmp_buf *) MyloConfig.repl_jmp_buf, 1);
        mylo_exit(1);
    }

    fsetTerminalColor(stderr, MyloFgRed, MyloBgColorDefault);
    fprintf(stderr, "%s\n", buffer);
    fresetTerminal(stderr);

    if (MyloConfig.repl_jmp_buf) {
        longjmp(*(jmp_buf *) MyloConfig.repl_jmp_buf, 1);
    }
    mylo_exit(1);
}

// The source file being compiled, as an index into compiling_vm->source_files.
static int current_file_id = 0;

void emit(int op) {
    if (compiling_vm->code_size >= compiling_vm->max_code) {
        mylo_limit_error(compiling_vm, "Code overflow: the program is too large", "max_code", compiling_vm->max_code);
    }
    compiling_vm->bytecode[compiling_vm->code_size] = op;
    compiling_vm->lines[compiling_vm->code_size] = prev_token.line > 0 ? prev_token.line : line;
    if (compiling_vm->file_ids) compiling_vm->file_ids[compiling_vm->code_size] = current_file_id;
    compiling_vm->code_size++;
}

// Compiles an imported file, recording its path so debuggers can tell its lines apart.
// Replaces path with its absolute, canonical form when it can be resolved.
// The buffer is PATH_MAX sized because glibc's fortified realpath() aborts on anything smaller.
static void canonical_path(char* path, size_t size) {
    char canon[4096];
    if (realpath(path, canon)) snprintf(path, size, "%s", canon);
}

static void parse_imported_file(char* source, const char* path) {
    int saved_file = current_file_id;
    current_file_id = vm_add_source_file(compiling_vm, path);
    parse_internal(source, true);
    current_file_id = saved_file;
}

const char* compiler_current_file(void) {
    if (!compiling_vm) return "";
    if (current_file_id < 0 || current_file_id >= compiling_vm->source_file_count) return "";
    return compiling_vm->source_files[current_file_id];
}

void compiler_set_main_file(VM* vm, const char* path) {
    vm->source_file_count = 0;
    current_file_id = vm_add_source_file(vm, path ? path : "main.mylo");
}

int find_local(char *name) {
    for (int i = local_count - 1; i >= 0; i--) if (strcmp(locals[i].name, name) == 0) return i;
    return -1;
}

int find_global(char *name) {
    for (int i = global_count - 1; i >= 0; i--) if (strcmp(globals[i].name, name) == 0) return i;
    return -1;
}

int find_func(char *name) {
    for (int i = 0; i < func_count; i++) if (strcmp(funcs[i].name, name) == 0) return funcs[i].addr;
    return -1;
}

int find_struct(char *name) {
    for (int i = 0; i < struct_count; i++) if (strcmp(struct_defs[i].name, name) == 0) return i;
    return -1;
}

int find_field(int struct_idx, char *field) {
    for (int i = 0; i < struct_defs[struct_idx].field_count; i++)
        if (strcmp(struct_defs[struct_idx].fields[i], field) == 0) return i;
    return -1;
}

int find_method(int struct_idx, char *method) {
    for (int i = 0; i < struct_defs[struct_idx].method_count; i++)
        if (strcmp(struct_defs[struct_idx].methods[i], method) == 0) return i;
    return -1;
}

int find_enum_val(char *name) {
    for (int i = 0; i < enum_entry_count; i++) {
        if (strcmp(enum_entries[i].name, name) == 0) return enum_entries[i].value;
    }
    return -1;
}

int find_stdlib_func(char *name) {
    int i = 0;
    while (std_library[i].name != NULL) {
        if (strcmp(std_library[i].name, name) == 0) return i;
        i++;
    }
    return -1;
}

void get_mangled_name(char *out, char *raw_name) {
    if (strlen(current_namespace) > 0) {
        sprintf(out, "%s_%s", current_namespace, raw_name);
    } else {
        strcpy(out, raw_name);
    }
}

int find_cfn(char *name) {
    for (int i = 0; i < ffi_count; i++) {
        if (strlen(ffi_blocks[i].func_name) > 0 && strcmp(ffi_blocks[i].func_name, name) == 0) return i;
    }
    char m[MAX_IDENTIFIER * 2];
    get_mangled_name(m, name);
    if (strcmp(m, name) != 0) {
        for (int i = 0; i < ffi_count; i++) {
            if (strlen(ffi_blocks[i].func_name) > 0 && strcmp(ffi_blocks[i].func_name, m) == 0) return i;
        }
    }
    for (int i = 0; i < ffi_count; i++) {
        if (strlen(ffi_blocks[i].c_symbol_name) > 0 && strcmp(ffi_blocks[i].c_symbol_name, name) == 0) return i;
    }
    return -1;
}

// Claims the next C function slot. Each one also needs a native id after the standard library's.
static int next_ffi_index() {
    int std_count = 0;
    while (std_library[std_count].name != NULL) std_count++;
    if (std_count + ffi_count >= MAX_NATIVES) error("Too many C functions (the limit is %d)", MAX_NATIVES - std_count);
    return ffi_count++;
}

// C only sets as much of the register as the return type needs, so the rest has to be dropped.
static double cfn_integer_result(const char* type, intptr_t raw) {
    if (strcmp(type, "bool") == 0) return (unsigned char)raw != 0;
    if (strcmp(type, "u8") == 0 || strcmp(type, "byte") == 0) return (uint8_t)raw;
    if (strcmp(type, "i8") == 0) return (int8_t)raw;
    if (strcmp(type, "u16") == 0) return (uint16_t)raw;
    if (strcmp(type, "i16") == 0) return (int16_t)raw;
    if (strcmp(type, "u32") == 0) return (uint32_t)raw;
    if (strcmp(type, "i32") == 0) return (int32_t)raw;
    return (double)raw;
}

void dynamic_cfn_invoker(VM* vm) {
    int id = vm->bytecode[vm->ip - 1];
    int std_count = 0;
    while (std_library[std_count].name != NULL) std_count++;
    int ffi_idx = id - std_count;
    if (ffi_idx < 0 || ffi_idx >= ffi_count) {
        printf("Runtime Error: Invalid dynamic FFI call ID %d\n", id);
        mylo_exit(1);
    }
    FFIBlock *block = &ffi_blocks[ffi_idx];
    if (!block->native_symbol) {
        printf("Runtime Error: Native function '%s' is not bound\n", block->c_symbol_name);
        mylo_exit(1);
    }

    double raw_args[MAX_FFI_ARGS];
    for (int a = block->arg_count - 1; a >= 0; a--) {
        raw_args[a] = vm_pop(vm);
    }

    uintptr_t a_int[MAX_FFI_ARGS] = {0};
    double a_dbl[MAX_FFI_ARGS] = {0};
    bool has_float_arg = false;

    for (int a = 0; a < block->arg_count; a++) {
        char *type = block->args[a].type;
        if (strcmp(type, "str") == 0 || strcmp(type, "string") == 0) {
            int sid = (int)raw_args[a];
            const char *s = (sid >= 0 && sid < vm->str_count) ? vm->string_pool[sid] : "";
            a_int[a] = (uintptr_t)s;
        } else if (strcmp(type, "f32") == 0 || strcmp(type, "f64") == 0) {
            a_dbl[a] = raw_args[a];
            a_int[a] = (uintptr_t)(int64_t)raw_args[a];
            has_float_arg = true;
        } else if (strcmp(type, "bytes") == 0 || strstr(type, "[]")) {
            void *ptr = (void*)(vm_resolve_ptr(vm, raw_args[a]) + HEAP_HEADER_ARRAY);
            a_int[a] = (uintptr_t)ptr;
        } else if (strcmp(type, "i32") == 0 || strcmp(type, "i64") == 0 || strcmp(type, "i16") == 0 ||
                   strcmp(type, "i8") == 0 || strcmp(type, "u8") == 0 || strcmp(type, "u16") == 0 ||
                   strcmp(type, "u32") == 0 || strcmp(type, "u64") == 0 || strcmp(type, "bool") == 0 ||
                   strcmp(type, "byte") == 0 || strcmp(type, "num") == 0) {
            a_int[a] = (uintptr_t)(int64_t)raw_args[a];
        } else {
            void *ptr = (void*)(vm_resolve_ptr(vm, raw_args[a]) + HEAP_HEADER_STRUCT);
            a_int[a] = (uintptr_t)ptr;
        }
    }

    void *fn = block->native_symbol;

    if (strcmp(block->return_type, "void") == 0) {
        if (!has_float_arg) {
            switch (block->arg_count) {
                case 0: ((void (*)())fn)(); break;
                case 1: ((void (*)(uintptr_t))fn)(a_int[0]); break;
                case 2: ((void (*)(uintptr_t, uintptr_t))fn)(a_int[0], a_int[1]); break;
                case 3: ((void (*)(uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2]); break;
                case 4: ((void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3]); break;
                case 5: ((void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4]); break;
                case 6: ((void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5]); break;
                case 7: ((void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6]); break;
                case 8: ((void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7]); break;
                case 9: ((void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7], a_int[8]); break;
                case 10: ((void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7], a_int[8], a_int[9]); break;
                case 11: ((void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7], a_int[8], a_int[9], a_int[10]); break;
                case 12: ((void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7], a_int[8], a_int[9], a_int[10], a_int[11]); break;
                case 13: ((void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7], a_int[8], a_int[9], a_int[10], a_int[11], a_int[12]); break;
                case 14: ((void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7], a_int[8], a_int[9], a_int[10], a_int[11], a_int[12], a_int[13]); break;
                case 15: ((void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7], a_int[8], a_int[9], a_int[10], a_int[11], a_int[12], a_int[13], a_int[14]); break;
                case 16: ((void (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7], a_int[8], a_int[9], a_int[10], a_int[11], a_int[12], a_int[13], a_int[14], a_int[15]); break;
                default: printf("Dynamic CFN supports up to 16 arguments\n"); mylo_exit(1);
            }
        } else {
            if (block->arg_count == 1) ((void (*)(double))fn)(a_dbl[0]);
            else if (block->arg_count == 2) ((void (*)(double, double))fn)(a_dbl[0], a_dbl[1]);
        }
        vm_push(vm, 0.0, T_NUM);
        return;
    }

    if (strcmp(block->return_type, "str") == 0 || strcmp(block->return_type, "string") == 0) {
        const char *ret_s = NULL;
        switch (block->arg_count) {
            case 0: ret_s = ((const char* (*)())fn)(); break;
            case 1: ret_s = ((const char* (*)(uintptr_t))fn)(a_int[0]); break;
            case 2: ret_s = ((const char* (*)(uintptr_t, uintptr_t))fn)(a_int[0], a_int[1]); break;
            case 3: ret_s = ((const char* (*)(uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2]); break;
            case 4: ret_s = ((const char* (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3]); break;
            default: break;
        }
        int sid = make_string(vm, ret_s ? (char*)ret_s : "");
        vm_push(vm, (double)sid, T_STR);
        return;
    }

    if (strcmp(block->return_type, "f64") == 0 || (strcmp(block->return_type, "f32") == 0 && strcmp(block->c_symbol_name, "atoi") != 0)) {
        double ret_d = 0.0;
        if (strcmp(block->return_type, "f32") == 0) {
            if (!has_float_arg) {
                switch (block->arg_count) {
                    case 0: ret_d = ((float (*)())fn)(); break;
                    case 1: ret_d = ((float (*)(uintptr_t))fn)(a_int[0]); break;
                    case 2: ret_d = ((float (*)(uintptr_t, uintptr_t))fn)(a_int[0], a_int[1]); break;
                    case 3: ret_d = ((float (*)(uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2]); break;
                    case 4: ret_d = ((float (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3]); break;
                    default: break;
                }
            } else {
                if (block->arg_count == 1) ret_d = ((float (*)(float))fn)((float)a_dbl[0]);
                else if (block->arg_count == 2) ret_d = ((float (*)(float, float))fn)((float)a_dbl[0], (float)a_dbl[1]);
            }
        } else {
            if (!has_float_arg) {
                switch (block->arg_count) {
                    case 0: ret_d = ((double (*)())fn)(); break;
                    case 1: ret_d = ((double (*)(uintptr_t))fn)(a_int[0]); break;
                    case 2: ret_d = ((double (*)(uintptr_t, uintptr_t))fn)(a_int[0], a_int[1]); break;
                    case 3: ret_d = ((double (*)(uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2]); break;
                    case 4: ret_d = ((double (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3]); break;
                    default: break;
                }
            } else {
                if (block->arg_count == 1) ret_d = ((double (*)(double))fn)(a_dbl[0]);
                else if (block->arg_count == 2) ret_d = ((double (*)(double, double))fn)(a_dbl[0], a_dbl[1]);
            }
        }
        vm_push(vm, ret_d, T_NUM);
        return;
    }

    // Default: Integer / pointer return (i32, i64, bool, atoi, etc.)
    intptr_t ret_i = 0;
    switch (block->arg_count) {
        case 0: ret_i = ((intptr_t (*)())fn)(); break;
        case 1: ret_i = ((intptr_t (*)(uintptr_t))fn)(a_int[0]); break;
        case 2: ret_i = ((intptr_t (*)(uintptr_t, uintptr_t))fn)(a_int[0], a_int[1]); break;
        case 3: ret_i = ((intptr_t (*)(uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2]); break;
        case 4: ret_i = ((intptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3]); break;
        case 5: ret_i = ((intptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4]); break;
        case 6: ret_i = ((intptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5]); break;
        case 7: ret_i = ((intptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6]); break;
        case 8: ret_i = ((intptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7]); break;
        case 9: ret_i = ((intptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7], a_int[8]); break;
        case 10: ret_i = ((intptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7], a_int[8], a_int[9]); break;
        case 11: ret_i = ((intptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7], a_int[8], a_int[9], a_int[10]); break;
        case 12: ret_i = ((intptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7], a_int[8], a_int[9], a_int[10], a_int[11]); break;
        case 13: ret_i = ((intptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7], a_int[8], a_int[9], a_int[10], a_int[11], a_int[12]); break;
        case 14: ret_i = ((intptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7], a_int[8], a_int[9], a_int[10], a_int[11], a_int[12], a_int[13]); break;
        case 15: ret_i = ((intptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7], a_int[8], a_int[9], a_int[10], a_int[11], a_int[12], a_int[13], a_int[14]); break;
        case 16: ret_i = ((intptr_t (*)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t))fn)(a_int[0], a_int[1], a_int[2], a_int[3], a_int[4], a_int[5], a_int[6], a_int[7], a_int[8], a_int[9], a_int[10], a_int[11], a_int[12], a_int[13], a_int[14], a_int[15]); break;
        default: printf("Dynamic CFN supports up to 16 arguments\n"); mylo_exit(1);
    }
    vm_push(vm, cfn_integer_result(block->return_type, ret_i), T_NUM);
}

static void parse_cfn_decl() {
    match(TK_CFN);
    char name[MAX_IDENTIFIER];
    strcpy(name, curr.text);
    match(TK_ID);

    char mangled_name[MAX_IDENTIFIER * 2];
    get_mangled_name(mangled_name, name);

    int ffi_idx = next_ffi_index();
    ffi_blocks[ffi_idx].id = ffi_idx;
    ffi_blocks[ffi_idx].arg_count = 0;
    strcpy(ffi_blocks[ffi_idx].c_symbol_name, name);
    strcpy(ffi_blocks[ffi_idx].func_name, mangled_name);
    strcpy(ffi_blocks[ffi_idx].return_type, "void");
    ffi_blocks[ffi_idx].native_symbol = NULL;
    ffi_blocks[ffi_idx].is_bound = false;
    ffi_blocks[ffi_idx].is_cfn = true;
    match(TK_LPAREN);
    while (curr.type != TK_RPAREN && curr.type != TK_EOF) {
        if (ffi_blocks[ffi_idx].arg_count >= MAX_FFI_ARGS) error("Too many FFI args");
        strcpy(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].name, curr.text);
        match(TK_ID);
        match(TK_COLON);
        if (curr.type == TK_TYPE_DEF) {
            strcpy(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].type, curr.text);
            match(TK_TYPE_DEF);
        } else {
            strcpy(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].type, curr.text);
            match(TK_ID);
        }
        if (curr.type == TK_LBRACKET) {
            match(TK_LBRACKET); match(TK_RBRACKET);
            strcat(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].type, "[]");
        }
        ffi_blocks[ffi_idx].arg_count++;
        if (curr.type == TK_COMMA) match(TK_COMMA);
    }
    match(TK_RPAREN);

    if (curr.type == TK_ARROW) {
        match(TK_ARROW);
        if (curr.type == TK_TYPE_DEF) {
            strcpy(ffi_blocks[ffi_idx].return_type, curr.text);
            match(TK_TYPE_DEF);
        } else {
            strcpy(ffi_blocks[ffi_idx].return_type, curr.text);
            match(TK_ID);
        }
        if (curr.type == TK_LBRACKET) {
            match(TK_LBRACKET); match(TK_RBRACKET);
            strcat(ffi_blocks[ffi_idx].return_type, "[]");
        }
    }

    // Auto-generate the C call logic
    char call_str[MAX_C_BLOCK_SIZE] = "";
    if (strcmp(ffi_blocks[ffi_idx].return_type, "void") != 0) strcat(call_str, "return ");
    strcat(call_str, name);
    strcat(call_str, "(");
    for (int i = 0; i < ffi_blocks[ffi_idx].arg_count; i++) {
        strcat(call_str, ffi_blocks[ffi_idx].args[i].name);
        if (i < ffi_blocks[ffi_idx].arg_count - 1) strcat(call_str, ", ");
    }
    strcat(call_str, ");");
    strcpy(ffi_blocks[ffi_idx].code_body, call_str);

    if (!MyloConfig.build_mode) {
        void *sym = get_symbol(NULL, name);
        if (!sym && strcmp(mangled_name, name) != 0) {
            sym = get_symbol(NULL, mangled_name);
        }
        if (sym) {
            ffi_blocks[ffi_idx].native_symbol = sym;
            ffi_blocks[ffi_idx].is_bound = true;
            bound_ffi_count++;
            if (compiling_vm) {
                int std_count = 0;
                while (std_library[std_count].name != NULL) std_count++;
                compiling_vm->natives[std_count + ffi_idx] = dynamic_cfn_invoker;
            }
        }
    }
}

// Pass in the current depths right before entering the loop body
void push_loop(int scope_depth_at_body, int local_count_at_body) {
    if (loop_depth >= MAX_LOOP_NESTING) error("Loop nesting too deep");
    loop_stack[loop_depth].break_count = 0;
    loop_stack[loop_depth].continue_count = 0;
    loop_stack[loop_depth].scope_depth = scope_depth_at_body;
    loop_stack[loop_depth].local_count = local_count_at_body;
    loop_depth++;
}

void pop_loop(int continue_addr, int break_addr) {
    loop_depth--;
    LoopControl *loop = &loop_stack[loop_depth];
    for (int i = 0; i < loop->continue_count; i++) {
        compiling_vm->bytecode[loop->continue_patches[i]] = continue_addr;
    }
    for (int i = 0; i < loop->break_count; i++) {
        compiling_vm->bytecode[loop->break_patches[i]] = break_addr;
    }
}

void emit_break() {
    if (loop_depth == 0) error("'break' outside of loop");
    LoopControl *loop = &loop_stack[loop_depth - 1];

    // Unwind nested memory scopes
    int scopes_to_pop = current_scope_depth - loop->scope_depth;
    for (int i = 0; i < scopes_to_pop; i++) emit(OP_SCOPE_EXIT);

    // Unwind nested local variables
    if (inside_function) {
        int locals_to_pop = local_count - loop->local_count;
        for (int i = 0; i < locals_to_pop; i++) emit(OP_POP);
    }

    if (loop->break_count >= MAX_JUMPS_PER_LOOP) error("Too many 'break' statements");
    emit(OP_JMP);
    loop->break_patches[loop->break_count++] = compiling_vm->code_size;
    emit(0);
}

void emit_continue() {
    if (loop_depth == 0) error("'continue' outside of loop");
    LoopControl *loop = &loop_stack[loop_depth - 1];

    int scopes_to_pop = current_scope_depth - loop->scope_depth;
    for (int i = 0; i < scopes_to_pop; i++) emit(OP_SCOPE_EXIT);

    if (inside_function) {
        int locals_to_pop = local_count - loop->local_count;
        for (int i = 0; i < locals_to_pop; i++) emit(OP_POP);
    }

    if (loop->continue_count >= MAX_JUMPS_PER_LOOP) error("Too many 'continue' statements");
    emit(OP_JMP);
    loop->continue_patches[loop->continue_count++] = compiling_vm->code_size;
    emit(0);
}

static void unescape_string(char *dest, const char *src_str, int max_len) {
    int d = 0;
    for (int i = 0; src_str[i] != '\0' && d < max_len - 1; i++) {
        if (src_str[i] == '\\' && src_str[i + 1] != '\0') {
            i++;
            if (src_str[i] == 'n') dest[d++] = '\n';
            else if (src_str[i] == 't') dest[d++] = '\t';
            else if (src_str[i] == 'r') dest[d++] = '\r';
            else if (src_str[i] == '\\') dest[d++] = '\\';
            else if (src_str[i] == '"') dest[d++] = '"';
            else {
                dest[d++] = '\\';
                if (d < max_len - 1) dest[d++] = src_str[i];
            }
        } else {
            dest[d++] = src_str[i];
        }
    }
    dest[d] = '\0';
}

void next_token() {
    prev_token = curr;
    while (1) {
        unsigned char c = (unsigned char) *src;
        if (isspace(c)) {
            if (c == '\n') line++;
            src++;
            continue;
        }
        if (*src == '/' && *(src + 1) == '/') {
            while (*src != '\n' && *src != '\0') src++;
            continue;
        }
        if (*src == '/' && *(src + 1) == '*') {
            curr.line = line;
            curr.start = src;
            curr.length = 2;
            for (src += 2; !(*src == '*' && *(src + 1) == '/'); src++) {
                if (*src == '\0') error("This comment has no closing */");
                if (*src == '\n') line++;
            }
            src += 2;
            continue;
        }
        break;
    }

    curr.line = line;
    curr.start = src;

    if (*src == 'b' && *(src + 1) == '"') {
        src += 2;
        int idx = 0;
        while (*src != '"' && *src != 0) {
            if (*src == '\n') line++;
            if (*src == '\\' && *(src + 1) == 'x' && isxdigit((unsigned char)*(src+2)) && isxdigit(
                    (unsigned char)*(src+3))) {
                char c1 = *(src + 2);
                char c2 = *(src + 3);
                int v1 = (isdigit(c1) ? c1 - '0' : tolower(c1) - 'a' + 10);
                int v2 = (isdigit(c2) ? c2 - '0' : tolower(c2) - 'a' + 10);
                if (idx < MAX_STRING_LENGTH - 1) curr.text[idx++] = (char) ((v1 << 4) | v2);
                src += 4;
            } else {
                if (idx < MAX_STRING_LENGTH - 1) curr.text[idx++] = *src;
                src++;
            }
        }
        curr.text[idx] = '\0';
        if (*src == '"') src++;
        curr.type = TK_BSTR;
        curr.length = (int) (src - curr.start);
        return;
    }
    if (*src == 'f' && *(src + 1) == '"') {
        src += 2;
        char *start = src;
        int brace_depth = 0;
        while (*src) {
            if (*src == '"' && brace_depth == 0) break;
            if (*src == '\n') line++;
            if (*src == '{') brace_depth++;
            else if (*src == '}') { if (brace_depth > 0) brace_depth--; }
            src++;
        }
        int len = (int) (src - start);
        if (len > MAX_STRING_LENGTH - 1) len = MAX_STRING_LENGTH - 1;
        strncpy(curr.text, start, len);
        curr.text[len] = '\0';
        if (*src == '"') src++;
        curr.type = TK_FSTR;
        curr.length = (int) (src - curr.start);
        return;
    }

    if (*src == 0) {
        curr.type = TK_EOF;
        curr.length = 0;
        return;
    }

    if (isdigit((unsigned char)*src) || (*src == '.' && isdigit((unsigned char)*(src+1)))) {
        curr.type = TK_NUM;
        char *end;
        curr.val_float = strtod(src, &end);
        if (end > src && *(end - 1) == '.' && *end == '.') end--;
        int len = (int) (end - src);
        if (len > MAX_IDENTIFIER - 1) len = MAX_IDENTIFIER - 1;
        strncpy(curr.text, src, len);
        curr.text[len] = '\0';
        src = end;
        curr.length = (int) (src - curr.start);
        return;
    }

    if (isalpha((unsigned char)*src)) {
        char *start = src;
        while (isalnum((unsigned char)*src) || *src == '_') src++;
        int len = (int) (src - start);
        if (len > MAX_STRING_LENGTH - 1) len = MAX_STRING_LENGTH - 1;
        strncpy(curr.text, start, len);
        curr.text[len] = '\0';
        if (strcmp(curr.text, "fn") == 0) curr.type = TK_FN;
        else if (strcmp(curr.text, "struct") == 0) curr.type = TK_STRUCT;
        else if (strcmp(curr.text, "cfn") == 0) curr.type = TK_CFN;
        else if (strcmp(curr.text, "if") == 0) curr.type = TK_IF;
        else if (strcmp(curr.text, "else") == 0) curr.type = TK_ELSE;
        else if (strcmp(curr.text, "elif") == 0) curr.type = TK_ELIF;
        else if (strcmp(curr.text, "for") == 0) curr.type = TK_FOR;
        else if (strcmp(curr.text, "in") == 0) curr.type = TK_IN;
        else if (strcmp(curr.text, "ret") == 0) curr.type = TK_RET;
        else if (strcmp(curr.text, "print") == 0) curr.type = TK_PRINT;
        else if (strcmp(curr.text, "mod") == 0) curr.type = TK_MOD;
        else if (strcmp(curr.text, "import") == 0) curr.type = TK_IMPORT;
        else if (strcmp(curr.text, "break") == 0) curr.type = TK_BREAK;
        else if (strcmp(curr.text, "continue") == 0) curr.type = TK_CONTINUE;
        else if (strcmp(curr.text, "enum") == 0) curr.type = TK_ENUM;
        else if (strcmp(curr.text, "module_path") == 0) curr.type = TK_MODULE_PATH;
        else if (strcmp(curr.text, "true") == 0) curr.type = TK_TRUE;
        else if (strcmp(curr.text, "false") == 0) curr.type = TK_FALSE;
        else if (strcmp(curr.text, "forever") == 0) curr.type = TK_FOREVER;
        else if (strcmp(curr.text, "embed") == 0) curr.type = TK_EMBED;
        else if (strcmp(curr.text, "region") == 0) curr.type = TK_REGION;
        else if (strcmp(curr.text, "clear") == 0) curr.type = TK_CLEAR;
        else if (strcmp(curr.text, "monitor") == 0) curr.type = TK_MONITOR;
        else if (strcmp(curr.text, "debugger") == 0) curr.type = TK_DEBUGGER;
        else if (strcmp(curr.text, "u8") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "u16") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "u32") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "u64") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "i8") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "i16") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "i32") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "i64") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "f16") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "f32") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "f64") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "string") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "str") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "byte") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "bool") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "array") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "map") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "any") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "bytes") == 0) curr.type = TK_TYPE_DEF;
        else if (strcmp(curr.text, "void") == 0) curr.type = TK_TYPE_DEF;
        else curr.type = TK_ID;
        curr.length = (int) (src - curr.start);
        return;
    }
    if (*src == '"') {
        src++;
        int idx = 0;
        while (*src != '"' && *src != 0) {
            if (*src == '\n') line++;
            if (*src == '\\') {
                src++;
                if (*src == 'n') {
                    if (idx < MAX_STRING_LENGTH - 1) curr.text[idx++] = '\n';
                    src++;
                } else if (*src == 't') {
                    if (idx < MAX_STRING_LENGTH - 1) curr.text[idx++] = '\t';
                    src++;
                } else if (*src == 'r') {
                    if (idx < MAX_STRING_LENGTH - 1) curr.text[idx++] = '\r';
                    src++;
                } else if (*src == '\\') {
                    if (idx < MAX_STRING_LENGTH - 1) curr.text[idx++] = '\\';
                    src++;
                } else if (*src == '"') {
                    if (idx < MAX_STRING_LENGTH - 1) curr.text[idx++] = '"';
                    src++;
                } else {
                    if (idx < MAX_STRING_LENGTH - 1) curr.text[idx++] = '\\';
                    if (*src && idx < MAX_STRING_LENGTH - 1) curr.text[idx++] = *src++;
                }
            } else {
                if (idx < MAX_STRING_LENGTH - 1) curr.text[idx++] = *src++;
            }
        }
        curr.text[idx] = '\0';
        if (*src == '"') src++;
        curr.type = TK_STR;
        curr.length = (int) (src - curr.start);
        return;
    }
    if (strncmp(src, "...", 3) == 0) {
        src += 3;
        curr.type = TK_RANGE;
        curr.length = 3;
        return;
    }
    if (strncmp(src, "::", 2) == 0) {
        src += 2;
        curr.type = TK_SCOPE;
        curr.length = 2;
        return;
    }
    if (strncmp(src, "->", 2) == 0) {
        src += 2;
        curr.type = TK_ARROW;
        curr.length = 2;
        return;
    }

    switch (*src++) {
        case '(': curr.type = TK_LPAREN; break;
        case ')': curr.type = TK_RPAREN; break;
        case '{': curr.type = TK_LBRACE; break;
        case '}': curr.type = TK_RBRACE; break;
        case '[': curr.type = TK_LBRACKET; break;
        case ']': curr.type = TK_RBRACKET; break;
        case '+': if (*src == '=') { src++; curr.type = TK_ADD_ASSIGN; } else if (*src == '+') { src++; curr.type = TK_INC; } else curr.type = TK_PLUS; break;
        case '-': if (*src == '=') { src++; curr.type = TK_SUB_ASSIGN; } else if (*src == '-') { src++; curr.type = TK_DEC; } else curr.type = TK_MINUS; break;
        case '*': if (*src == '=') { src++; curr.type = TK_MUL_ASSIGN; } else curr.type = TK_MUL; break;
        case '/': if (*src == '=') { src++; curr.type = TK_DIV_ASSIGN; } else curr.type = TK_DIV; break;
        case '%': if (*src == '=') { src++; curr.type = TK_MOD_ASSIGN; } else curr.type = TK_MOD_OP; break;
        case ':': curr.type = TK_COLON; break;
        case ',': curr.type = TK_COMMA; break;
        case '.': curr.type = TK_DOT; break;
        case '?': curr.type = TK_QUESTION; break;
        case '<': if (*src == '=') { src++; curr.type = TK_LE; } else curr.type = TK_LT; break;
        case '>': if (*src == '=') { src++; curr.type = TK_GE; } else curr.type = TK_GT; break;
        case '!': if (*src == '=') { src++; curr.type = TK_NEQ; } else error("Unexpected char '!'"); break;
        case '=': if (*src == '=') { src++; curr.type = TK_EQ; } else curr.type = TK_EQ_ASSIGN; break;
        case '|': if (*src == '|') { src++; curr.type = TK_OR; } else error("Unexpected char '|'"); break;
        case '&': if (*src == '&') { src++; curr.type = TK_AND; } else { error("Unexpected char '&' (Did you mean &&?)");} break;
        default: error("Unknown char '%c'", *(src - 1));
    }
    curr.length = (int) (src - curr.start);
}

int get_type_id_from_token(const char *txt) {
    if (strcmp(txt, "u8") == 0) return TYPE_U8;
    if (strcmp(txt, "u16") == 0) return TYPE_U16;
    if (strcmp(txt, "u32") == 0) return TYPE_U32;
    if (strcmp(txt, "u64") == 0) return TYPE_U64;
    if (strcmp(txt, "i8") == 0) return TYPE_I8;
    if (strcmp(txt, "i16") == 0) return TYPE_I16;
    if (strcmp(txt, "i32") == 0) return TYPE_I32;
    if (strcmp(txt, "i64") == 0) return TYPE_I64;
    if (strcmp(txt, "f16") == 0) return TYPE_F16;
    if (strcmp(txt, "f32") == 0) return TYPE_F32;
    if (strcmp(txt, "f64") == 0) return TYPE_F64;
    if (strcmp(txt, "string") == 0 || strcmp(txt, "str") == 0) return TYPE_STR;
    if (strcmp(txt, "byte") == 0) return TYPE_U8;
    if (strcmp(txt, "bool") == 0) return TYPE_BOOL;
    if (strcmp(txt, "array") == 0) return TYPE_ARRAY;
    if (strcmp(txt, "map") == 0) return TYPE_MAP;
    if (strcmp(txt, "struct") == 0) return TYPE_STRUCT;
    if (strcmp(txt, "enum") == 0) return TYPE_ENUM;
    if (strcmp(txt, "any") == 0) return TYPE_ANY;
    if (strcmp(txt, "bytes") == 0) return TYPE_BYTES;
    if (strcmp(txt, "void") == 0) return TYPE_ANY;
    if (strcmp(txt, "num") == 0) {
        error("Type 'num' has been removed");
    }
    return TYPE_ANY;
}

void match(MyloTokenType t) {
    if (curr.type == t) next_token();
    else error("Expected '%s', got '%s'", get_token_name(t), get_token_name(curr.type));
}

// --- Compound assignment: +=, -=, *=, /=, %=, ++ and -- ---

// The maths a compound assignment does, or -1 if this token isn't one.
static int compound_op(MyloTokenType t) {
    switch (t) {
        case TK_ADD_ASSIGN: case TK_INC: return OP_ADD;
        case TK_SUB_ASSIGN: case TK_DEC: return OP_SUB;
        case TK_MUL_ASSIGN: return OP_MUL;
        case TK_DIV_ASSIGN: return OP_DIV;
        case TK_MOD_ASSIGN: return OP_MOD;
        default: return -1;
    }
}

// Stops if a compound assignment is somewhere it can't work. Call it where a statement or an
// expression has ended, or hasn't started: otherwise the token would be skipped without a word.
static void reject_compound_op() {
    if (compound_op(curr.type) == -1) return;
    error("'%s' goes after a variable, item or field, in a statement of its own", get_token_name(curr.type));
}

// Parses the rest of a compound assignment. The old value is on the stack, and the new one replaces it.
static void compound_value() {
    MyloTokenType t = curr.type;
    next_token();
    if (t == TK_INC || t == TK_DEC) {
        emit(OP_PSH_NUM); emit(make_const(compiling_vm, 1.0));
    } else {
        expression();
        last_expr_was_range = false;
    }
    emit(compound_op(t));
}

// In an expression, the -- of 5--1 is two minus signs, so this puts the second one back.
// One with no value after it, or that starts a line, was meant to take away 1, and is left alone.
static void split_decrement() {
    if (curr.type != TK_DEC || prev_token.line != curr.line) return;
    char *next = src;
    while (*next == ' ' || *next == '\t') next++;
    if (*next == '\0' || !(isalnum((unsigned char)*next) || strchr("\"([{.-", *next))) return;
    src = curr.start + 1;
    curr.type = TK_MINUS;
    curr.length = 1;
}

bool parse_namespaced_id(char *out_name) {
    strcpy(out_name, curr.text);

    if (curr.type == TK_TYPE_DEF) {
        match(TK_TYPE_DEF);
        return false;
    }

    match(TK_ID);
    if (curr.type == TK_SCOPE) {
        match(TK_SCOPE);
        char sub[64];
        strcpy(sub, curr.text);
        match(TK_ID);
        char combined[128];
        sprintf(combined, "%s_%s", out_name, sub);
        strcpy(out_name, combined);
        return true;
    }
    return false;
}

void compiler_reset() {
    imported_file_count = 0;
    global_count = 0;
    max_global_count = 0;
    compiler_region_count = 0;
    local_count = 0;
    func_count = 0;
    struct_count = 0;
    enum_entry_count = 0;
    for (int i = 0; i < MAX_NATIVES; i++) {
        ffi_blocks[i].id = 0;
        ffi_blocks[i].c_symbol_name[0] = '\0';
        ffi_blocks[i].func_name[0] = '\0';
        ffi_blocks[i].code_body[0] = '\0';
        ffi_blocks[i].arg_count = 0;
        ffi_blocks[i].return_type[0] = '\0';
        ffi_blocks[i].native_symbol = NULL;
        ffi_blocks[i].is_bound = false;
        ffi_blocks[i].is_cfn = false;
    }
    ffi_count = 0;
    bound_ffi_count = 0;
    debug_symbol_count = 0;
    loop_depth = 0;
    current_scope_depth = 0;
    current_namespace[0] = '\0';
    search_path_count = 0;
    // Folders from mylovm.conf are searched like module_path() calls in the script.
    for (int i = 0; i < MyloVMOpts.module_path_count && search_path_count < MAX_SEARCH_PATHS; i++) {
        snprintf(search_paths[search_path_count++], MAX_STRING_LENGTH, "%s", MyloVMOpts.module_paths[i]);
    }
    c_header_count = 0;
    line = 1;
    inside_function = false;
    last_expr_was_range = false;
}

static bool is_enum_type(const char *name) {
    int len = (int)strlen(name);
    for (int i = 0; i < enum_entry_count; i++) {
        if (strncmp(enum_entries[i].name, name, len) == 0 && enum_entries[i].name[len] == '_') {
            return true;
        }
    }
    return false;
}

TypeInfo parse_type_spec() {
    TypeInfo info = {TYPE_ANY, false};
    if (curr.type == TK_TYPE_DEF) {
        info.id = get_type_id_from_token(curr.text);
        match(TK_TYPE_DEF);
    } else {
        char tn[MAX_IDENTIFIER];
        parse_namespaced_id(tn);
        if (strcmp(tn, "num") == 0) {
            error("Type 'num' has been removed");
        }
        int explicit_struct = find_struct(tn);
        if (explicit_struct == -1) {
             char m[MAX_IDENTIFIER * 2];
             get_mangled_name(m, tn);
             explicit_struct = find_struct(m);
        }
        if (explicit_struct != -1) {
            info.id = explicit_struct;
        } else if (is_enum_type(tn)) {
            info.id = TYPE_ENUM;
        } else {
            char m[MAX_IDENTIFIER * 2];
            get_mangled_name(m, tn);
            if (is_enum_type(m)) {
                info.id = TYPE_ENUM;
            } else {
                error("Unknown type '%s'", tn);
            }
        }
    }

    if (curr.type == TK_LBRACKET) {
        match(TK_LBRACKET);
        match(TK_RBRACKET);
        info.is_array = true;
    }
    return info;
}


static void c_gen_headers(FILE *fp) {
    fprintf(fp, "// Generated by Mylo Compiler\n");
    fprintf(fp, "#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n#include <math.h>\n");

    fprintf(fp, "\n// --- USER IMPORTS ---\n");
    for (int i = 0; i < c_header_count; i++) {
        if (c_headers[i][0] == '<') fprintf(fp, "#include %s\n", c_headers[i]);
        else fprintf(fp, "#include \"%s\"\n", c_headers[i]);
    }
    fprintf(fp, "#include \"vm.h\"\n#include \"mylolib.h\"\n\n");
}

static void c_gen_structs(FILE *fp) {
    fprintf(fp, "// --- GENERATED C STRUCTS ---\n");
    for (int i = 0; i < struct_count; i++) {
        fprintf(fp, "typedef struct { ");
        for (int j = 0; j < struct_defs[i].field_count; j++) {
            // FIX: VM storage is ALWAYS double (either a number or a pointer/ref)
            // We ignore type_id here for storage layout, as C needs to match the VM's 8-byte alignment.
            fprintf(fp, "double %s; ", struct_defs[i].fields[j]);
        }
        fprintf(fp, "} c_%s;\n", struct_defs[i].name);
    }
    fprintf(fp, "\n");
}

static void c_gen_type_name(FILE* fp, const char* type, bool is_return) {
    if (strcmp(type, "num") == 0) fprintf(fp, "double");
    else if (strcmp(type, "void") == 0) fprintf(fp, "void");
    else if (strcmp(type, "string") == 0 || strcmp(type, "str") == 0) fprintf(fp, "char*");
    else if (strcmp(type, "i32") == 0) fprintf(fp, "int");
    else if (strcmp(type, "i64") == 0) fprintf(fp, "long long");
    else if (strcmp(type, "f32") == 0) fprintf(fp, "float");
    else if (strcmp(type, "f64") == 0) fprintf(fp, "double");
    else if (strcmp(type, "i16") == 0) fprintf(fp, "short");
    else if (strcmp(type, "i8") == 0) fprintf(fp, "signed char");
    else if (strcmp(type, "u8") == 0 || strcmp(type, "byte") == 0) fprintf(fp, "unsigned char");
    else if (strcmp(type, "u16") == 0) fprintf(fp, "unsigned short");
    else if (strcmp(type, "u32") == 0) fprintf(fp, "unsigned int");
    else if (strcmp(type, "u64") == 0) fprintf(fp, "unsigned long long");
    else if (strcmp(type, "bool") == 0) fprintf(fp, "unsigned char");
    else if (strcmp(type, "bytes") == 0) fprintf(fp, "unsigned char*");
    else if (strstr(type, "[]")) {
        if (is_return) {
            fprintf(fp, "MyloReturn");
        } else {
            if (strstr(type, "byte") || strstr(type, "bool") || strstr(type, "u8")) fprintf(fp, "unsigned char*");
            else if (strstr(type, "i32")) fprintf(fp, "int*");
            else if (strstr(type, "i64") || strstr(type, "u64")) fprintf(fp, "long long*");
            else if (strstr(type, "f32")) fprintf(fp, "float*");
            else if (strstr(type, "f64")) fprintf(fp, "double*");
            else fprintf(fp, "void*");
        }
    }
    else if (strlen(type) > 0) fprintf(fp, "c_%s", type);
    else fprintf(fp, "MyloReturn");
}

static void c_gen_ffi_wrappers(FILE *fp) {
    for (int i = 0; i < ffi_count; i++) {
        c_gen_type_name(fp, ffi_blocks[i].return_type, true);
        fprintf(fp, " __mylo_user_%d(", i);
        // Added VM* argument to generated C functions for access
        fprintf(fp, "VM* vm");
        if (ffi_blocks[i].arg_count > 0) fprintf(fp, ", ");

        for (int a = 0; a < ffi_blocks[i].arg_count; a++) {
            char *type = ffi_blocks[i].args[a].type;
            c_gen_type_name(fp, type, false);
            if (strlen(type) > 0 && strcmp(type, "num") != 0 && !strstr(type, "[]") &&
                strcmp(type, "i32")!=0 && strcmp(type, "i64")!=0 && strcmp(type, "f32")!=0 && strcmp(type, "f64")!=0 &&
                strcmp(type, "i16")!=0 && strcmp(type, "i8")!=0 && strcmp(type, "u8")!=0 && strcmp(type, "u16")!=0 &&
                strcmp(type, "u32")!=0 && strcmp(type, "u64")!=0 &&
                strcmp(type, "bool")!=0 && strcmp(type, "byte")!=0 &&
                strcmp(type, "str")!=0 && strcmp(type, "string")!=0 && strcmp(type, "bytes")!=0) {
                fprintf(fp, "*");
            }
            fprintf(fp, " %s", ffi_blocks[i].args[a].name);
            if (a < ffi_blocks[i].arg_count - 1) fprintf(fp, ", ");
        }
        fprintf(fp, ") {\n%s\n}\n\n", ffi_blocks[i].code_body);
    }

    fprintf(fp, "// --- NATIVE WRAPPERS ---\n");
    for (int i = 0; i < ffi_count; i++) {
        fprintf(fp, "void __wrapper_%d(VM* vm) {\n", i);
        for (int a = ffi_blocks[i].arg_count - 1; a >= 0; a--) {
            fprintf(fp, "    double _raw_%s = vm_pop(vm);\n", ffi_blocks[i].args[a].name);
        }

        char *ret_type = ffi_blocks[i].return_type;
        if (strcmp(ret_type, "void") != 0) {
            c_gen_type_name(fp, ret_type, false);
            fprintf(fp, " res = ");
        }
        fprintf(fp, "__mylo_user_%d(vm", i);
        if (ffi_blocks[i].arg_count > 0) fprintf(fp, ", ");

        for (int a = 0; a < ffi_blocks[i].arg_count; a++) {
            char *type = ffi_blocks[i].args[a].type;
            char *name = ffi_blocks[i].args[a].name;
            if (strcmp(type, "str") == 0 || strcmp(type, "string") == 0) fprintf(
                fp, "vm->string_pool[(int)_raw_%s]", name);
            else if (strcmp(type, "num") == 0 || strcmp(type, "f64") == 0) fprintf(fp, "_raw_%s", name);
            else if (strcmp(type, "i32") == 0) fprintf(fp, "(int)_raw_%s", name);
            else if (strcmp(type, "i64") == 0) fprintf(fp, "(long long)_raw_%s", name);
            else if (strcmp(type, "f32") == 0) fprintf(fp, "(float)_raw_%s", name);
            else if (strcmp(type, "i16") == 0) fprintf(fp, "(short)_raw_%s", name);
            else if (strcmp(type, "i8") == 0) fprintf(fp, "(signed char)_raw_%s", name);
            else if (strcmp(type, "u8") == 0 || strcmp(type, "byte") == 0 || strcmp(type, "bool") == 0) fprintf(
                fp, "(unsigned char)_raw_%s", name);
            else if (strcmp(type, "u16") == 0) fprintf(fp, "(unsigned short)_raw_%s", name);
            else if (strcmp(type, "u32") == 0) fprintf(fp, "(unsigned int)_raw_%s", name);
            else if (strcmp(type, "u64") == 0) fprintf(fp, "(unsigned long long)_raw_%s", name);
            else if (strcmp(type, "bytes") == 0 || strcmp(type, "byte[]") == 0 || strcmp(type, "bool[]") == 0 || strcmp(type, "u8[]") == 0) fprintf(
                fp, "(unsigned char*)(vm_resolve_ptr(vm, _raw_%s) + HEAP_HEADER_ARRAY)", name);
            else if (strcmp(type, "i32[]") == 0) fprintf(fp, "(int*)(vm_resolve_ptr(vm, _raw_%s) + HEAP_HEADER_ARRAY)", name);
            else if (strcmp(type, "i64[]") == 0) fprintf(fp, "(long long*)(vm_resolve_ptr(vm, _raw_%s) + HEAP_HEADER_ARRAY)", name);
            else if (strcmp(type, "f32[]") == 0) fprintf(fp, "(float*)(vm_resolve_ptr(vm, _raw_%s) + HEAP_HEADER_ARRAY)", name);
            else if (strcmp(type, "f64[]") == 0) fprintf(fp, "(double*)(vm_resolve_ptr(vm, _raw_%s) + HEAP_HEADER_ARRAY)", name);
            else if (strstr(type, "[]")) fprintf(fp, "(void*)(vm_resolve_ptr(vm, _raw_%s) + HEAP_HEADER_ARRAY)", name);
            else fprintf(fp, "(c_%s*)(vm_resolve_ptr(vm, _raw_%s) + HEAP_HEADER_STRUCT)", type, name);
            if (a < ffi_blocks[i].arg_count - 1) fprintf(fp, ", ");
        }
        fprintf(fp, ");\n");

        if (strcmp(ret_type, "num") == 0 || strcmp(ret_type, "f64") == 0) fprintf(fp, "    vm_push(vm, res, T_NUM);\n");
        else if (strcmp(ret_type, "void") == 0) fprintf(fp, "    vm_push(vm, 0.0, T_NUM);\n");
        else if (strcmp(ret_type, "string") == 0 || strcmp(ret_type, "str") == 0) fprintf(
            fp, "    int id = make_string(vm, res);\n    vm_push(vm, (double)id, T_STR);\n");
        else if (strcmp(ret_type, "i32") == 0 || strcmp(ret_type, "i64") == 0 || strcmp(ret_type, "f32") == 0 ||
                 strcmp(ret_type, "i16") == 0 || strcmp(ret_type, "i8") == 0 || strcmp(ret_type, "u8") == 0 ||
                 strcmp(ret_type, "u16") == 0 || strcmp(ret_type, "u32") == 0 || strcmp(ret_type, "u64") == 0 ||
                 strcmp(ret_type, "byte") == 0 || strcmp(ret_type, "bool") == 0)
            fprintf(fp, "    vm_push(vm, (double)res, T_NUM);\n");
        else if (strlen(ret_type) > 0) {

            if (strstr(ret_type, "[]")) {
                fprintf(fp, "    vm_push(vm, res.value, res.type);\n");
            }
            else {
                int st_idx = -1;
                for (int s = 0; s < struct_count; s++) if (strcmp(struct_defs[s].name, ret_type) == 0) st_idx = s;
                if (st_idx != -1) {
                    fprintf(fp, "    double ptr = heap_alloc(vm, %d + HEAP_HEADER_STRUCT);\n", struct_defs[st_idx].field_count);
                    fprintf(fp, "    double* base = vm_resolve_ptr(vm, ptr);\n");
                    fprintf(fp, "    base[HEAP_OFFSET_TYPE] = %d.0;\n", st_idx);
                    for (int f = 0; f < struct_defs[st_idx].field_count; f++) fprintf(
                        fp, "    base[HEAP_HEADER_STRUCT + %d] = res.%s;\n", f, struct_defs[st_idx].fields[f]);
                    fprintf(fp, "    vm_push(vm, ptr, T_OBJ);\n");
                } else {
                    fprintf(fp, "    vm_push(vm, 0.0, T_OBJ);\n");
                }
            }

        } else fprintf(fp, "    vm_push(vm, res.value, res.type);\n");
        fprintf(fp, "}\n");
    }
}

void factor() {
    split_decrement();
    if (curr.type == TK_NUM) {
        int idx = make_const(compiling_vm, curr.val_float);
        emit(OP_PSH_NUM); emit(idx);
        match(TK_NUM);
    } else if (curr.type == TK_STR) {
        int id = make_string(compiling_vm, curr.text);
        emit(OP_PSH_STR); emit(id);
        match(TK_STR);
    } else if (curr.type == TK_TRUE) {
        emit(OP_PSH_NUM); emit(make_const(compiling_vm, 1.0));
        match(TK_TRUE);
    } else if (curr.type == TK_FALSE) {
        emit(OP_PSH_NUM); emit(make_const(compiling_vm, 0.0));
        match(TK_FALSE);
    } else if (curr.type == TK_MINUS) {
        match(TK_MINUS);
        if (curr.type == TK_NUM) {
            int idx = make_const(compiling_vm, -curr.val_float);
            emit(OP_PSH_NUM); emit(idx);
            match(TK_NUM);
        } else {
            emit(OP_PSH_NUM); emit(make_const(compiling_vm, 0.0));
            factor();
            emit(OP_SUB);
        }
    } else if (curr.type == TK_LBRACKET) {
        match(TK_LBRACKET);
        int count = 0;
        bool is_single_range = false;
        if (curr.type != TK_RBRACKET) {
            expression(); count++;
            if (count == 1 && curr.type == TK_RBRACKET && last_expr_was_range) {
                is_single_range = true;
            }
            while (curr.type == TK_COMMA) { match(TK_COMMA); expression(); count++; }
        }
        match(TK_RBRACKET);
        if (!is_single_range) {
            emit(OP_ARR); emit(count);
        }
        last_expr_was_range = false;
    } else if (curr.type == TK_LBRACE) {
        char *safe_src = src; Token safe_curr = curr; int safe_line = line;
        match(TK_LBRACE);
        bool is_map = (curr.type == TK_STR || curr.type == TK_RBRACE);
        src = safe_src; curr = safe_curr; line = safe_line;
        if (is_map) parse_map_literal();
        else {
            match(TK_LBRACE);
            char first_field[MAX_IDENTIFIER]; strcpy(first_field, curr.text);
            src = safe_src; curr = safe_curr; line = safe_line;
            int st_idx = -1;
            for (int s = 0; s < struct_count; s++) {
                if (find_field(s, first_field) != -1) { st_idx = s; break; }
            }
            if (st_idx != -1) parse_struct_literal(st_idx);
            else error("Could not infer struct type from field '%s'", first_field);
        }
    } else if (curr.type == TK_ID && strcmp(curr.text, "C") == 0) {
        match(TK_ID);
        int ffi_idx = next_ffi_index();
        ffi_blocks[ffi_idx].id = ffi_idx;
        ffi_blocks[ffi_idx].c_symbol_name[0] = '\0';
        ffi_blocks[ffi_idx].func_name[0] = '\0';
        ffi_blocks[ffi_idx].arg_count = 0;
        ffi_blocks[ffi_idx].return_type[0] = '\0';
        ffi_blocks[ffi_idx].native_symbol = NULL;
        ffi_blocks[ffi_idx].is_bound = false;
        ffi_blocks[ffi_idx].is_cfn = false;

        if (curr.type == TK_LPAREN) {
            match(TK_LPAREN);
            while (curr.type != TK_RPAREN) {
                if (ffi_blocks[ffi_idx].arg_count >= MAX_FFI_ARGS) mylo_exit(1);
                strcpy(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].name, curr.text);
                match(TK_ID);
                if (curr.type == TK_COLON) {
                    match(TK_COLON);
                    if (curr.type == TK_TYPE_DEF) {
                        strcpy(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].type, curr.text);
                        match(TK_TYPE_DEF);
                    } else {
                        strcpy(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].type, curr.text);
                        match(TK_ID);
                    }
                    if (curr.type == TK_LBRACKET) {
                        match(TK_LBRACKET); match(TK_RBRACKET);
                        strcat(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].type, "[]");
                    }
                } else strcpy(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].type, "num");
                match(TK_EQ_ASSIGN);
                expression();
                ffi_blocks[ffi_idx].arg_count++;
                if (curr.type == TK_COMMA) match(TK_COMMA);
            }
            match(TK_RPAREN);
        }

        match(TK_ARROW);
        if (curr.type == TK_TYPE_DEF) {
            strcpy(ffi_blocks[ffi_idx].return_type, curr.text);
            match(TK_TYPE_DEF);
        } else {
            strcpy(ffi_blocks[ffi_idx].return_type, curr.text);
            match(TK_ID);
        }

        if (curr.type == TK_LBRACKET) {
            match(TK_LBRACKET);
            match(TK_RBRACKET);
            strcat(ffi_blocks[ffi_idx].return_type, "[]");
        }

        if (curr.type != TK_LBRACE) mylo_exit(1);
        char *start = src + 1;
        int braces = 1;
        char *end = start;
        while (*end && braces > 0) {
            if (*end == '{') braces++;
            if (*end == '}') braces--;
            if (*end == '\n') line++;
            if (braces > 0) end++;
        }
        int len = (int) (end - start);
        if (len >= MAX_C_BLOCK_SIZE) len = MAX_C_BLOCK_SIZE - 1;
        strncpy(ffi_blocks[ffi_idx].code_body, start, len);
        ffi_blocks[ffi_idx].code_body[len] = '\0';
        src = end + 1;
        next_token();
        emit(OP_NATIVE);
        int std_count = 0;
        while (std_library[std_count].name != NULL) std_count++;
        emit(std_count + ffi_idx);
    }     
    
    else if (curr.type == TK_FSTR) {
        int empty_id = make_string(compiling_vm, "");
        emit(OP_PSH_STR); emit(empty_id);
        
        // --- THE FIX: Isolate the string so recursive tokenization doesn't corrupt it ---
        char safe_fstr[MAX_STRING_LENGTH];
        strncpy(safe_fstr, curr.text, MAX_STRING_LENGTH);
        safe_fstr[MAX_STRING_LENGTH - 1] = '\0';
        
        char *raw = safe_fstr; 
        char *ptr = raw; 
        char *start = ptr;
        // --------------------------------------------------------------------------------
        
        while (*ptr) {
            if (*ptr == '{') {
                if (ptr > start) {
                    char chunk[MAX_STRING_LENGTH]; int len = (int) (ptr - start);
                    if (len >= MAX_STRING_LENGTH) len = MAX_STRING_LENGTH - 1;
                    strncpy(chunk, start, len); chunk[len] = '\0';
                    char unesc[MAX_STRING_LENGTH];
                    unescape_string(unesc, chunk, MAX_STRING_LENGTH);
                    int id = make_string(compiling_vm, unesc); emit(OP_PSH_STR); emit(id); emit(OP_CAT);
                }
                ptr++; char *expr_start = ptr;
                while (*ptr && *ptr != '}') ptr++;
                if (*ptr == '}') {
                    char expr_code[256]; int len = (int) (ptr - expr_start);
                    if (len >= 256) len = 255;
                    strncpy(expr_code, expr_start, len); expr_code[len] = '\0';
                    char *old_src = src; Token old_token = curr; int old_line = line;
                    // An error shows the code around it, which is now this copy.
                    char *old_start = current_file_start;
                    current_file_start = expr_code;

                    src = expr_code; next_token(); expression();
                    reject_compound_op();

                    current_file_start = old_start;
                    src = old_src; curr = old_token; line = old_line;
                    emit(OP_CAT);
                    ptr++; start = ptr;
                }
            } else ptr++;
        }
        if (ptr > start) {
            char chunk[MAX_STRING_LENGTH]; int len = (int) (ptr - start);
            if (len >= MAX_STRING_LENGTH) len = MAX_STRING_LENGTH - 1;
            strncpy(chunk, start, len); chunk[len] = '\0';
            char unesc[MAX_STRING_LENGTH];
            unescape_string(unesc, chunk, MAX_STRING_LENGTH);
            int id = make_string(compiling_vm, unesc); emit(OP_PSH_STR); emit(id); emit(OP_CAT);
        }
        match(TK_FSTR);

    } else if (curr.type == TK_BSTR) {
        int id = make_string(compiling_vm, curr.text);
        emit(OP_PSH_STR); emit(id); emit(OP_MK_BYTES);
        match(TK_BSTR);
    } else if (curr.type == TK_ID || curr.type == TK_TYPE_DEF) {
        Token start_token = curr;
        char name[MAX_IDENTIFIER];
        parse_namespaced_id(name);

        int enum_val = find_enum_val(name);
        if (enum_val != -1) {
            char type_name[MAX_IDENTIFIER];
            char short_name[MAX_IDENTIFIER];

            // Extract the Type name and Member name (e.g., "Foo" and "bar" from "Foo_bar")
            char* underscore_pos = strchr(name, '_');
            if (underscore_pos) {
                int type_len = underscore_pos - name;
                strncpy(type_name, name, type_len);
                type_name[type_len] = '\0';
                strcpy(short_name, underscore_pos + 1);
            } else {
                // Fallback just in case
                strcpy(type_name, "unknown");
                strcpy(short_name, name);
            }

            // Get String IDs for both
            int type_str_id = make_string(compiling_vm, type_name);
            int member_str_id = make_string(compiling_vm, short_name);

            // Pack the Type ID, Member ID, and Integer value into a single 64-bit unsigned long long (using 48 bits)
            unsigned long long packed = ((unsigned long long)type_str_id << 32) |
                                        ((unsigned long long)member_str_id << 16) |
                                        (enum_val & 0xFFFF);

            int idx = make_const(compiling_vm, (double)packed);
            emit(OP_PSH_ENUM);
            emit(idx);
            return;
        }
        if (curr.type == TK_LPAREN) {
            match(TK_LPAREN);
            int arg_count = 0;
            if (curr.type != TK_RPAREN) {
                expression(); arg_count++;
                while (curr.type == TK_COMMA) { match(TK_COMMA); expression(); arg_count++; }
            }
            match(TK_RPAREN);
            int faddr = find_func(name);
            if (faddr != -1) { emit(OP_CALL); emit(faddr); emit(arg_count); return; }
            int std_idx = find_stdlib_func(name);
            if (std_idx != -1) {
                if (std_library[std_idx].arg_count != arg_count) error("StdLib function '%s' expects %d args", name, std_library[std_idx].arg_count);
                emit(OP_NATIVE); emit(std_idx); return;
            }

            int cfn_idx = find_cfn(name);
            if (cfn_idx != -1) {
                if (ffi_blocks[cfn_idx].arg_count != arg_count) error("CFN function '%s' expects %d args", name, ffi_blocks[cfn_idx].arg_count);
                int std_count = 0;
                while (std_library[std_count].name != NULL) std_count++;
                emit(OP_NATIVE); emit(std_count + cfn_idx); return;
            }

            char m[MAX_IDENTIFIER * 2]; get_mangled_name(m, name);
            faddr = find_func(m);
            if (faddr != -1) { emit(OP_CALL); emit(faddr); emit(arg_count); return; }
            curr = start_token; error("Undefined function '%s'", name);
        } else {
            int loc = find_local(name); int type_id = -1; bool is_array = false;
            if (loc != -1) {
                emit(OP_LVAR); emit(locals[loc].offset); type_id = locals[loc].type_id; is_array = locals[loc].is_array;
            } else {
                int glob = find_global(name);
                if (glob == -1) { char m[MAX_IDENTIFIER * 2]; get_mangled_name(m, name); glob = find_global(m); }
                if (glob == -1) error("Undefined var '%s'", name);
                emit(OP_GET); emit(globals[glob].addr); type_id = globals[glob].type_id; is_array = globals[glob].is_array;
            }
            while (curr.type == TK_DOT || curr.type == TK_LBRACKET) {
                if (curr.type == TK_DOT) {
                    match(TK_DOT); char f[MAX_IDENTIFIER]; strcpy(f, curr.text); match(TK_ID);

                    if (type_id < 0) error("Accessing member '%s' of untyped/primitive var.", f);

                    int offset = find_field(type_id, f);
                    if (offset == -1) {
                        int method_idx = find_method(type_id, f);
                        if (method_idx != -1) {
                            if (curr.type != TK_LPAREN) error("Method '%s' must be called", f);
                            match(TK_LPAREN);
                            int arg_count = 1; // 'self' is implicitly pushed by the previous emit(OP_LVAR) or emit(OP_GET)
                            if (curr.type != TK_RPAREN) {
                                expression(); arg_count++;
                                while (curr.type == TK_COMMA) { match(TK_COMMA); expression(); arg_count++; }
                            }
                            match(TK_RPAREN);
                            char full_name[MAX_IDENTIFIER * 2];
                            sprintf(full_name, "%s_%s", struct_defs[type_id].name, f);
                            int faddr = find_func(full_name);
                            if (faddr == -1) error("Undefined method '%s'", full_name);
                            emit(OP_CALL); emit(faddr); emit(arg_count);
                            type_id = -1; // Methods don't have statically typed return values right now
                            continue;
                        }
                        error("Struct '%s' has no field or method '%s'", struct_defs[type_id].name, f);
                    }
                    int field_type = struct_defs[type_id].field_types[offset];
                    emit(OP_HGET); emit(offset); emit(type_id);
                    type_id = field_type; // Propagate the type of the field to the next iteration
                } else if (curr.type == TK_LBRACKET) {
                    match(TK_LBRACKET); expression();
                    if (curr.type == TK_COLON) { match(TK_COLON); expression(); match(TK_RBRACKET); emit(OP_SLICE); }
                    else { match(TK_RBRACKET); emit(OP_AGET); if (is_array) is_array = false; else type_id = -1; }
                }
            }
        }
    } else if (curr.type == TK_LPAREN) {
        match(TK_LPAREN); expression(); match(TK_RPAREN);
    } else {
        reject_compound_op();
        error("Unexpected token '%s' in expression", curr.text);
    }
}


void term() {
    factor();
    while (curr.type == TK_MUL || curr.type == TK_DIV || curr.type == TK_MOD_OP) {
        MyloTokenType op = curr.type;
        next_token();
        factor();
        switch (op) {
            case TK_MUL: emit(OP_MUL);
                break;
            case TK_DIV: emit(OP_DIV);
                break;
            case TK_MOD_OP: emit(OP_MOD);
                break;
            default: break;
        }
    }
}

void additive_expr() {
    term(); // Parses multiplication/division first
    while (split_decrement(), curr.type == TK_PLUS || curr.type == TK_MINUS) {
        MyloTokenType op = curr.type;
        next_token();
        term();
        switch (op) {
            case TK_PLUS:
                // The VM's exec_math_op already checks if the
                // operands are T_STR and performs concatenation.
                emit(OP_ADD);
                break;
            case TK_MINUS:
                emit(OP_SUB);
                break;
            default: break;
        }
    }
}

void relation_expr() {
    range_expr();
    while (curr.type >= TK_LT && curr.type <= TK_NEQ) {
        last_expr_was_range = false;
        MyloTokenType op = curr.type;
        next_token();
        range_expr();
        switch (op) {
            case TK_LT: emit(OP_LT);
                break;
            case TK_GT: emit(OP_GT);
                break;
            case TK_LE: emit(OP_LE);
                break;
            case TK_GE: emit(OP_GE);
                break;
            case TK_EQ: emit(OP_EQ);
                break;
            case TK_NEQ: emit(OP_NEQ);
                break;
            default: break;
        }
    }
}

void range_expr() {
    additive_expr();
    if (curr.type == TK_RANGE) {
        match(TK_RANGE);
        additive_expr();
        emit(OP_RANGE);
        last_expr_was_range = true;
    } else {
        last_expr_was_range = false;
    }
}
// && and || skip the right side when the left one settles it, and always give 1 or 0.
// Every side jumps to the same place when it settles the answer. Until that address is known,
// each jump holds the position of the one before it, starting from -1.
static void finish_logic_chain(int chain, double settled) {
    if (chain == -1) return; // There was no operator.
    emit(OP_PSH_NUM); emit(make_const(compiling_vm, 1.0 - settled));
    emit(OP_JMP);
    int end = compiling_vm->code_size;
    emit(0);
    while (chain != -1) {
        int previous = compiling_vm->bytecode[chain];
        compiling_vm->bytecode[chain] = compiling_vm->code_size;
        chain = previous;
    }
    emit(OP_PSH_NUM); emit(make_const(compiling_vm, settled));
    compiling_vm->bytecode[end] = compiling_vm->code_size;
}

static int add_to_logic_chain(int chain, int jump_op) {
    emit(jump_op);
    emit(chain);
    return compiling_vm->code_size - 1;
}

void logic_and_expr() {
    relation_expr();
    int chain = -1;
    while (curr.type == TK_AND) {
        if (chain == -1) chain = add_to_logic_chain(chain, OP_JZ);
        match(TK_AND);
        relation_expr();
        last_expr_was_range = false;
        chain = add_to_logic_chain(chain, OP_JZ);
    }
    finish_logic_chain(chain, 0.0);
}

void logic_or_expr() {
    logic_and_expr();
    int chain = -1;
    while (curr.type == TK_OR) {
        if (chain == -1) chain = add_to_logic_chain(chain, OP_JNZ);
        match(TK_OR);
        logic_and_expr();
        last_expr_was_range = false;
        chain = add_to_logic_chain(chain, OP_JNZ);
    }
    finish_logic_chain(chain, 1.0);
}

void expression() {
    logic_or_expr();
    if (curr.type == TK_QUESTION) {
        match(TK_QUESTION);
        emit(OP_JZ);
        int p1 = compiling_vm->code_size;
        emit(0);
        expression();
        emit(OP_JMP);
        int p2 = compiling_vm->code_size;
        emit(0);
        compiling_vm->bytecode[p1] = compiling_vm->code_size;
        match(TK_ELSE);
        expression();
        compiling_vm->bytecode[p2] = compiling_vm->code_size;
    }
}

#define EMIT_SET(is_loc, addr) if(is_loc) { emit(OP_SVAR); emit(addr); } else { emit(OP_SET); emit(addr); }
#define EMIT_GET(is_loc, addr) if(is_loc) { emit(OP_LVAR); emit(addr); } else { emit(OP_GET); emit(addr); }

int alloc_var(bool is_loc, char *name, int type_id, bool is_array) {
    if (is_loc) {
        if (name) {
            for (int i = 0; i < local_count; i++) {
                if (strcmp(locals[i].name, name) == 0 && locals[i].scope_depth == current_scope_depth) {
                    error("Redefinition of '%s' in the same scope", name);
                }
            }
            strcpy(locals[local_count].name, name);
        } else {
            locals[local_count].name[0] = '\0';
        }
        locals[local_count].offset = local_count;
        locals[local_count].type_id = type_id;
        locals[local_count].is_array = is_array;
        locals[local_count].scope_depth = current_scope_depth;
        if (debug_symbol_count < MAX_DEBUG_SYMBOLS) {
            if (name) strcpy(debug_symbols[debug_symbol_count].name, name);
            debug_symbols[debug_symbol_count].stack_offset = local_count;
            debug_symbols[debug_symbol_count].start_ip = compiling_vm ? compiling_vm->code_size : 0;
            debug_symbols[debug_symbol_count].end_ip = -1;
            debug_symbol_count++;
        }
        return local_count++;
    }

    char m[MAX_IDENTIFIER * 2];
    get_mangled_name(m, name);

    for (int i = 0; i < global_count; i++) {
        if (strcmp(globals[i].name, m) == 0 && globals[i].scope_depth == current_scope_depth) {
            error("Redefinition of '%s' in the same scope", name);
        }
    }

    if (name) strcpy(globals[global_count].name, m);
    globals[global_count].addr = global_count;
    globals[global_count].type_id = type_id;
    globals[global_count].is_array = is_array;
    globals[global_count].scope_depth = current_scope_depth;

    if (global_count >= max_global_count) max_global_count = global_count + 1;

    if (global_count < MAX_GLOBALS) {
        if (name) strcpy(global_debug_symbols[global_count].name, m);
        global_debug_symbols[global_count].addr = global_count;
        global_debug_symbols[global_count].start_ip = compiling_vm ? compiling_vm->code_size : 0;
        global_debug_symbols[global_count].end_ip = -1;
        global_debug_symbols[global_count].scope_depth = current_scope_depth;
    }

    return global_count++;
}

static void close_scope_debug_symbols(int saved_local_count, int depth) {
    if (compiling_vm) {
        int ip = compiling_vm->code_size;
        for (int i = 0; i < max_global_count; i++) {
            if (global_debug_symbols[i].end_ip == -1 && global_debug_symbols[i].scope_depth >= depth) {
                global_debug_symbols[i].end_ip = ip;
            }
        }
        for (int i = 0; i < debug_symbol_count; i++) {
            if (debug_symbols[i].end_ip == -1 && debug_symbols[i].stack_offset >= saved_local_count) {
                debug_symbols[i].end_ip = ip;
            }
        }
    }
}

int get_var_addr(char *n, bool is_local, int explicit_type) {
    if (is_local) {
        int loc = find_local(n);
        if (loc != -1) return loc;
        emit(OP_PSH_NUM);
        emit(make_const(compiling_vm, 0.0));
        return alloc_var(true, n, explicit_type, false);
    } else {
        char m[MAX_IDENTIFIER * 2];
        get_mangled_name(m, n);
        int glob = find_global(m);
        if (glob != -1) return glob;
        return alloc_var(false, n, explicit_type, false);
    }
}

static void parse_region() {
    match(TK_REGION);
    char name[MAX_IDENTIFIER];
    name[0] = '\0';
    if (curr.type == TK_ID) {
        strcpy(name, curr.text);
        match(TK_ID);
    }

    if (curr.type == TK_LBRACE) {
        match(TK_LBRACE);
        emit(OP_NEW_ARENA);

        int saved_local_count = local_count;
        int saved_global_count = global_count;
        bool is_local_scope = inside_function;

        emit(OP_SCOPE_ENTER);
        current_scope_depth++;

        while (curr.type != TK_RBRACE && curr.type != TK_EOF) statement();

        close_scope_debug_symbols(saved_local_count, current_scope_depth);

        if (is_local_scope) {
            int vars_to_pop = local_count - saved_local_count;
            for (int k = 0; k < vars_to_pop; k++) emit(OP_POP);
            local_count = saved_local_count;
        } else {
            global_count = saved_global_count;
        }

        emit(OP_SCOPE_EXIT);
        current_scope_depth--;
        match(TK_RBRACE);

        emit(OP_DEL_ARENA);
    } else {
        if (name[0] == '\0') {
            error("Expected region name");
        }
        emit(OP_NEW_ARENA_PUSH);
        int var_idx = alloc_var(inside_function, name, TYPE_ANY, false);
        if (inside_function) {
            emit(OP_SVAR); emit(locals[var_idx].offset);
        } else {
            emit(OP_SET); emit(globals[var_idx].addr);
        }
        register_compiler_region(name, var_idx, inside_function);
    }
}

static void parse_print() {
    match(TK_PRINT);
    match(TK_LPAREN);
    expression();

    match(TK_RPAREN);
    emit(OP_PRN);
}

static void parse_c_block_stmt() {
    match(TK_ID);
    int ffi_idx = next_ffi_index();
    ffi_blocks[ffi_idx].id = ffi_idx; 
    ffi_blocks[ffi_idx].c_symbol_name[0] = '\0';
    ffi_blocks[ffi_idx].func_name[0] = '\0';
    ffi_blocks[ffi_idx].arg_count = 0;
    strcpy(ffi_blocks[ffi_idx].return_type, "void");
    ffi_blocks[ffi_idx].native_symbol = NULL;
    ffi_blocks[ffi_idx].is_bound = false;
    ffi_blocks[ffi_idx].is_cfn = false;

    if (curr.type == TK_LPAREN) {
        match(TK_LPAREN);
        while (curr.type != TK_RPAREN) {
            if (ffi_blocks[ffi_idx].arg_count >= MAX_FFI_ARGS) mylo_exit(1);
            strcpy(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].name, curr.text);
            match(TK_ID);
            if (curr.type == TK_COLON) {
                match(TK_COLON);
                if (curr.type == TK_TYPE_DEF) {
                    strcpy(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].type, curr.text);
                    match(TK_TYPE_DEF);
                } else {
                    strcpy(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].type, curr.text);
                    match(TK_ID);
                }
                if (curr.type == TK_LBRACKET) {
                     match(TK_LBRACKET); match(TK_RBRACKET);
                     strcat(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].type, "[]");
                }
            } else strcpy(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].type, "num");
            match(TK_EQ_ASSIGN);
            expression();
            ffi_blocks[ffi_idx].arg_count++;
            if (curr.type == TK_COMMA) match(TK_COMMA);
        }
        match(TK_RPAREN);
    }

    if (curr.type == TK_ARROW) {
        match(TK_ARROW);
        if (curr.type == TK_TYPE_DEF) {
            strcpy(ffi_blocks[ffi_idx].return_type, curr.text);
            match(TK_TYPE_DEF);
        } else {
            strcpy(ffi_blocks[ffi_idx].return_type, curr.text);
            match(TK_ID);
        }

        if (curr.type == TK_LBRACKET) {
            match(TK_LBRACKET);
            match(TK_RBRACKET);
            strcat(ffi_blocks[ffi_idx].return_type, "[]");
        }
    }

    if (curr.type != TK_LBRACE) error("Expected '{'");

    char *start = src + 1;
    int braces = 1;
    char *end = start;
    while (*end && braces > 0) {
        if (*end == '{') braces++;
        if (*end == '}') braces--;
        if (*end == '\n') line++;
        if (braces > 0) end++;
    }
    int len = (int) (end - start);
    if (len >= MAX_C_BLOCK_SIZE) len = MAX_C_BLOCK_SIZE - 1;
    strncpy(ffi_blocks[ffi_idx].code_body, start, len);
    ffi_blocks[ffi_idx].code_body[len] = '\0';
    src = end + 1;
    next_token();
    emit(OP_NATIVE);
    int std_count = 0;
    while (std_library[std_count].name != NULL) std_count++;
    emit(std_count + ffi_idx);
    emit(OP_POP);
}
static void parse_import() {
    match(TK_IMPORT);
    if (curr.type == TK_ID && strcmp(curr.text, "native") == 0) {
        match(TK_ID);
        if (curr.type != TK_STR) error("Expected filename");
        char filename[MAX_STRING_LENGTH];
        strcpy(filename, curr.text);
        match(TK_STR);

        int std_count = 0;
        while (std_library[std_count].name != NULL) std_count++;
        int start_ffi_index = ffi_count;

        char *c = read_file(filename);
        char resolved_path[2048];
        strcpy(resolved_path, filename); // Track true location for .so loading

        // 1. Check relative to current_file_dir (e.g. if script is in ../modules/pixel_window/)
        if (!c && strcmp(current_file_dir, ".") != 0) {
            char tmp[2048];
            snprintf(tmp, sizeof(tmp), "%s/%s", current_file_dir, filename);
            c = read_file(tmp);
            if (c) strcpy(resolved_path, tmp);
        }

        // 2. Check module_path entries
        if (!c) {
            for (int i = 0; i < search_path_count; i++) {
                char tmp[MAX_STRING_LENGTH];
                snprintf(tmp, sizeof(tmp), "%s/%s", search_paths[i], filename);
                c = read_file(tmp);
                if (c) { strcpy(resolved_path, tmp); break; }
            }
        }

        // 3. Recursive search in `<exe_dir>/modules/`
        if (!c) {
            char modules_path[2048];
            snprintf(modules_path, sizeof(modules_path), "%s/modules", mylo_exe_dir);
            char* found_path = find_file_recursive(modules_path, filename);
            if (found_path) {
                c = read_file(found_path);
                strcpy(resolved_path, found_path);
            }
        }

        // 4. Recursive search in `<exe_dir>/../modules/` (e.g. when executing from build/)
        if (!c) {
            char modules_path[2048];
            snprintf(modules_path, sizeof(modules_path), "%s/../modules", mylo_exe_dir);
            char* found_path = find_file_recursive(modules_path, filename);
            if (found_path) {
                c = read_file(found_path);
                strcpy(resolved_path, found_path);
            }
        }

        if (!c) error("Cannot find native import '%s'", filename);
        canonical_path(resolved_path, sizeof(resolved_path));
        for (int i = 0; i < imported_file_count; i++) {
            if (strcmp(imported_files[i], resolved_path) == 0 || strcmp(imported_files[i], filename) == 0) {
                free(c);
                return;
            }
        }
        if (imported_file_count < 1024) {
            snprintf(imported_files[imported_file_count++], MAX_STRING_LENGTH, "%s", resolved_path);
        }
        char old_dir[sizeof(current_file_dir)];
        memcpy(old_dir, current_file_dir, sizeof(old_dir));
        get_executable_dir(current_file_dir, sizeof(current_file_dir), resolved_path);
        parse_imported_file(c, resolved_path);
        strcpy(current_file_dir, old_dir);

        if (!MyloConfig.build_mode) {
            int added_natives = ffi_count - start_ffi_index;
            bool all_bound = (added_natives > 0);
            for (int i = start_ffi_index; i < ffi_count; i++) {
                if (!ffi_blocks[i].is_bound) {
                    all_bound = false;
                    break;
                }
            }

            if (!all_bound) {
                char lib_name[MAX_STRING_LENGTH];

                // Use the fully resolved path so the .so file is located properly!
                get_lib_name(lib_name, resolved_path);

                void *lib = load_library(lib_name);
                if (!lib) {
                    if (!MyloConfig.debug_mode) fprintf(stderr, "Mylo: Loading Native Module '%s'...\n", lib_name);
                    error("Could not load native binary '%s'", lib_name);
                } else {
                    if (!MyloConfig.debug_mode) fprintf(stderr, "Mylo: Loading Native Module '%s'...\n", lib_name);
                    typedef void (*BindFunc)(VM *, int, MyloAPI *);
                    BindFunc binder = (BindFunc) get_symbol(lib, "mylo_bind_lib");
                    if (!binder) {
                        for (int i = start_ffi_index; i < ffi_count; i++) {
                            if (ffi_blocks[i].is_cfn && !ffi_blocks[i].is_bound) {
                                void *sym = get_symbol(lib, ffi_blocks[i].c_symbol_name);
                                if (!sym && strcmp(ffi_blocks[i].func_name, ffi_blocks[i].c_symbol_name) != 0) {
                                    sym = get_symbol(lib, ffi_blocks[i].func_name);
                                }
                                if (sym) {
                                    ffi_blocks[i].native_symbol = sym;
                                    ffi_blocks[i].is_bound = true;
                                    bound_ffi_count++;
                                    if (compiling_vm) {
                                        compiling_vm->natives[std_count + i] = dynamic_cfn_invoker;
                                    }
                                }
                            }
                        }
                        all_bound = (added_natives > 0);
                        for (int i = start_ffi_index; i < ffi_count; i++) {
                            if (!ffi_blocks[i].is_bound) {
                                all_bound = false;
                                break;
                            }
                        }
                        if (!all_bound) error("Native module '%s' invalid", lib_name);
                    } else {
                        MyloAPI api;
                        api.push = vm_push;
                        api.pop = vm_pop;
                        api.make_string = make_string;
                        api.heap_alloc = heap_alloc;
                        api.resolve_ptr = vm_resolve_ptr;
                        api.store_copy = vm_store_copy;
                        api.store_ptr = vm_store_ptr;
                        api.get_ref = vm_get_ref;
                        api.free_ref = vm_free_ref;
                        api.natives_array = compiling_vm->natives;
                        api.string_pool = compiling_vm->string_pool;
                        api.find_function = vm_find_function;
                        api.exec_vm_from = run_vm_from;

                        binder(compiling_vm, std_count + start_ffi_index, &api);
                        bound_ffi_count += added_natives;
                    }

                    if (compiling_vm && compiling_vm->dependency_count < MAX_DEPENDENCIES) {
                        Dependency* dep = &compiling_vm->dependencies[compiling_vm->dependency_count++];

                        // FIX: Strip directories so we only embed the base filename into the bundle
                        char clean_lib_name[MAX_STRING_LENGTH];
                        char* slash = strrchr(filename, '/');
                        char* backslash = strrchr(filename, '\\');
                        char* base_filename = (slash > backslash) ? slash + 1 : (backslash ? backslash + 1 : filename);
                        get_lib_name(clean_lib_name, base_filename);
                        strcpy(dep->name, clean_lib_name);
                        dep->start_index = std_count + start_ffi_index;
                    }
                }
            }
        }
    }
    else if (curr.type == TK_ID && strcmp(curr.text, "C") == 0) {
        match(TK_ID);
        if (curr.type == TK_STR) {
            if (c_header_count < MAX_C_HEADERS) strcpy(c_headers[c_header_count++], curr.text);
            match(TK_STR);
            return;
        }
        int ffi_idx = next_ffi_index();
        ffi_blocks[ffi_idx].id = ffi_idx;
        ffi_blocks[ffi_idx].c_symbol_name[0] = '\0';
        ffi_blocks[ffi_idx].func_name[0] = '\0';
        ffi_blocks[ffi_idx].arg_count = 0;
        strcpy(ffi_blocks[ffi_idx].return_type, "void");
        ffi_blocks[ffi_idx].native_symbol = NULL;
        ffi_blocks[ffi_idx].is_bound = false;
        ffi_blocks[ffi_idx].is_cfn = false;
        if (curr.type == TK_LPAREN) {
            match(TK_LPAREN);
            while (curr.type != TK_RPAREN) {
                if (ffi_blocks[ffi_idx].arg_count >= MAX_FFI_ARGS) mylo_exit(1);
                strcpy(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].name, curr.text);
                match(TK_ID);
                if (curr.type == TK_COLON) {
                    match(TK_COLON);
                    if (curr.type == TK_TYPE_DEF) {
                        strcpy(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].type, curr.text);
                        match(TK_TYPE_DEF);
                    } else {
                        strcpy(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].type, curr.text);
                        match(TK_ID);
                    }
                    if (curr.type == TK_LBRACKET) {
                         match(TK_LBRACKET); match(TK_RBRACKET);
                         strcat(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].type, "[]");
                    }
                } else strcpy(ffi_blocks[ffi_idx].args[ffi_blocks[ffi_idx].arg_count].type, "num");
                match(TK_EQ_ASSIGN);
                expression();
                ffi_blocks[ffi_idx].arg_count++;
                if (curr.type == TK_COMMA) match(TK_COMMA);
            }
            match(TK_RPAREN);
        }
        if (curr.type == TK_ARROW) {
            match(TK_ARROW);
            if (curr.type == TK_TYPE_DEF) {
                 strcpy(ffi_blocks[ffi_idx].return_type, curr.text);
                 match(TK_TYPE_DEF);
            } else {
                 strcpy(ffi_blocks[ffi_idx].return_type, curr.text);
                 match(TK_ID);
            }
        }
        if (curr.type != TK_LBRACE) error("Expected '{'");
        char *start = src + 1;
        int braces = 1;
        char *end = start;
        while (*end && braces > 0) {
            if (*end == '{') braces++;
            if (*end == '}') braces--;
            if (*end == '\n') line++;
            if (braces > 0) end++;
        }
        int len = (int) (end - start);
        if (len >= MAX_C_BLOCK_SIZE) len = MAX_C_BLOCK_SIZE - 1;
        strncpy(ffi_blocks[ffi_idx].code_body, start, len);
        ffi_blocks[ffi_idx].code_body[len] = '\0';
        src = end + 1;
        next_token();
        emit(OP_NATIVE);
        int std_count = 0;
        while (std_library[std_count].name != NULL) std_count++;
        emit(std_count + ffi_idx);
        emit(OP_POP);
    }
    else {
        char f[MAX_STRING_LENGTH];
        strcpy(f, curr.text);
        match(TK_STR);

        char *c = read_file(f);

        char resolved_path[2048];
        strcpy(resolved_path, f);

        // 1. Check relative to current_file_dir (e.g. if script is in ../modules/pixel_window/)
        if (!c && strcmp(current_file_dir, ".") != 0) {
            char tmp[2048];
            snprintf(tmp, sizeof(tmp), "%s/%s", current_file_dir, f);
            c = read_file(tmp);
            if (c) strcpy(resolved_path, tmp);
        }

        // 2. Check module_path entries
        if (!c) {
            for (int i = 0; i < search_path_count; i++) {
                char tmp[MAX_STRING_LENGTH];
                snprintf(tmp, sizeof(tmp), "%s/%s", search_paths[i], f);
                c = read_file(tmp);
                if (c) { strcpy(resolved_path, tmp); break; }
            }
        }

        // 3. Recursive search in `<exe_dir>/modules/`
        if (!c) {
            char modules_path[2048];
            snprintf(modules_path, sizeof(modules_path), "%s/modules", mylo_exe_dir);
            char* found_path = find_file_recursive(modules_path, f);
            if (found_path) {
                c = read_file(found_path);
                strcpy(resolved_path, found_path);
            }
        }

        // 4. Recursive search in `<exe_dir>/../modules/` (e.g. when executing from build/)
        if (!c) {
            char modules_path[2048];
            snprintf(modules_path, sizeof(modules_path), "%s/../modules", mylo_exe_dir);
            char* found_path = find_file_recursive(modules_path, f);
            if (found_path) {
                c = read_file(found_path);
                strcpy(resolved_path, found_path);
            }
        }

        if (c) {
            canonical_path(resolved_path, sizeof(resolved_path));
            for (int i = 0; i < imported_file_count; i++) {
                if (strcmp(imported_files[i], resolved_path) == 0 || strcmp(imported_files[i], f) == 0) {
                    free(c);
                    return;
                }
            }
            if (imported_file_count < 1024) {
                snprintf(imported_files[imported_file_count++], MAX_STRING_LENGTH, "%s", resolved_path);
            }
            char old_dir[sizeof(current_file_dir)];
            memcpy(old_dir, current_file_dir, sizeof(old_dir));
            get_executable_dir(current_file_dir, sizeof(current_file_dir), resolved_path);
            parse_imported_file(c, resolved_path);
            strcpy(current_file_dir, old_dir);
        }
        else error("Cannot find import '%s'", f);
    }
}

static inline bool is_packed_array_type(int type) {
    return (type == TYPE_U8 || type == TYPE_U16 || type == TYPE_U32 || type == TYPE_U64 ||
            type == TYPE_I8 || type == TYPE_I16 || type == TYPE_I32 || type == TYPE_I64 ||
            type == TYPE_F16 || type == TYPE_F32 || type == TYPE_F64 ||
            type == TYPE_BOOL || type == TYPE_BOOL_ARRAY || type == TYPE_BYTES);
}

static void parse_var_decl(char *name) {
    match(TK_COLON);
    TypeInfo type_info = parse_type_spec();

    bool handled = false;
    CompilerRegion* reg = get_region_for_namespaced_name(name);

    if (curr.type == TK_EQ_ASSIGN) {
        match(TK_EQ_ASSIGN);

        if (reg) {
            emit(OP_PUSH_CTX);
            int var_addr = reg->is_local ? locals[reg->var_idx].offset : globals[reg->var_idx].addr;
            EMIT_GET(reg->is_local, var_addr);
            emit(OP_SET_CTX);
        }

        if (type_info.is_array && is_packed_array_type(type_info.id) && curr.type == TK_LBRACKET) {
            match(TK_LBRACKET);
            int count = 0;
            bool is_single_range = false;
            if (curr.type != TK_RBRACKET) {
                do {
                    expression();
                    count++;
                    if (count == 1 && curr.type == TK_RBRACKET && last_expr_was_range) {
                        is_single_range = true;
                    }
                    if (curr.type == TK_COMMA) match(TK_COMMA);
                } while (curr.type != TK_RBRACKET && curr.type != TK_EOF);
            }
            match(TK_RBRACKET);
            if (is_single_range) {
                emit(OP_CAST_ARR);
                emit(type_info.id);
            } else {
                emit(OP_MAKE_ARR);
                emit(count);
                emit(type_info.id);
            }
            last_expr_was_range = false;
            handled = true;
        }
        else if (type_info.is_array && curr.type == TK_LBRACKET) {
            match(TK_LBRACKET);
            int count = 0;
            bool is_single_range = false;
            if (curr.type != TK_RBRACKET) {
                do {
                    if (type_info.id >= 0) parse_struct_literal(type_info.id);
                    else expression();
                    count++;
                    if (count == 1 && curr.type == TK_RBRACKET && last_expr_was_range) {
                        is_single_range = true;
                    }
                    if (curr.type == TK_COMMA) match(TK_COMMA);
                } while (curr.type != TK_RBRACKET && curr.type != TK_EOF);
            }
            match(TK_RBRACKET);
            if (!is_single_range) {
                emit(OP_ARR);
                emit(count);
            }
            last_expr_was_range = false;
            handled = true;
        }
        else if (type_info.id >= 0 && !type_info.is_array && curr.type == TK_LBRACE) {
            parse_struct_literal(type_info.id);
            handled = true;
        }
        else if (type_info.id == TYPE_ANY && curr.type == TK_LBRACE) {
            char *safe_src = src;
            Token safe_curr = curr;
            int safe_line = line;
            match(TK_LBRACE);
            bool is_map = (curr.type == TK_STR || curr.type == TK_RBRACE);
            src = safe_src;
            curr = safe_curr;
            line = safe_line;
            if (is_map) parse_map_literal();
            else error("Struct literal requires type");
            handled = true;
        }

        if (!handled) {
            expression();
            if (type_info.is_array && is_packed_array_type(type_info.id) && last_expr_was_range) {
                emit(OP_CAST_ARR);
                emit(type_info.id);
            }
            last_expr_was_range = false;
        }

        if (reg) {
            emit(OP_POP_CTX);
        }

        if (type_info.id != TYPE_ANY && !type_info.is_array) {
            emit(OP_CAST);
            emit(type_info.id);
        }
    } else {
        emit(OP_PSH_NUM);
        emit(make_const(compiling_vm, 0.0));
        if (type_info.id != TYPE_ANY && !type_info.is_array) {
            emit(OP_CAST);
            emit(type_info.id);
        }
    }

    bool is_loc = reg ? reg->is_local : inside_function;
    int var_idx = alloc_var(is_loc, name, type_info.id, type_info.is_array);
    if (!is_loc) {
        emit(OP_SET);
        emit(globals[var_idx].addr);
    }
}

static void parse_id_statement(Token start_token, char *name) {
    bool compound = compound_op(curr.type) != -1;
    if (curr.type == TK_EQ_ASSIGN || compound) {
        if (!compound) match(TK_EQ_ASSIGN);
        int loc = find_local(name);
        int glob = -1;
        if (loc == -1) {
            char m[MAX_IDENTIFIER * 2];
            get_mangled_name(m, name);
            if ((glob = find_global(m)) == -1) {
                glob = find_global(name);
            }
        }
        if (loc == -1 && glob == -1) {
            error("Variable '%s' is not declared (what is '%s'?)", name, name);
        }
        int var_type = (loc != -1) ? locals[loc].type_id : globals[glob].type_id;
        bool is_array = (loc != -1) ? locals[loc].is_array : globals[glob].is_array;

        // Strict Type Check for literal assignment
        if (var_type == TYPE_STR && curr.type == TK_NUM) {
            error("Type mismatch: cannot assign number to string '%s'", name);
        }
        if (var_type != TYPE_STR && var_type != TYPE_ANY && curr.type == TK_STR) {
            error("Type mismatch: cannot assign string to non-string '%s'", name);
        }
        if (var_type == TYPE_STR && !is_array && (curr.type == TK_INC || curr.type == TK_DEC)) {
            error("Type mismatch: '%s' needs a number, and '%s' is a string", get_token_name(curr.type), name);
        }

        CompilerRegion* reg = get_region_for_namespaced_name(name);
        if (reg) {
            emit(OP_PUSH_CTX);
            int var_addr = reg->is_local ? locals[reg->var_idx].offset : globals[reg->var_idx].addr;
            EMIT_GET(reg->is_local, var_addr);
            emit(OP_SET_CTX);
        }

        if (compound) {
            EMIT_GET(loc != -1, loc != -1 ? locals[loc].offset : globals[glob].addr);
            compound_value();
        } else expression();

        if (reg) {
            emit(OP_POP_CTX);
        }

        if (is_array && is_packed_array_type(var_type) && last_expr_was_range) {
            emit(OP_CAST_ARR);
            emit(var_type);
        }
        last_expr_was_range = false;

        if (loc != -1) {
            if (locals[loc].type_id != TYPE_ANY && !locals[loc].is_array) {
                emit(OP_CAST);
                emit(locals[loc].type_id);
            }
            emit(OP_SVAR);
            emit(locals[loc].offset);
        } else {
            if (globals[glob].type_id != TYPE_ANY && !globals[glob].is_array) {
                emit(OP_CAST);
                emit(globals[glob].type_id);
            }
            emit(OP_SET);
            emit(globals[glob].addr);
        }
    } else if (curr.type == TK_LPAREN) {
        match(TK_LPAREN);
        int arg_count = 0;
        if (curr.type != TK_RPAREN) {
            expression();
            arg_count++;
            while (curr.type == TK_COMMA) {
                match(TK_COMMA);
                expression();
                arg_count++;
            }
        }
        match(TK_RPAREN);
        int faddr = find_func(name);
        if (faddr != -1) {
            emit(OP_CALL);
            emit(faddr);
            emit(arg_count);
            emit(OP_POP);
            return;
        }
        int std_idx = find_stdlib_func(name);
        if (std_idx != -1) {
            if (std_library[std_idx].arg_count != arg_count) error("StdLib function '%s' expects %d args", name,
                                                                   std_library[std_idx].arg_count);
            emit(OP_NATIVE);
            emit(std_idx);
            emit(OP_POP);
            return;
        }

        int cfn_idx = find_cfn(name);
        if (cfn_idx != -1) {
            if (ffi_blocks[cfn_idx].arg_count != arg_count) error("CFN function '%s' expects %d args", name, ffi_blocks[cfn_idx].arg_count);
            int std_count = 0; 
            while (std_library[std_count].name != NULL) std_count++;
            emit(OP_NATIVE); emit(std_count + cfn_idx); emit(OP_POP); return;
        }

        char m[MAX_IDENTIFIER * 2];
        get_mangled_name(m, name);
        faddr = find_func(m);
        if (faddr != -1) {
            emit(OP_CALL);
            emit(faddr);
            emit(arg_count);
            emit(OP_POP);
            return;
        }
        curr = start_token;
        error("Undefined function '%s'", name);
    } else if (curr.type == TK_DOT || curr.type == TK_LBRACKET) {
        int loc = find_local(name);
        int type_id = -1;
        bool is_array = false;
        if (loc != -1) {
            emit(OP_LVAR);
            emit(locals[loc].offset);
            type_id = locals[loc].type_id;
            is_array = locals[loc].is_array;
        } else {
            int glob = find_global(name);
            if (glob == -1) {
                char m[MAX_IDENTIFIER * 2];
                get_mangled_name(m, name);
                glob = find_global(m);
            }
            if (glob == -1) error("Undefined var '%s'", name);
            emit(OP_GET);
            emit(globals[glob].addr);
            type_id = globals[glob].type_id;
            is_array = globals[glob].is_array;
        }
        while (curr.type == TK_DOT || curr.type == TK_LBRACKET) {
            if (curr.type == TK_DOT) {
                match(TK_DOT);
                char f[MAX_IDENTIFIER];
                strcpy(f, curr.text);
                match(TK_ID);

                if (type_id < 0) error("Accessing member '%s' of untyped/primitive var.", f);

                int offset = find_field(type_id, f);
                if (offset == -1) {
                    int method_idx = find_method(type_id, f);
                    if (method_idx != -1) {
                        if (curr.type != TK_LPAREN) error("Method '%s' must be called", f);
                        match(TK_LPAREN);
                        int arg_count = 1; // 'self' is implicitly pushed
                        if (curr.type != TK_RPAREN) {
                            expression(); arg_count++;
                            while (curr.type == TK_COMMA) { match(TK_COMMA); expression(); arg_count++; }
                        }
                        match(TK_RPAREN);
                        char full_name[MAX_IDENTIFIER * 2];
                        sprintf(full_name, "%s_%s", struct_defs[type_id].name, f);
                        int faddr = find_func(full_name);
                        if (faddr == -1) error("Undefined method '%s'", full_name);
                        emit(OP_CALL);
                        emit(faddr);
                        emit(arg_count);
                        emit(OP_POP);
                        break;
                    }
                    error("Struct '%s' has no field or method '%s'", struct_defs[type_id].name, f);
                }

                int field_type = struct_defs[type_id].field_types[offset];
                bool compound = compound_op(curr.type) != -1;
                if (curr.type == TK_EQ_ASSIGN || compound) {
                    if (compound) {
                        // The struct stays on the stack for OP_HSET, so it's only looked up once.
                        emit(OP_DUP);
                        emit(OP_HGET);
                        emit(offset);
                        emit(type_id);
                        compound_value();
                    } else {
                        match(TK_EQ_ASSIGN);
                        expression();
                    }

                    // Strong Typing: If the leaf field has a specific type, cast the expression result
                    if (field_type != TYPE_ANY && !struct_defs[type_id].field_is_array[offset]) {
                        emit(OP_CAST);
                        emit(field_type);
                    }

                    emit(OP_HSET);
                    emit(offset);
                    emit(type_id);
                    emit(OP_POP);
                    break;
                } else {
                    emit(OP_HGET);
                    emit(offset);
                    emit(type_id);
                    type_id = field_type;
                }
            } else if (curr.type == TK_LBRACKET) {
                match(TK_LBRACKET);
                expression();
                if (curr.type == TK_COLON) {
                    match(TK_COLON);
                    expression();
                    match(TK_RBRACKET);
                    if (curr.type == TK_EQ_ASSIGN) {
                        match(TK_EQ_ASSIGN);
                        expression();
                        emit(OP_SLICE_SET);
                        emit(OP_POP);
                        break;
                    }
                    emit(OP_SLICE);
                } else {
                    match(TK_RBRACKET);
                    bool compound = compound_op(curr.type) != -1;
                    if (curr.type == TK_EQ_ASSIGN || compound) {
                        if (compound) {
                            // The array and index stay on the stack for OP_ASET, so they only run once.
                            emit(OP_DUP2);
                            emit(OP_AGET);
                            compound_value();
                        } else {
                            match(TK_EQ_ASSIGN);
                            expression();
                        }
                        emit(OP_ASET);
                        emit(OP_POP);
                        break;
                    } else {
                        emit(OP_AGET);
                        if (is_array) is_array = false;
                        else type_id = -1;
                    }
                }
            }
        }
    }
}

static void parse_if() {
    match(TK_IF);
    expression();
    emit(OP_JZ);
    int p1 = compiling_vm->code_size;
    emit(0);
    match(TK_LBRACE);

    // --- Track locals for the IF body ---
    int saved_local_count_if = local_count;
    int saved_global_count_if = global_count;
    bool is_local_scope = inside_function;

    emit(OP_SCOPE_ENTER);
    current_scope_depth++;

    while (curr.type != TK_RBRACE && curr.type != TK_EOF) statement();

    close_scope_debug_symbols(saved_local_count_if, current_scope_depth);

    if (is_local_scope) {
        int vars_to_pop = local_count - saved_local_count_if;
        for(int k = 0; k < vars_to_pop; k++) emit(OP_POP);
        local_count = saved_local_count_if;
    } else {
        global_count = saved_global_count_if;
    }

    emit(OP_SCOPE_EXIT);
    current_scope_depth--;
    match(TK_RBRACE);

    // Array to track the end-jump for every successful branch
    int exit_jumps[256];
    int exit_jump_count = 0;

    // --- PARSE ELIF BLOCKS ---
    while (curr.type == TK_ELIF) {
        // Jump to the end if the previous branch succeeded
        emit(OP_JMP);
        exit_jumps[exit_jump_count++] = compiling_vm->code_size;
        emit(0);

        // Patch the previous OP_JZ to jump to THIS condition
        compiling_vm->bytecode[p1] = compiling_vm->code_size;

        match(TK_ELIF);
        expression();
        emit(OP_JZ);
        p1 = compiling_vm->code_size; // Track new OP_JZ
        emit(0);
        match(TK_LBRACE);

        int saved_local_count_elif = local_count;
        int saved_global_count_elif = global_count;
        emit(OP_SCOPE_ENTER);
        current_scope_depth++;

        while (curr.type != TK_RBRACE && curr.type != TK_EOF) statement();

        close_scope_debug_symbols(saved_local_count_elif, current_scope_depth);

        if (is_local_scope) {
            int vars_to_pop = local_count - saved_local_count_elif;
            for(int k = 0; k < vars_to_pop; k++) emit(OP_POP);
            local_count = saved_local_count_elif;
        } else {
            global_count = saved_global_count_elif;
        }

        emit(OP_SCOPE_EXIT);
        current_scope_depth--;
        match(TK_RBRACE);
    }

    // --- PARSE ELSE BLOCK ---
    if (curr.type == TK_ELSE) {
        emit(OP_JMP);
        exit_jumps[exit_jump_count++] = compiling_vm->code_size;
        emit(0);

        // Patch the last OP_JZ to jump to THIS else block
        compiling_vm->bytecode[p1] = compiling_vm->code_size;

        match(TK_ELSE);
        match(TK_LBRACE);

        int saved_local_count_else = local_count;
        int saved_global_count_else = global_count;
        emit(OP_SCOPE_ENTER);
        current_scope_depth++;

        while (curr.type != TK_RBRACE && curr.type != TK_EOF) statement();

        close_scope_debug_symbols(saved_local_count_else, current_scope_depth);

        if (is_local_scope) {
            int vars_to_pop = local_count - saved_local_count_else;
            for(int k = 0; k < vars_to_pop; k++) emit(OP_POP);
            local_count = saved_local_count_else;
        } else {
            global_count = saved_global_count_else;
        }

        emit(OP_SCOPE_EXIT);
        current_scope_depth--;

        match(TK_RBRACE);
    } else {
        // If there's no 'else', the last condition's failure jumps here
        compiling_vm->bytecode[p1] = compiling_vm->code_size;
    }

    // Patch all successful branch exit jumps to point to the very end
    for (int i = 0; i < exit_jump_count; i++) {
        compiling_vm->bytecode[exit_jumps[i]] = compiling_vm->code_size;
    }
}

static void parse_embed() {
    match(TK_EMBED);
    match(TK_LPAREN);
    char name[MAX_IDENTIFIER];
    strcpy(name, curr.text);
    match(TK_ID);
    match(TK_COMMA);
    if (curr.type != TK_STR) error("embed expects filename");
    char filename[MAX_STRING_LENGTH];
    strcpy(filename, curr.text);
    match(TK_STR);
    match(TK_RPAREN);
    FILE *f = fopen(filename, "rb");
    if (!f) {
        for (int i = 0; i < search_path_count; i++) {
            char tmp[MAX_STRING_LENGTH];
            snprintf(tmp, sizeof(tmp), "%s/%s", search_paths[i], filename);
            f = fopen(tmp, "rb");
            if (f) break;
        }
    }
    if (!f) error("embed: Could not open file '%s'", filename);
    fseek(f, 0, SEEK_END);
    long fsize = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *data = malloc(fsize);
    fread(data, 1, fsize, f);
    fclose(f);
    emit(OP_EMBED);
    emit((int) fsize);
    for (long i = 0; i < fsize; i++) emit((int) data[i]);
    free(data);
    int var_idx = alloc_var(inside_function, name, TYPE_BYTES, false);
    if (inside_function) {
        emit(OP_SVAR);
        emit(locals[var_idx].offset);
    } else {
        emit(OP_SET);
        emit(globals[var_idx].addr);
    }
}

void for_statement() {
    match(TK_FOR);
    match(TK_LPAREN);
    char name1[MAX_IDENTIFIER] = {0};
    char name2[MAX_IDENTIFIER] = {0};
    bool is_iter = false;
    bool is_pair = false;
    int explicit_type = -1;

    emit(OP_SCOPE_ENTER); current_scope_depth++; // Outer Loop Scope

    if (curr.type == TK_ID) {
        char *safe_src = src; Token safe_curr = curr; int safe_line = line;
        strcpy(name1, curr.text);
        match(TK_ID);
        if (curr.type == TK_COMMA) { match(TK_COMMA); strcpy(name2, curr.text); match(TK_ID); is_pair = true; }
        if (!is_pair && curr.type == TK_COLON) { match(TK_COLON); TypeInfo ti = parse_type_spec(); explicit_type = ti.id; }
        if (curr.type == TK_IN) is_iter = true;
        else { src = safe_src; curr = safe_curr; line = safe_line; is_iter = false; }
    }

    int saved_local_count = local_count;
    int saved_global_count = global_count;
    bool is_local_scope = inside_function;

    if (is_iter) {
        int var1_addr = get_var_addr(name1, is_local_scope, explicit_type);
        int var2_addr = (is_pair) ? get_var_addr(name2, is_local_scope, explicit_type) : -1;

        match(TK_IN); expression();
        char arr_name[64]; char idx_name[64];
        sprintf(arr_name, "_arr_%d", loop_depth); sprintf(idx_name, "_idx_%d", loop_depth);

        int a = alloc_var(is_local_scope, arr_name, TYPE_ANY, true);
        if (!is_local_scope) { emit(OP_SET); emit(a); }

        int i = alloc_var(is_local_scope, idx_name, TYPE_I32, false);   emit(OP_PSH_NUM); emit(make_const(compiling_vm, 0.0));
        if (!is_local_scope) { emit(OP_SET); emit(i); }

        int loop = compiling_vm->code_size;
        EMIT_GET(is_local_scope, i); EMIT_GET(is_local_scope, a); emit(OP_ALEN); emit(OP_LT); emit(OP_JZ);
        int exit = compiling_vm->code_size; emit(0);

        if (is_pair) {
            EMIT_GET(is_local_scope, a); EMIT_GET(is_local_scope, i); emit(OP_IT_KEY); EMIT_SET(is_local_scope, var1_addr);
            EMIT_GET(is_local_scope, a); EMIT_GET(is_local_scope, i); emit(OP_IT_VAL); EMIT_SET(is_local_scope, var2_addr);
        } else {
            EMIT_GET(is_local_scope, a); EMIT_GET(is_local_scope, i); emit(OP_IT_DEF); EMIT_SET(is_local_scope, var1_addr);
        }

        match(TK_RPAREN); match(TK_LBRACE);

        int body_saved_local_count = local_count;
        int body_saved_global_count = global_count;
        bool body_is_local_scope = inside_function;

        // Capture State right before entering the body!
        push_loop(current_scope_depth, local_count);

        emit(OP_SCOPE_ENTER); current_scope_depth++; // Inner Body Scope

        while (curr.type != TK_RBRACE && curr.type != TK_EOF) statement();

        if (body_is_local_scope) {
            int vars_to_pop = local_count - body_saved_local_count;
            for(int k=0; k<vars_to_pop; k++) emit(OP_POP);
            local_count = body_saved_local_count;
        } else {
            global_count = body_saved_global_count;
        }

        emit(OP_SCOPE_EXIT); current_scope_depth--; // Inner Body Scope

        int brace_line = curr.line;
        match(TK_RBRACE);

        int continue_dest = compiling_vm->code_size;
        EMIT_GET(is_local_scope, i); emit(OP_PSH_NUM); emit(make_const(compiling_vm, 1.0)); emit(OP_ADD); EMIT_SET(is_local_scope, i);
        emit(OP_JMP); emit(loop);

        compiling_vm->lines[compiling_vm->code_size - 1] = brace_line;
        compiling_vm->bytecode[exit] = compiling_vm->code_size;

        int break_dest = compiling_vm->code_size; // Break jumps HERE!

        // Clean up the iterator variables
        if (is_local_scope) {
            int vars_to_pop = local_count - saved_local_count;
            for(int k=0; k<vars_to_pop; k++) emit(OP_POP);
            local_count = saved_local_count;
        } else {
            global_count = saved_global_count;
        }

        emit(OP_SCOPE_EXIT); current_scope_depth--; // Outer Scope
        pop_loop(continue_dest, break_dest);
    } else {
        int loop = compiling_vm->code_size;

        // push_loop needs to happen before body!
        push_loop(current_scope_depth, local_count);

        emit(OP_SCOPE_ENTER); current_scope_depth++; // Inner Scope starts BEFORE condition!

        expression(); match(TK_RPAREN); emit(OP_JZ);
        int exit = compiling_vm->code_size; emit(0); match(TK_LBRACE);

        int body_saved_local_count = local_count;
        int body_saved_global_count = global_count;
        bool body_is_local_scope = inside_function;

        while (curr.type != TK_RBRACE && curr.type != TK_EOF) statement();

        if (body_is_local_scope) {
            int vars_to_pop = local_count - body_saved_local_count;
            for(int k=0; k<vars_to_pop; k++) emit(OP_POP);
            local_count = body_saved_local_count;
        } else {
            global_count = body_saved_global_count;
        }

        int brace_line = curr.line; match(TK_RBRACE);

        emit(OP_SCOPE_EXIT); current_scope_depth--; // Close inner scope normally

        int continue_dest = compiling_vm->code_size; // 'continue' jumps here bypassing static exit
        emit(OP_JMP); emit(loop);                    // Jump to next iteration
        compiling_vm->lines[compiling_vm->code_size - 1] = brace_line;

        // If condition failed, we land here.
        compiling_vm->bytecode[exit] = compiling_vm->code_size;
        emit(OP_SCOPE_EXIT); current_scope_depth--; // Close inner scope because we broke out of condition

        int break_dest = compiling_vm->code_size;

        if (is_local_scope) {
            int vars_to_pop = local_count - saved_local_count;
            for(int k=0; k<vars_to_pop; k++) emit(OP_POP);
            local_count = saved_local_count;
        } else {
            global_count = saved_global_count;
        }

        emit(OP_SCOPE_EXIT); current_scope_depth--; // Outer Scope
        pop_loop(continue_dest, break_dest);
    }
}

void struct_decl() {
    match(TK_STRUCT);
    char name[MAX_IDENTIFIER];
    parse_namespaced_id(name);
    char m[MAX_IDENTIFIER * 2];
    get_mangled_name(m, name);
    match(TK_LBRACE);
    int idx = struct_count++;
    strcpy(struct_defs[idx].name, m);
    struct_defs[idx].field_count = 0;
    while (curr.type == TK_ID || curr.type == TK_FN) {
        if (curr.type == TK_ID) {
            if (struct_defs[idx].field_count >= MAX_FIELDS) error("Struct '%s' has too many fields (the limit is %d)", m, MAX_FIELDS);
            strcpy(struct_defs[idx].fields[struct_defs[idx].field_count], curr.text);
            match(TK_ID);
            match(TK_COLON);
            TypeInfo ti = parse_type_spec();
            struct_defs[idx].field_types[struct_defs[idx].field_count] = ti.id;
            struct_defs[idx].field_is_array[struct_defs[idx].field_count] = ti.is_array;
            struct_defs[idx].field_count++;
        } else if (curr.type == TK_FN) {
            match(TK_FN);
            char method_name[MAX_IDENTIFIER];
            strcpy(method_name, curr.text);
            match(TK_ID);
            
            // Add method to struct
            if (struct_defs[idx].method_count >= MAX_METHODS) error("Struct '%s' has too many methods (the limit is %d)", m, MAX_METHODS);
            strcpy(struct_defs[idx].methods[struct_defs[idx].method_count], method_name);
            struct_defs[idx].method_count++;
            
            // The method's global mangled name is structName_methodName
            char full_name[MAX_IDENTIFIER * 2];
            sprintf(full_name, "%s_%s", m, method_name); // `m` is the mangled struct name
            
            int saved_scope = current_scope_depth;
            current_scope_depth = 0;
            
            parse_function_body(full_name, full_name, idx);
            
            current_scope_depth = saved_scope;
        }
        
        // Optional trailing comma
        if (curr.type == TK_COMMA) match(TK_COMMA);
    }
    match(TK_RBRACE);
}

// Note: Pass VM* vm into this function, or use your compiler's
// internal global VM pointer if you have one.
void enum_decl(VM* vm) {
    match(TK_ENUM);
    char enum_name[MAX_IDENTIFIER];
    strcpy(enum_name, curr.text);
    match(TK_ID);
    match(TK_LBRACE);

    int val = 0;
    int member_count = 0;

    // 1. Register the Enum Type Name string for the 48-bit packing
    int type_str_id = make_string(vm, enum_name);

    while (curr.type != TK_RBRACE && curr.type != TK_EOF) {
        // Grab the member name before we advance the token!
        char member_name[MAX_IDENTIFIER];
        strcpy(member_name, curr.text);

        char entry_name[MAX_IDENTIFIER * 2];
        sprintf(entry_name, "%s_%s", enum_name, member_name);

        if (enum_entry_count >= MAX_ENUM_MEMBERS) error("Too many enum members");
        strcpy(enum_entries[enum_entry_count].name, entry_name);
        enum_entries[enum_entry_count].value = val;
        enum_entry_count++;

        // --- NEW: Generate Runtime Array Elements ---
        int member_str_id = make_string(vm, member_name);

        // 48-bit Pack: [Type ID (16)] [Member ID (16)] [Value (16)]
        unsigned long long packed = ((unsigned long long)type_str_id << 32) |
                                    ((unsigned long long)member_str_id << 16) |
                                    (val & 0xFFFF);

        int const_idx = make_const(vm, (double)packed);

        // Emit instructions to push this enum value to the stack
        emit(OP_PSH_ENUM);
        emit(const_idx);

        val++;
        member_count++;

        match(TK_ID);
        if (curr.type == TK_COMMA) match(TK_COMMA);
    }
    match(TK_RBRACE);

    // --- NEW: Build Array and Assign to Global ---
    // This turns the enum declaration into a hidden array allocation!
    emit(OP_ARR);
    emit(member_count);

    // Find or create global variable matching the Enum's name
    int global_idx = -1;
    for (int i = 0; i < global_count; i++) {
        if (strcmp(globals[i].name, enum_name) == 0) {
            global_idx = i;
            break;
        }
    }
    if (global_idx == -1) {
        global_idx = global_count++;
        strcpy(globals[global_idx].name, enum_name);
        globals[global_idx].type_id = 0; // Or TYPE_ANY if defined
        globals[global_idx].addr = global_idx;
    }

    emit(OP_SET);
    emit(global_idx);
}

void parse_struct_literal(int struct_idx) {
    match(TK_LBRACE);
    emit(OP_ALLOC);
    emit(struct_defs[struct_idx].field_count);
    emit(struct_idx);
    while (curr.type != TK_RBRACE && curr.type != TK_EOF) {
        char field_name[MAX_IDENTIFIER];
        strcpy(field_name, curr.text);
        match(TK_ID);

        int offset = find_field(struct_idx, field_name);

        if (curr.type == TK_COLON) match(TK_COLON);
        else match(TK_EQ_ASSIGN);

        expression(); // Pushes the value (e.g., 88.2)

        // --- NEW CODE START ---
        // Look up the definition of the field we are setting
        int field_type = struct_defs[struct_idx].field_types[offset];
        bool is_arr = struct_defs[struct_idx].field_is_array[offset];

        // If the field has a specific type (not 'any' and not generic 'num'), enforce it
        if (field_type != TYPE_ANY && !is_arr) {
            emit(OP_CAST);
            emit(field_type);
        }
        // --- NEW CODE END ---

        emit(OP_HSET);
        emit(offset);
        emit(struct_idx);
        if (curr.type == TK_COMMA) match(TK_COMMA);
    }
    match(TK_RBRACE);
}

void parse_map_literal() {
    match(TK_LBRACE);
    emit(OP_MAP);
    while (curr.type != TK_RBRACE && curr.type != TK_EOF) {
        emit(OP_DUP);
        if (curr.type != TK_STR) error("Map keys must be strings");
        int id = make_string(compiling_vm, curr.text);
        emit(OP_PSH_STR);
        emit(id);
        match(TK_STR);
        match(TK_EQ_ASSIGN);
        expression();
        emit(OP_ASET);
        emit(OP_POP);
        if (curr.type == TK_COMMA) match(TK_COMMA);
    }
    match(TK_RBRACE);
}

void statement() {
    if (curr.type == TK_REGION) {
        parse_region();
    } else if (curr.type == TK_CLEAR) {
        match(TK_CLEAR);
        char reg_name[MAX_IDENTIFIER];
        if (curr.type == TK_LPAREN) {
            match(TK_LPAREN);
            strcpy(reg_name, curr.text);
            match(TK_ID);
            match(TK_RPAREN);
        } else {
            strcpy(reg_name, curr.text);
            match(TK_ID);
        }

        CompilerRegion* reg = find_compiler_region(reg_name);
        int var_addr = -1;
        bool is_loc = false;
        if (reg) {
            var_addr = reg->is_local ? locals[reg->var_idx].offset : globals[reg->var_idx].addr;
            is_loc = reg->is_local;
        } else {
            int loc = find_local(reg_name);
            if (loc != -1) {
                var_addr = locals[loc].offset;
                is_loc = true;
            } else {
                int glob = find_global(reg_name);
                if (glob != -1) {
                    var_addr = globals[glob].addr;
                    is_loc = false;
                } else {
                    error("Undefined region '%s'", reg_name);
                }
            }
        }

        EMIT_GET(is_loc, var_addr);
        emit(OP_FREE_ARENA);

        char prefix[MAX_IDENTIFIER + 2];
        sprintf(prefix, "%s_", reg_name);
        int prefix_len = strlen(prefix);

        int ip = (compiling_vm ? compiling_vm->code_size : 0) - 1;
        for (int i = 0; i < max_global_count; i++) {
            if (strncmp(globals[i].name, prefix, prefix_len) == 0 || strcmp(globals[i].name, reg_name) == 0) {
                globals[i].name[0] = '\0';
                if (global_debug_symbols[i].end_ip == -1) global_debug_symbols[i].end_ip = ip;
            }
        }
        for (int i = 0; i < local_count; i++) {
            if (strncmp(locals[i].name, prefix, prefix_len) == 0 || strcmp(locals[i].name, reg_name) == 0) {
                locals[i].name[0] = '\0';
            }
        }
        for (int i = 0; i < debug_symbol_count; i++) {
            if (strncmp(debug_symbols[i].name, prefix, prefix_len) == 0 || strcmp(debug_symbols[i].name, reg_name) == 0) {
                if (debug_symbols[i].end_ip == -1) debug_symbols[i].end_ip = ip;
            }
        }

        for (int i = 0; i < compiler_region_count; i++) {
            if (strcmp(compiler_regions[i].name, reg_name) == 0) {
                for (int j = i; j < compiler_region_count - 1; j++) {
                    compiler_regions[j] = compiler_regions[j + 1];
                }
                compiler_region_count--;
                break;
            }
        }
    }
    else if (curr.type == TK_CFN) {   
        parse_cfn_decl();               
    }
    else if (curr.type == TK_MONITOR) {
        match(TK_MONITOR);
        match(TK_LPAREN);
        match(TK_RPAREN);
        emit(OP_MONITOR);
    }
    else if (curr.type == TK_DEBUGGER) {
        match(TK_DEBUGGER);
        emit(OP_DEBUGGER);
    }
    else if (curr.type == TK_PRINT) {
        parse_print();
    } else if (curr.type == TK_IMPORT) {
        parse_import();
    } else if (curr.type == TK_MOD) {
        match(TK_MOD);
        char m[MAX_IDENTIFIER];
        strcpy(m, curr.text);
        match(TK_ID);
        match(TK_LBRACE);
        char old[MAX_IDENTIFIER];
        strcpy(old, current_namespace);
        if (strlen(current_namespace) > 0) sprintf(current_namespace, "%s_%s", old, m);
        else strcpy(current_namespace, m);
        while (curr.type != TK_RBRACE && curr.type != TK_EOF) {
            if (curr.type == TK_FN) {
                void function();
                function();
            } else statement();
        }
        match(TK_RBRACE);
        strcpy(current_namespace, old);
    } else if (curr.type == TK_BREAK) {
        match(TK_BREAK);
        emit_break();
    } else if (curr.type == TK_CONTINUE) {
        match(TK_CONTINUE);
        emit_continue();
    } else if (curr.type == TK_ENUM) {
        enum_decl(compiling_vm);
    } else if (curr.type == TK_MODULE_PATH) {
        match(TK_MODULE_PATH);
        match(TK_LPAREN);
        char path[MAX_STRING_LENGTH];
        strcpy(path, curr.text);
        match(TK_STR);
        match(TK_RPAREN);
        if (search_path_count < MAX_SEARCH_PATHS) strcpy(search_paths[search_path_count++], path);
    } else if (curr.type == TK_LBRACE) {
        match(TK_LBRACE);
        bool is_arena = false;
        if (curr.type == TK_LBRACKET) {
            match(TK_LBRACKET);
            char arena_name[MAX_IDENTIFIER];
            strcpy(arena_name, curr.text);
            match(TK_ID);
            match(TK_RBRACKET);
            is_arena = true;
            emit(OP_NEW_ARENA);
        }
        int saved_local_count = local_count;
        int saved_global_count = global_count;
        bool is_local_scope = inside_function;

        emit(OP_SCOPE_ENTER);
        current_scope_depth++;

        while (curr.type != TK_RBRACE && curr.type != TK_EOF) statement();

        close_scope_debug_symbols(saved_local_count, current_scope_depth);

        if (is_local_scope) {
            int vars_to_pop = local_count - saved_local_count;
            for(int k=0; k<vars_to_pop; k++) emit(OP_POP);
            local_count = saved_local_count;
        } else {
            global_count = saved_global_count;
        }

        emit(OP_SCOPE_EXIT);
        current_scope_depth--;
        match(TK_RBRACE);

        if (is_arena) {
            emit(OP_DEL_ARENA);
        }
    } else if (curr.type == TK_ID && strcmp(curr.text, "C") == 0) {
        parse_c_block_stmt();
    } else if (curr.type == TK_FOR) {
        for_statement();
    } else if (curr.type == TK_ID || curr.type == TK_TYPE_DEF) {
        Token start_token = curr;
        char name[MAX_IDENTIFIER];
        parse_namespaced_id(name);
        if (curr.type == TK_COLON) {
            parse_var_decl(name);
        } else {
            parse_id_statement(start_token, name);
        }
    } else if (curr.type == TK_STRUCT) {
        struct_decl();
    } else if (curr.type == TK_IF) {
        parse_if();
    } else if (curr.type == TK_FOREVER) {
        match(TK_FOREVER);
        match(TK_LBRACE);
        int saved_local_count = local_count;
        int saved_global_count = global_count;
        bool is_local_scope = inside_function;

        int loop_start = compiling_vm->code_size;

        push_loop(current_scope_depth, local_count);

        emit(OP_SCOPE_ENTER); current_scope_depth++; // Body Scope

        while (curr.type != TK_RBRACE && curr.type != TK_EOF) statement();

        close_scope_debug_symbols(saved_local_count, current_scope_depth);

        if (is_local_scope) {
            int vars_to_pop = local_count - saved_local_count;
            for(int k=0; k<vars_to_pop; k++) emit(OP_POP);
            local_count = saved_local_count;
        } else {
            global_count = saved_global_count;
        }

        emit(OP_SCOPE_EXIT); current_scope_depth--; // Body Scope

        int brace_line = curr.line;
        match(TK_RBRACE);

        int continue_dest = loop_start; // Continue loops straight back to start
        emit(OP_JMP);
        emit(loop_start);
        compiling_vm->lines[compiling_vm->code_size - 1] = brace_line;
        compiling_vm->lines[compiling_vm->code_size - 2] = brace_line;

        int break_dest = compiling_vm->code_size; // Break falls after the loop

        pop_loop(continue_dest, break_dest);
    } else if (curr.type == TK_EMBED) {
        parse_embed();
    } else if (curr.type == TK_RET) {
        match(TK_RET);
        if (curr.type == TK_RBRACE) {
            emit(OP_PSH_NUM);
            emit(make_const(compiling_vm, 0.0));
        } else expression();
        emit(OP_RET);
    } else {
        reject_compound_op();
        if (curr.type != TK_EOF) next_token();
    }
}

void parse_function_body(char* registered_name, char* mangled_name, int implicit_self_type) {
    emit(OP_JMP);
    int p = compiling_vm->code_size;
    emit(0);
    // The jump over the body isn't a statement, so give it no line. Otherwise a debugger
    // would stop on every function header as the program starts.
    compiling_vm->lines[p - 1] = 0;
    compiling_vm->lines[p] = 0;
    strcpy(funcs[func_count].name, mangled_name);
    funcs[func_count++].addr = compiling_vm->code_size;
    vm_register_function(compiling_vm, registered_name, compiling_vm->code_size);

    int start_debug_idx = debug_symbol_count;
    bool ps = inside_function;
    int pl = local_count;
    inside_function = true;
    local_count = 0;
    match(TK_LPAREN);

    struct { int offset; int type; bool is_arr; } typed_args[MAX_FFI_ARGS];
    int typed_arg_count = 0;

    while (curr.type != TK_RPAREN) {
        char arg_name[MAX_IDENTIFIER];
        strcpy(arg_name, curr.text);
        match(TK_ID);
        TypeInfo ti = {TYPE_ANY, false};
        if (curr.type == TK_COLON) {
            match(TK_COLON);
            ti = parse_type_spec();
        } else if (implicit_self_type != -1 && strcmp(arg_name, "self") == 0) {
            ti.id = implicit_self_type;
        }
        int loc = alloc_var(true, arg_name, ti.id, ti.is_array);

        if (ti.id != TYPE_ANY && typed_arg_count < MAX_FFI_ARGS) {
            typed_args[typed_arg_count].offset = locals[loc].offset;
            typed_args[typed_arg_count].type = ti.id;
            typed_args[typed_arg_count].is_arr = ti.is_array;
            typed_arg_count++;
        }

        if (curr.type == TK_COMMA) match(TK_COMMA);
    }
    match(TK_RPAREN);
    if (curr.type == TK_ARROW) {
        match(TK_ARROW);
        parse_type_spec();
    }
    match(TK_LBRACE);

    // [NEW] Function Scope
    emit(OP_SCOPE_ENTER); current_scope_depth++; // <-- Track the function scope

    for(int i=0; i<typed_arg_count; i++) {
        if (!typed_args[i].is_arr) {
            emit(OP_LVAR); emit(typed_args[i].offset);
            emit(OP_CHECK_TYPE); emit(typed_args[i].type);
            emit(OP_SVAR); emit(typed_args[i].offset);
        }
    }

    while (curr.type != TK_RBRACE && curr.type != TK_EOF) statement();
    emit(OP_SCOPE_EXIT); current_scope_depth--;
    match(TK_RBRACE);
    emit(OP_PSH_NUM);
    int z = make_const(compiling_vm, 0.0);
    emit(z);
    emit(OP_RET);
    compiling_vm->bytecode[p] = compiling_vm->code_size;
    int func_end_ip = compiling_vm->code_size;
    for (int i = start_debug_idx; i < debug_symbol_count; i++) {
        if (debug_symbols[i].end_ip == -1) debug_symbols[i].end_ip = func_end_ip;
    }
    inside_function = ps;
    local_count = pl;
}

void function() {
    match(TK_FN);
    int saved_scope_depth = current_scope_depth; // <-- Save outer scope
    current_scope_depth = 0;                     // <-- Reset for new function
    if (curr.type == TK_ID && strcmp(curr.text, "C") == 0) error("'C' is reserved");
    char name[MAX_IDENTIFIER];
    strcpy(name, curr.text);
    match(TK_ID);
    
    char m[MAX_IDENTIFIER * 2];
    get_mangled_name(m, name);
    
    parse_function_body(name, m, -1);
    
    current_scope_depth = saved_scope_depth; // <-- Restore outer scope
}


void parse_internal(char *source, bool is_import) {
    char *os = src;
    Token oc = curr;
    int saved_line = line;
    char *ofs = current_file_start;

    if (is_import) line = 1;
    int start_debug_idx = debug_symbol_count;

    current_file_start = source;
    src = source;
    next_token();

    while (curr.type != TK_EOF) {
        if (curr.type == TK_FN) function();
        else statement();
    }
    if (!is_import) emit(OP_HLT);

    int end_ip = compiling_vm->code_size;
    for (int i = 0; i < max_global_count; i++) {
        if (global_debug_symbols[i].end_ip == -1) global_debug_symbols[i].end_ip = end_ip;
    }
    for (int i = start_debug_idx; i < debug_symbol_count; i++) {
        if (debug_symbols[i].end_ip == -1) debug_symbols[i].end_ip = end_ip;
    }
    if (!is_import) {
        if (compiling_vm->global_symbols) free(compiling_vm->global_symbols);
        compiling_vm->global_symbols = malloc(sizeof(VMSymbol) * max_global_count);
        compiling_vm->global_symbol_count = max_global_count;
        for (int i = 0; i < max_global_count; i++) {
            strcpy(compiling_vm->global_symbols[i].name, global_debug_symbols[i].name);
            compiling_vm->global_symbols[i].addr = globals[i].addr;
            compiling_vm->global_symbols[i].start_ip = global_debug_symbols[i].start_ip;
            compiling_vm->global_symbols[i].end_ip = global_debug_symbols[i].end_ip;
        }

        if (compiling_vm->local_symbols) free(compiling_vm->local_symbols);
        compiling_vm->local_symbols = malloc(sizeof(VMLocalInfo) * debug_symbol_count);
        compiling_vm->local_symbol_count = debug_symbol_count;
        for (int i = 0; i < debug_symbol_count; i++) {
            strcpy(compiling_vm->local_symbols[i].name, debug_symbols[i].name);
            compiling_vm->local_symbols[i].stack_offset = debug_symbols[i].stack_offset;
            compiling_vm->local_symbols[i].start_ip = debug_symbols[i].start_ip;
            compiling_vm->local_symbols[i].end_ip = debug_symbols[i].end_ip;
        }
    }
    src = os;
    curr = oc;
    line = saved_line;
    current_file_start = ofs;
}

void parse(VM* vm, char *source) {
    compiling_vm = vm;
    // Code from the main script is file 0, unless the caller already named it.
    if (vm->source_file_count == 0) vm_add_source_file(vm, "main.mylo");
    current_file_id = 0;
    parse_internal(source, false);
}

void generate_binding_c_source(VM* vm, const char *output_filename) {
    compiling_vm = vm;
    FILE *fp = fopen(output_filename, "w");
    if (!fp) {
        printf("Failed to open output file\n");
        mylo_exit(1);
    }

    fprintf(fp, "#define MYLO_BINDING_MODE\n");
    c_gen_headers(fp);

    fprintf(fp, "// --- HOST API BRIDGE ---\n");
    fprintf(fp, "void (*host_vm_push)(VM*, double, int);\n");
    fprintf(fp, "double (*host_vm_pop)(VM*);\n");
    fprintf(fp, "int (*host_make_string)(VM*, const char*);\n");
    fprintf(fp, "double (*host_heap_alloc)(VM*, int);\n");
    fprintf(fp, "double* (*host_vm_resolve_ptr)(VM*, double);\n");
    fprintf(fp, "double (*host_vm_store_copy)(VM*, void*, size_t, const char*);\n");
    fprintf(fp, "double (*host_vm_store_ptr)(VM*, void*, const char*);\n");
    fprintf(fp, "void* (*host_vm_get_ref)(VM*, int, const char*);\n");
    fprintf(fp, "void (*host_vm_free_ref)(VM*, int);\n");
    fprintf(fp, "NativeFunc* host_natives_array;\n");
    fprintf(fp, "int (*host_vm_find_function)(VM*, const char*);\n");
    fprintf(fp, "void (*host_run_vm_from)(VM*, int, bool);\n");
    fprintf(fp, "#define vm_push (*host_vm_push)\n");
    fprintf(fp, "#define vm_pop (*host_vm_pop)\n");
    fprintf(fp, "#define make_string (*host_make_string)\n");
    fprintf(fp, "#define heap_alloc (*host_heap_alloc)\n");
    fprintf(fp, "#define vm_resolve_ptr (*host_vm_resolve_ptr)\n");
    fprintf(fp, "#define vm_store_copy (*host_vm_store_copy)\n");
    fprintf(fp, "#define vm_store_ptr (*host_vm_store_ptr)\n");
    fprintf(fp, "#define vm_get_ref (*host_vm_get_ref)\n");
    fprintf(fp, "#define vm_find_function (*host_vm_find_function)\n");
    fprintf(fp, "#define run_vm_from (*host_run_vm_from)\n");
    fprintf(fp, "#define vm_free_ref (*host_vm_free_ref)\n");
    fprintf(fp, "#define natives host_natives_array\n");

    c_gen_structs(fp);
    c_gen_ffi_wrappers(fp);

    fprintf(fp, "\n#undef make_string\n");
    fprintf(fp, "#undef heap_alloc\n");

    fprintf(
        fp,
        "\n#ifdef _WIN32\n__declspec(dllexport) void mylo_bind_lib(VM* vm, int start_index, MyloAPI* api) {\n#else\nvoid mylo_bind_lib(VM* vm, int start_index, MyloAPI* api) {\n#endif\n");
    fprintf(
        fp,
        "    host_vm_push = api->push;\n    host_vm_pop = api->pop;\n    host_make_string = api->make_string;\n    host_heap_alloc = api->heap_alloc;\n    host_vm_resolve_ptr = api->resolve_ptr;\n");

    fprintf(
        fp,
        "    host_vm_store_copy = api->store_copy;\n    host_vm_store_ptr = api->store_ptr;\n    host_vm_get_ref = api->get_ref;\n    host_vm_free_ref = api->free_ref;\n");
    fprintf(fp, "    host_vm_find_function = api->find_function;\n");
    fprintf(fp, "    host_run_vm_from = api->exec_vm_from;\n");
    fprintf(fp, "    host_natives_array = api->natives_array;\n");
    for (int i = 0; i < ffi_count; i++) fprintf(fp, "    host_natives_array[start_index + %d] = __wrapper_%d;\n", i, i);
    fprintf(fp, "}\n");

    fclose(fp);

    printf("\n");
    setTerminalColor(MyloFgBlue, MyloBgColorDefault);
    printf("----------------------------------------------------------------------------------------\n");
    setTerminalColor(MyloFgCyan, MyloBgColorDefault);
    printf("Binding generation complete. Wrapper C source code generated to: ");
    setTerminalColor(MyloFgMagenta, MyloBgColorDefault);
    printf(" %s\n", output_filename);
    setTerminalColor(MyloFgBlue, MyloBgColorDefault);
    printf("----------------------------------------------------------------------------------------\n\n");
    setTerminalColor(MyloFgDefault, MyloBgColorDefault);
    setTerminalColor(MyloFgWhite, MyloBgColorDefault);
    printf("  To build %s into an shared object you need:\n\n", output_filename);
    setTerminalColor(MyloFgYellow, MyloBgColorDefault);
    printf("    + ");
    setTerminalColor(MyloFgDefault, MyloBgColorDefault);
    printf("The Mylo VM header (vm.h), located in 'mylo-lang/src'\n");
    setTerminalColor(MyloFgYellow, MyloBgColorDefault);
    printf("    + ");
    setTerminalColor(MyloFgDefault, MyloBgColorDefault);
    printf("The Mylo Standard Library header (mylolib.h), located in 'mylo-lang/src'\n");
    setTerminalColor(MyloFgYellow, MyloBgColorDefault);
    printf("    + ");
    setTerminalColor(MyloFgDefault, MyloBgColorDefault);
    printf("A 'C' Compiler (GCC, MSVC, Clang, Zig etc.), referred to as ('cc' below.)\n");
    setTerminalColor(MyloFgYellow, MyloBgColorDefault);
    printf("    + ");
    setTerminalColor(MyloFgDefault, MyloBgColorDefault);
    printf("The Shared Object (.so) file to have the same name as your .mylo wrapper `libname.so`\n");
    setTerminalColor(MyloFgYellow, MyloBgColorDefault);
    printf("    + ");
    setTerminalColor(MyloFgDefault, MyloBgColorDefault);
    printf("Position independent code, so the .so can be loaded at runtime by the interpreter \n\n");
    setTerminalColor(MyloFgCyan, MyloBgColorDefault);
    printf("  ! ");
    setTerminalColor(MyloFgDefault, MyloBgColorDefault);
    printf("To build into a single executable instead, use --build on your main mylo file \n");
    setTerminalColor(MyloFgBlue, MyloBgColorDefault);
    printf("----------------------------------------------------------------------------------------\n");
    setTerminalColor(MyloFgYellow, MyloBgColorDefault);
    printf("  Example Command:\n\n");
    setTerminalColor(MyloFgWhite, MyloBgColorDefault);
    printf("     cc -shared -fPIC %s -Isrc/ -o libname.so\n", output_filename);
    setTerminalColor(MyloFgDefault, MyloBgColorDefault);
}

void compile_to_c_source(VM* vm, const char *output_filename) {
    compiling_vm = vm;
    FILE *fp = fopen(output_filename, "w");
    if (!fp) {
        printf("Failed to open output file\n");
        mylo_exit(1);
    }

    c_gen_headers(fp);
    c_gen_structs(fp);
    c_gen_ffi_wrappers(fp);

    fprintf(fp, "int bytecode[] = {\n");
    for (int i = 0; i < vm->code_size; i++) {
        fprintf(fp, "%d,", vm->bytecode[i]);
        if ((i + 1) % 16 == 0) fprintf(fp, "\n");
    }
    fprintf(fp, "};\n\n");

    fprintf(fp, "double constants[] = {\n");
    for (int i = 0; i < vm->const_count; i++) {
        fprintf(fp, "%f,", vm->constants[i]);
        if ((i + 1) % 8 == 0) fprintf(fp, "\n");
    }
    fprintf(fp, "};\n\n");

    fprintf(fp, "const char* string_pool[] = {\n");
    for (int i = 0; i < vm->str_count; i++) {
        fprintf(fp, "  \"");
        for (const char* p = vm->string_pool[i]; *p; p++) {
            char c = *p;
            if (c == '"') fprintf(fp, "\\\"");
            else if (c == '\\') fprintf(fp, "\\\\");
            else if (c == '\n') fprintf(fp, "\\n");
            else if (c == '\r') fprintf(fp, "\\r");
            else if (c == '?') fprintf(fp, "\\?");   // avoids trigraphs
            else if (c >= 32 && c <= 126) fprintf(fp, "%c", c);
            else fprintf(fp, "\\%03o", (unsigned char) c);   // octal can't swallow the next character
        }
        fprintf(fp, "\",\n");
    }
    fprintf(fp, "  0\n};\n\n");

    int sym_count = vm->global_symbol_count > 0 ? vm->global_symbol_count : 1;
    fprintf(fp, "VMSymbol global_symbols[%d] = {\n", sym_count);
    for (int i = 0; i < vm->global_symbol_count; i++) {
        fprintf(fp, "  {\"%s\", %d, %d, %d},\n", vm->global_symbols[i].name, vm->global_symbols[i].addr, vm->global_symbols[i].start_ip, vm->global_symbols[i].end_ip);
    }
    fprintf(fp, "};\n\n");

    int vm_func_count = vm->function_count > 0 ? vm->function_count : 1;
    fprintf(fp, "VMFunction vm_functions[%d] = {\n", vm_func_count);
    for (int i = 0; i < vm->function_count; i++) {
        fprintf(fp, "  {\"%s\", %d},\n", vm->functions[i].name, vm->functions[i].addr);
    }
    fprintf(fp, "};\n\n");

    // Main Entry Point
    fprintf(fp, "int main(int argc, char** argv) {\n");
    fprintf(fp, "    if (argc > 0 && argv[0]) {\n");
    fprintf(fp, "        char *last_slash = strrchr(argv[0], '/');\n");
    fprintf(fp, "#ifdef _WIN32\n");
    fprintf(fp, "        char *last_bslash = strrchr(argv[0], '\\\\');\n");
    fprintf(fp, "        if (last_bslash && (!last_slash || last_bslash > last_slash)) last_slash = last_bslash;\n");
    fprintf(fp, "#endif\n");
    fprintf(fp, "        if (last_slash) {\n");
    fprintf(fp, "            int dir_len = (int)(last_slash - argv[0]);\n");
    fprintf(fp, "            if (dir_len > 0 && dir_len < sizeof(mylo_exe_dir) - 1) {\n");
    fprintf(fp, "                strncpy(mylo_exe_dir, argv[0], dir_len);\n");
    fprintf(fp, "                mylo_exe_dir[dir_len] = '\\0';\n");
    fprintf(fp, "            }\n");
    fprintf(fp, "        }\n");
    fprintf(fp, "    }\n\n");
    // Instantiate VM on stack or heap
    fprintf(fp, "    VM vm;\n");
    fprintf(fp, "    vm_init(&vm);\n\n");

    fprintf(fp, "    // Load Embedded Code\n");
    fprintf(fp, "    vm.code_size = %d;\n", vm->code_size);
    fprintf(fp, "    memcpy(vm.bytecode, bytecode, sizeof(bytecode));\n\n");

    fprintf(fp, "    vm.const_count = %d;\n", vm->const_count);
    fprintf(fp, "    memcpy(vm.constants, constants, sizeof(constants));\n\n");

    fprintf(fp, "    // Strings are unique, so interning them in order keeps their ids.\n");
    fprintf(fp, "    for (int i = 0; i < %d; i++) make_string(&vm, string_pool[i]);\n\n", vm->str_count);
    fprintf(fp, "    vm.global_symbol_count = %d;\n", vm->global_symbol_count);
    fprintf(fp, "    vm.global_symbols = malloc(sizeof(VMSymbol) * %d);\n", sym_count);
    fprintf(fp, "    memcpy(vm.global_symbols, global_symbols, sizeof(VMSymbol) * vm.global_symbol_count);\n\n");
    fprintf(fp, "    vm.function_count = %d;\n", vm->function_count);
    fprintf(fp, "    memcpy(vm.functions, vm_functions, sizeof(VMFunction) * vm.function_count);\n\n");
    fprintf(fp, "    // Register Standard Library\n");
    fprintf(fp, "    int i = 0;\n");
    fprintf(fp, "    while (std_library[i].name != NULL) {\n");
    // NOTE: Use vm.natives here since we are inside main() using the 'vm' instance
    fprintf(fp, "        vm.natives[i] = std_library[i].func;\n");
    fprintf(fp, "        i++;\n");
    fprintf(fp, "    }\n");

    fprintf(fp, "    // Register FFI Wrappers\n");
    for (int k = 0; k < ffi_count; k++) fprintf(fp, "    vm.natives[i + %d] = __wrapper_%d;\n", k, k);

    fprintf(fp, "\n    // Run\n");
    fprintf(fp, "    run_vm(&vm, false);\n");
    fprintf(fp, "    vm_cleanup(&vm);\n");
    fprintf(fp, "    return 0;\n");
    fprintf(fp, "}\n");

    fclose(fp);

    printf("\n");
    setTerminalColor(MyloFgBlue, MyloBgColorDefault);
    printf("----------------------------------------------------------------------------------------\n");
    setTerminalColor(MyloFgCyan, MyloBgColorDefault);
    printf("Build complete. File: ");
    setTerminalColor(MyloFgMagenta, MyloBgColorDefault);
    printf(" %s\n", output_filename);
    setTerminalColor(MyloFgBlue, MyloBgColorDefault);
    printf("----------------------------------------------------------------------------------------\n\n");
    setTerminalColor(MyloFgDefault, MyloBgColorDefault);

    setTerminalColor(MyloFgWhite, MyloBgColorDefault);
    printf("  To build %s into an executable you need:\n\n", output_filename);
    setTerminalColor(MyloFgYellow, MyloBgColorDefault);
    printf("    + ");
    setTerminalColor(MyloFgDefault, MyloBgColorDefault);
    printf("The Mylo VM implementation code (vm.c and vm.h), located in 'mylo-lang/src'\n");
    setTerminalColor(MyloFgYellow, MyloBgColorDefault);
    printf("    + ");
    setTerminalColor(MyloFgDefault, MyloBgColorDefault);
    printf("The Mylo Standard Library (mylolib.c and mylolib.h), located in 'mylo-lang/src'\n");
    setTerminalColor(MyloFgYellow, MyloBgColorDefault);
    printf("    + ");
    setTerminalColor(MyloFgDefault, MyloBgColorDefault);
    printf("A 'C' Compiler (GCC, MSVC, Clang, Zig etc.), referred to as ('cc' below.)\n");
    setTerminalColor(MyloFgYellow, MyloBgColorDefault);
    printf("    + ");
    setTerminalColor(MyloFgDefault, MyloBgColorDefault);
    printf("Link the C Standard Math Library and any other libraries you are using (-lm below)\n\n");


    setTerminalColor(MyloFgBlue, MyloBgColorDefault);
    printf("----------------------------------------------------------------------------------------\n");
    setTerminalColor(MyloFgYellow, MyloBgColorDefault);
    printf("  Example Command:\n\n");
    setTerminalColor(MyloFgWhite, MyloBgColorDefault);
    printf("     cc %s src/vm.c src/mylolib.c -Isrc/ -o mylo_executable -lm\n\n", output_filename);
    setTerminalColor(MyloFgDefault, MyloBgColorDefault);
}

void compile_repl(VM* vm, char *source, int *out_start_ip) {
    compiling_vm = vm;
    current_file_start = source;
    line = 1;

    src = source;
    next_token();
    *out_start_ip = vm->code_size;

    if (curr.type == TK_EOF) return;
    reject_compound_op();

    if (curr.type == TK_FN) function();
    else if (curr.type == TK_STRUCT) struct_decl();
    else if (curr.type == TK_LBRACE || curr.type == TK_IF || curr.type == TK_FOR ||
             curr.type == TK_FOREVER || curr.type == TK_PRINT || curr.type == TK_IMPORT ||
             curr.type == TK_RET || curr.type == TK_BREAK || curr.type == TK_CONTINUE ||
             curr.type == TK_ENUM || curr.type == TK_REGION || curr.type == TK_CLEAR ||
             curr.type == TK_MONITOR || curr.type == TK_CFN) {
        statement();
    } else if (curr.type == TK_ID) {
        int saved_code_size = vm->code_size;
        int saved_line = line;

        statement();

        if (curr.type != TK_EOF) {
            vm->code_size = saved_code_size;
            src = source;
            line = saved_line;
            next_token();
            expression();
        }
    } else {
        expression();
    }
    reject_compound_op();
    emit(OP_HLT);

    if (vm->global_symbols) free(vm->global_symbols);
    vm->global_symbols = malloc(sizeof(VMSymbol) * max_global_count);
    vm->global_symbol_count = max_global_count;
    for (int i = 0; i < max_global_count; i++) {
        strcpy(vm->global_symbols[i].name, global_debug_symbols[i].name);
        vm->global_symbols[i].addr = global_debug_symbols[i].addr;
        vm->global_symbols[i].start_ip = global_debug_symbols[i].start_ip;
        vm->global_symbols[i].end_ip = global_debug_symbols[i].end_ip;
    }
}

// Copies the host executable and appends the current program's bytecode
void create_standalone_executable(VM* vm, const char* output_filename, const char* host_exe_path) {
    FILE* host = fopen(host_exe_path, "rb");
    if (!host) {
        printf("Error: Could not open host executable '%s'\n", host_exe_path);
        exit(1);
    }

    FILE* out = fopen(output_filename, "wb");
    if (!out) {
        printf("Error: Could not create output file '%s'\n", output_filename);
        fclose(host);
        exit(1);
    }

    // 1. Copy the Host Executable (The VM itself)
    char buffer[4096];
    size_t n;
    while ((n = fread(buffer, 1, sizeof(buffer), host)) > 0) {
        fwrite(buffer, 1, n, out);
    }

    // 2. Append Bytecode
    fwrite(vm->bytecode, sizeof(int), vm->code_size, out);

    // 3. Append Constants
    fwrite(vm->constants, sizeof(double), vm->const_count, out);

    // 4. Append String Pool, each string followed by its terminating zero.
    long string_bytes = 0;
    for (int i = 0; i < vm->str_count; i++) {
        size_t len = strlen(vm->string_pool[i]) + 1;
        fwrite(vm->string_pool[i], 1, len, out);
        string_bytes += (long)len;
    }

    fwrite(vm->dependencies, sizeof(Dependency), vm->dependency_count, out);
    fwrite(vm->global_symbols, sizeof(VMSymbol), vm->global_symbol_count, out);
    fwrite(vm->functions, sizeof(VMFunction), vm->function_count, out);
    fwrite(ffi_blocks, sizeof(FFIBlock), ffi_count, out);
    // 5. Append Footer (The Metadata)
    StandaloneFooter footer;
    footer.dependency_size = vm->dependency_count * sizeof(Dependency);
    strcpy(footer.magic, MYLO_MAGIC);
    footer.bytecode_size = vm->code_size * sizeof(int);
    footer.const_size = vm->const_count * sizeof(double);
    footer.string_size = string_bytes;
    footer.symbol_size = vm->global_symbol_count * sizeof(VMSymbol);
    footer.function_size = vm->function_count * sizeof(VMFunction);
    footer.ffi_size = ffi_count * sizeof(FFIBlock);
    fwrite(&footer, sizeof(StandaloneFooter), 1, out);

    // Cleanup
    fclose(host);
    fclose(out);

    // Make executable (Unix-like systems only, ignored on Windows)
#ifndef _WIN32
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "chmod +x %s", output_filename);
    system(cmd);
#endif

    printf("Successfully created standalone executable: %s\n", output_filename);
}

typedef void (*StandaloneBindFunc)(VM *, int, MyloAPI *);

bool load_self_contained(VM* vm, const char* exe_path) {
    FILE* f = fopen(exe_path, "rb");
    if (!f) return false;

    // Check Footer
    fseek(f, -((long)sizeof(StandaloneFooter)), SEEK_END);
    StandaloneFooter footer;
    if (fread(&footer, sizeof(StandaloneFooter), 1, f) != 1) { fclose(f); return false; }
    if (strcmp(footer.magic, MYLO_MAGIC) != 0) { fclose(f); return false; }

    long total_payload_size = footer.bytecode_size + footer.const_size + footer.string_size + footer.dependency_size + footer.symbol_size + footer.function_size + footer.ffi_size;
    fseek(f, -(total_payload_size + (long)sizeof(StandaloneFooter)), SEEK_END);

    // 1. Read Bytecode
    vm->code_size = footer.bytecode_size / sizeof(int);
    if (vm->code_size > vm->max_code) mylo_limit_error(vm, "This program is too large", "max_code", vm->max_code);
    fread(vm->bytecode, sizeof(int), vm->code_size, f);

    // 2. Read Constants
    vm->const_count = footer.const_size / sizeof(double);
    if (vm->const_count > vm->max_constants) mylo_limit_error(vm, "Too many constants", "max_constants", vm->max_constants);
    fread(vm->constants, sizeof(double), vm->const_count, f);

    // 3. Read Strings, which are stored one after another, each ending in a zero byte.
    if (footer.string_size > 0) {
        char* strings = malloc(footer.string_size + 1);
        if (!strings) { fclose(f); return false; }
        fread(strings, 1, footer.string_size, f);
        strings[footer.string_size] = '\0';
        vm->str_count = 0;
        for (long pos = 0; pos < footer.string_size; ) {
            // Interning in order keeps each string's id, since the pool was unique.
            make_string(vm, strings + pos);
            pos += (long)strlen(strings + pos) + 1;
        }
        free(strings);
    }

    // 4. Read Dependencies (Store in temporary memory so we can read symbols next)
    int dep_count = footer.dependency_size / sizeof(Dependency);
    Dependency* deps = NULL;
    if (dep_count > 0) {
        deps = malloc(footer.dependency_size);
        fread(deps, sizeof(Dependency), dep_count, f);
    }

    // 5. Read Symbols sequentially!
    int symbol_count = footer.symbol_size / sizeof(VMSymbol);
    vm->global_symbol_count = symbol_count;
    vm->global_symbols = malloc(footer.symbol_size);
    fread(vm->global_symbols, sizeof(VMSymbol), symbol_count, f);

    // 5b. Read Functions sequentially!
    int func_count = footer.function_size / sizeof(VMFunction);
    vm->function_count = func_count;
    fread(vm->functions, sizeof(VMFunction), func_count, f);

    // 5c. Read FFI Blocks sequentially!
    int ffi_block_count = (int)(footer.ffi_size / sizeof(FFIBlock));
    if (ffi_block_count > 0) {
        fread(ffi_blocks, sizeof(FFIBlock), ffi_block_count, f);
        ffi_count = ffi_block_count;
        int std_count = 0;
        while (std_library[std_count].name != NULL) std_count++;
        for (int i = 0; i < ffi_count; i++) {
            if (ffi_blocks[i].is_cfn) {
                void *sym = get_symbol(NULL, ffi_blocks[i].c_symbol_name);
                if (!sym) sym = get_symbol(NULL, ffi_blocks[i].func_name);
                ffi_blocks[i].native_symbol = sym;
                ffi_blocks[i].is_bound = (sym != NULL);
                vm->natives[std_count + i] = dynamic_cfn_invoker;
            }
        }
    }

    // 6. Bind Dependencies
    if (dep_count > 0) {
        // Prepare API for binding
        MyloAPI api;
        api.push = vm_push;
        api.pop = vm_pop;
        api.make_string = make_string;
        api.heap_alloc = heap_alloc;
        api.resolve_ptr = vm_resolve_ptr;
        api.store_copy = vm_store_copy;
        api.store_ptr = vm_store_ptr;
        api.get_ref = vm_get_ref;
        api.free_ref = vm_free_ref;
        api.natives_array = vm->natives;
        api.string_pool = vm->string_pool;
        api.find_function = vm_find_function;
        api.exec_vm_from = run_vm_from;

        for (int i = 0; i < dep_count; i++) {
            printf("Loading ... %s\n", deps[i].name);
            void* lib = load_library(deps[i].name);

            if (!lib) {
                char exe_path_buf[1024];
                const char* clean_name = deps[i].name;

                // Strip the "./" prefix injected by get_lib_name on Unix systems
                if (strncmp(clean_name, "./", 2) == 0) clean_name += 2;

                snprintf(exe_path_buf, sizeof(exe_path_buf), "%s/%s", mylo_exe_dir, clean_name);
                lib = load_library(exe_path_buf);
            }
            
            if (!lib) {
                char *pathvar;
                pathvar = getenv("MYLO_LIBS");
                printf("MYLO_LIBS=%s", pathvar ? pathvar : "(null)");
                if (pathvar && (strlen(deps[i].name) > 3)) {
                    char pathbind[1024] = "";
                    strcat(pathbind, pathvar);
                    strcat(pathbind, deps[i].name + 2);
                    printf("Attempting to load from MYLO_LIBS (%s)\n", pathvar); 
                    lib = load_library(pathbind);
                }
            }

            if (!lib) {
                printf("Runtime Error: Could not load dependency '%s'\n", deps[i].name);
                exit(1);
            }

            StandaloneBindFunc binder = (StandaloneBindFunc)get_symbol(lib, "mylo_bind_lib");
            if (!binder) {
                printf("Runtime Error: Library '%s' is not a valid Mylo module.\n", deps[i].name);
                exit(1);
            }

            binder(vm, deps[i].start_index, &api);
        }
        free(deps);
    }

    fclose(f);
    return true;
}

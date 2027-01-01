#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <stdbool.h>
#include <ctype.h>
#include "vm.h"
#include <setjmp.h>
#include <stdarg.h>

#include "mylolib.h"
// Loader
#ifdef _WIN32
    #define _WINSOCKAPI_    // stops windows.h including winsock.h
    #include <windows.h>
    #define EXT ".dll"
#else
    #include <dlfcn.h>
    #define EXT ".so"
#endif

// --- Global Instance ---
// VM vm; // REMOVED GLOBAL VM
MyloConfigType MyloConfig = {false, false, false, NULL, NULL, NULL};
char mylo_exe_dir[1024] = ".";

// --- Opcodes String Representation ---
const char *OP_NAMES[] = {
    "PSH_NUM", "PSH_STR",
    "ADD", "SUB", "MUL", "DIV", "MOD",
    "LT", "EQ", "GT", "GE", "LE", "NEQ",
    "SET", "GET", "LVAR", "SVAR",
    "JMP", "JZ", "JNZ",
    "CALL", "RET",
    "PRN", "HLT", "CAT",
    "ALLOC", "HSET", "HGET", "DUP", "DUP2",
    "POP",
    "NATIVE",
    "ARR", "AGET", "ALEN", "SLICE",
    "MAP", "ASET",
    "MK_BYTES",
    "SLICE_SET",
    "IT_KEY", "IT_VAL", "IT_DEF",
    "EMBED",
    "MAKE_ARR",
    "NEW_REG", "DEL_REG", "SET_CTX",
    "NEW_ARENA_PUSH", "PUSH_CTX", "POP_CTX", "FREE_ARENA",
    "MONITOR",
    "CAST",
    "CHECK_TYPE",
    "RANGE","SCOPE_ENTER", "SCOPE_EXIT",
    "DEBUGGER",
    "PSH_ENUM",
    "CAST_ARR"
};


void mylo_exit(int code) {
    if (MyloConfig.error_callback) {
        MyloConfig.error_callback("Mylo called `Exit()`");
    }
    if (MyloConfig.repl_jmp_buf) {
        longjmp(*(jmp_buf*)MyloConfig.repl_jmp_buf, 1);
    }
    exit(1);
}

void mylo_runtime_error(VM* vm, const char* fmt, ...) {
    char buffer[1024];
    va_list args;
    va_start(args, fmt);

    int line = (vm->lines && vm->ip > 0) ? vm->lines[vm->ip - 1] : 0;
    vsnprintf(buffer, 1024, fmt, args);
    // A debugger reports the error itself, through the error callback.
    if (!(MyloConfig.debug_mode && MyloConfig.error_callback)) {
        printf("[Line %d] Runtime Error: %s\n", line, buffer);
    }

    va_end(args);
    if (MyloConfig.debug_mode && MyloConfig.error_callback) {
        MyloConfig.error_callback(buffer);
        if (MyloConfig.repl_jmp_buf) {
            longjmp(*(jmp_buf*)MyloConfig.repl_jmp_buf, 1);
        }
        mylo_exit(1);
    }

    if (MyloConfig.repl_jmp_buf) {
        longjmp(*(jmp_buf*)MyloConfig.repl_jmp_buf, 1);
    } else {
        mylo_exit(1);
    }
}


void mylo_limit_error(VM* vm, const char* what, const char* key, long long limit) {
    char message[512];
    snprintf(message, sizeof(message),
             "%s (%s = %lld). Raise it in mylovm.conf or with -X %s=<value>.", what, key, limit, key);
    // Before the program starts there's no line to report, so this is a plain fatal error.
    if (vm && vm->ip > 0) mylo_runtime_error(vm, "%s", message);
    fprintf(stderr, "Error: %s\n", message);
    if (MyloConfig.error_callback) MyloConfig.error_callback(message);
    if (MyloConfig.repl_jmp_buf) longjmp(*(jmp_buf*)MyloConfig.repl_jmp_buf, 1);
    exit(1);
}

#define RUNTIME_ERROR(fmt, ...) mylo_runtime_error(vm, fmt, ##__VA_ARGS__)
#define CHECK_STACK(count) if (vm->sp < (count) - 1) RUNTIME_ERROR("Stack Underflow")
#define CHECK_OBJ(depth) if (vm->stack_types[vm->sp - (depth)] != T_OBJ) RUNTIME_ERROR("Expected Object/Array")

// --- Helpers ---

int get_type_size(int heap_type) {
    switch(heap_type) {
        case TYPE_U8:
        case TYPE_I8:
        case TYPE_BYTES:
        case TYPE_BOOL:
        case TYPE_BOOL_ARRAY: return 1;
        case TYPE_U16:
        case TYPE_I16:
        case TYPE_F16:        return 2;
        case TYPE_U32:
        case TYPE_I32:
        case TYPE_F32:        return 4;
        case TYPE_U64:
        case TYPE_I64:
        case TYPE_F64:
        default: return 8;
    }
}

// Simple Hash (djb2)
unsigned long vm_hash_str(const char *str) {
    unsigned long hash = 5381;
    int c;
    while ((c = *str++)) hash = ((hash << 5) + hash) + c;
    return hash;
}

// --- Reference Management ---

// [REPLACEMENT] Recursive Deep Evacuation
double vm_evacuate_object(VM* vm, double ptr_val, int target_head) {
    return ptr_val; // Evacuation not needed with GC
}
#define MAX_REFS 1024
typedef struct {
    void* ptr;
    unsigned long type_hash;
    bool is_copy;
} RefEntry;

static RefEntry ref_store[MAX_REFS];
static int ref_next_id = 0;

double vm_store_copy(VM* vm, void* data, size_t size, const char* type_name) {
    if (ref_next_id >= MAX_REFS) {
        printf("Runtime Error: Reference limit reached\n");
        return -1.0;
    }
    void* copy = malloc(size);
    if (!copy) return -1.0;
    memcpy(copy, data, size);

    int id = ref_next_id++;
    ref_store[id].ptr = copy;
    ref_store[id].type_hash = vm_hash_str(type_name);
    ref_store[id].is_copy = true;
    return (double)id;
}

double vm_store_ptr(VM* vm, void* ptr, const char* type_name) {
    if (ref_next_id >= MAX_REFS) return -1.0;
    int id = ref_next_id++;
    ref_store[id].ptr = ptr;
    ref_store[id].type_hash = vm_hash_str(type_name);
    ref_store[id].is_copy = false;
    return (double)id;
}

void* vm_get_ref(VM* vm, int id, const char* expected_type_name) {
    if (id < 0 || id >= ref_next_id) return NULL;
    unsigned long expected_hash = vm_hash_str(expected_type_name);
    if (ref_store[id].type_hash != expected_hash) return NULL;
    return ref_store[id].ptr;
}

void vm_free_ref(VM* vm, int id) {
    if (id >= 0 && id < ref_next_id) {
        if (ref_store[id].is_copy && ref_store[id].ptr) free(ref_store[id].ptr);
        ref_store[id].ptr = NULL;
        ref_store[id].type_hash = 0;
    }
}

void init_arena(VM* vm, int id) {
    if (id < 0 || id >= MAX_ARENAS) return;

    vm->arenas[id].generation = (vm->arenas[id].generation + 1) & 0x3FFF;
    if (vm->arenas[id].generation == 0) vm->arenas[id].generation = 1;

    if (vm->arenas[id].memory == NULL) {
        int initial = vm->heap_initial > 0 ? vm->heap_initial : DEFAULT_ARENA_SLOTS;
        if (vm->heap_max > 0 && initial > vm->heap_max) initial = vm->heap_max;
        vm->arenas[id].capacity = initial;
        vm->arenas[id].memory = (double*)calloc(vm->arenas[id].capacity, sizeof(double));
        vm->arenas[id].types = (int*)calloc(vm->arenas[id].capacity, sizeof(int));
    }

    vm->arenas[id].head = 0;
    vm->arenas[id].active = true;

    if (!vm->arenas[id].memory || !vm->arenas[id].types) {
        fprintf(stderr, "Critical: Failed to allocate Arena %d\n", id);
        mylo_exit(1);
    }
}

void free_arena(VM* vm, int id) {
    if (id < 0 || id >= MAX_ARENAS) return;
    if (vm->arenas[id].memory) {
        free(vm->arenas[id].memory);
        vm->arenas[id].memory = NULL;
    }
    if (vm->arenas[id].types) {
        free(vm->arenas[id].types);
        vm->arenas[id].types = NULL;
    }
    vm->arenas[id].active = false;
    vm->arenas[id].head = 0;
    vm->arenas[id].capacity = 0;
}

double* vm_resolve_ptr(VM* vm, double ptr_val) {
    int id = UNPACK_ARENA(ptr_val);
    int offset = UNPACK_OFFSET(ptr_val);
    int gen = UNPACK_GEN(ptr_val);

    if (id < 0 || id >= MAX_ARENAS) return NULL;
    if (!vm->arenas[id].active) return NULL;
    if (vm->arenas[id].generation != gen) return NULL;
    if (offset < 0 || offset >= vm->arenas[id].capacity) return NULL;
    return &vm->arenas[id].memory[offset];
}

double* vm_resolve_ptr_safe(VM* vm, double ptr_val) {
    return vm_resolve_ptr(vm, ptr_val);
}

int* vm_resolve_type(VM* vm, double ptr_val) {
    int id = UNPACK_ARENA(ptr_val);
    int offset = UNPACK_OFFSET(ptr_val);
    int gen = UNPACK_GEN(ptr_val);

    if (id < 0 || id >= MAX_ARENAS) return NULL;
    if (!vm->arenas[id].active) return NULL;
    if (vm->arenas[id].generation != gen) return NULL;
    if (offset < 0 || offset >= vm->arenas[id].capacity) return NULL;
    return &vm->arenas[id].types[offset];
}

void vm_cleanup(VM* vm) {
    if (vm->bytecode) { free(vm->bytecode); vm->bytecode = NULL; }
    if (vm->lines) { free(vm->lines); vm->lines = NULL; }
    if (vm->stack) { free(vm->stack); vm->stack = NULL; }
    if (vm->stack_types) { free(vm->stack_types); vm->stack_types = NULL; }
    if (vm->globals) { free(vm->globals); vm->globals = NULL; }
    if (vm->global_types) { free(vm->global_types); vm->global_types = NULL; }
    if (vm->constants) { free(vm->constants); vm->constants = NULL; }

    for (int i = 0; i < MAX_ARENAS; i++) free_arena(vm, i);
    if (vm->string_pool) {
        for (int i = 0; i < vm->str_count; i++) free(vm->string_pool[i]);
        free(vm->string_pool);
        vm->string_pool = NULL;
    }
    if (vm->scratch) { free(vm->scratch); vm->scratch = NULL; }
    if (vm->file_ids) { free(vm->file_ids); vm->file_ids = NULL; }
    if (vm->source_files) { free(vm->source_files); vm->source_files = NULL; }
    vm->source_file_count = 0;

    for (int i = 0; i < ref_next_id; i++) {
        if (ref_store[i].is_copy && ref_store[i].ptr) free(ref_store[i].ptr);
        ref_store[i].ptr = NULL;
    }
    ref_next_id = 0;

    vm->sp = -1; vm->ip = 0; vm->str_count = 0;
    if (vm->global_symbols) { free(vm->global_symbols); vm->global_symbols = NULL; }
    if (vm->local_symbols) { free(vm->local_symbols); vm->local_symbols = NULL; }
}

void register_stdlib(VM* vm) {
    int i = 0;
    while (std_library[i].name != NULL) {
        vm->natives[i] = std_library[i].func;
        i++;
    }
}

void vm_init(VM* vm) {
    vm->scope_sp = 0;
    vm->arena_sp = 0;
    if (vm->bytecode) {
        vm->sp = -1;
        vm->ip = 0;
        vm->fp = 0;
        vm->code_size = 0;
        for (int i = 0; i < vm->str_count; i++) { free(vm->string_pool[i]); vm->string_pool[i] = NULL; }
        vm->str_count = 0;
        vm->const_count = 0;
        vm->function_count = 0;
        vm->output_mem_pos = 0;
        vm->output_char_buffer[0] = '\0';
        vm->source_file_count = 0;
        vm->global_symbol_count = 0;
        vm->local_symbol_count = 0;
        vm->cli_debug_mode = false;
        vm->last_debug_line = -1;
        vm->dependency_count = 0;

        memset(vm->natives, 0, sizeof(vm->natives));
        memset(vm->globals, 0, MAX_GLOBALS * sizeof(double));
        memset(vm->global_types, 0, MAX_GLOBALS * sizeof(int));

        for (int i = 0; i < ref_next_id; i++) {
            if (ref_store[i].is_copy && ref_store[i].ptr) free(ref_store[i].ptr);
            ref_store[i].ptr = NULL;
        }
        ref_next_id = 0;

        // Reset Arena 0 (Main Heap) - Reuse Memory!
        if (vm->arenas[0].memory) {
            size_t used = vm->arenas[0].head;
            if (used > 0) {
                memset(vm->arenas[0].memory, 0, used * sizeof(double));
                memset(vm->arenas[0].types, 0, used * sizeof(int));
            }
            vm->arenas[0].generation = (vm->arenas[0].generation + 1) & 0x3FFF;
            if (vm->arenas[0].generation == 0) vm->arenas[0].generation = 1;
            vm->arenas[0].head = 0;
            vm->arenas[0].active = true;
        } else {
            init_arena(vm, 0);
        }

        // Free other regions
        for (int i = 1; i < MAX_ARENAS; i++) {
            free_arena(vm, i);
        }
        vm->current_arena = 0;
        vm->arena_sp = 0;

        if (vm->global_symbols) { free(vm->global_symbols); vm->global_symbols = NULL; }
        if (vm->local_symbols) { free(vm->local_symbols); vm->local_symbols = NULL; }

        register_stdlib(vm);
        return;
    }

    // Cold Start: the limits come from the current VM options.
    vm->stack_capacity = MyloVMOpts.stack_size;
    vm->max_strings = MyloVMOpts.max_strings;
    vm->max_string_length = MyloVMOpts.max_string_length;
    vm->max_code = MyloVMOpts.max_code;
    vm->max_constants = MyloVMOpts.max_constants;
    vm->heap_initial = MyloVMOpts.heap_initial;
    vm->heap_max = MyloVMOpts.heap_max;

    vm->bytecode = (int*)malloc((size_t)vm->max_code * sizeof(int));
    vm->lines    = (int*)malloc((size_t)vm->max_code * sizeof(int));
    vm->file_ids = (int*)calloc((size_t)vm->max_code, sizeof(int));
    vm->source_files = calloc(MAX_SOURCE_FILES, sizeof(*vm->source_files));
    vm->source_file_count = 0;

    vm->stack       = (double*)calloc((size_t)vm->stack_capacity, sizeof(double));
    vm->stack_types = (int*)calloc((size_t)vm->stack_capacity, sizeof(int));
    vm->globals      = (double*)calloc(MAX_GLOBALS, sizeof(double));
    vm->global_types = (int*)calloc(MAX_GLOBALS, sizeof(int));

    vm->constants = (double*)malloc((size_t)vm->max_constants * sizeof(double));
    vm->string_pool = (char**)calloc((size_t)vm->max_strings, sizeof(char*));
    vm->scratch = (char*)malloc((size_t)vm->max_string_length * 2 + 64);
    memset(vm->arenas, 0, sizeof(vm->arenas));

    if (!vm->bytecode || !vm->lines || !vm->file_ids || !vm->source_files || !vm->stack || !vm->stack_types ||
        !vm->globals || !vm->global_types || !vm->constants || !vm->string_pool || !vm->scratch) {
        fprintf(stderr, "Critical Error: Failed to allocate VM memory. Check the sizes in mylovm.conf.\n");
        mylo_exit(1);
    }

    init_arena(vm, 0);
    vm->current_arena = 0;
    vm->arena_sp = 0;

    vm->sp = -1;
    vm->ip = 0;
    vm->fp = 0;
    vm->code_size = 0;
    vm->str_count = 0;
    vm->const_count = 0;
    vm->function_count = 0;
    vm->output_mem_pos = 0;
    vm->output_char_buffer[0] = '\0';
    vm->global_symbols = NULL;
    vm->global_symbol_count = 0;
    vm->local_symbols = NULL;
    vm->local_symbol_count = 0;
    vm->source_code = NULL;
    vm->cli_debug_mode = false;
    vm->last_debug_line = -1;
    vm->dependency_count = 0;
    memset(vm->natives, 0, sizeof(vm->natives));
    register_stdlib(vm);
}

double heap_alloc(VM* vm, int size) {
    int id = vm->current_arena;
    if (id < 0 || id >= MAX_ARENAS) id = 0;
    if (!vm->arenas[id].active) init_arena(vm, id);

    if (vm->arenas[id].head + size >= vm->arenas[id].capacity) {
        // An offset has PTR_OFFSET_BITS bits, so an arena can't address more than that.
        long long limit = MAX_ARENA_SLOTS;
        if (vm->heap_max > 0 && vm->heap_max < limit) limit = vm->heap_max;
        long long needed = (long long)vm->arenas[id].head + size + 1;
        if (size < 0 || needed > limit) {
            if (vm->heap_max > 0 && vm->heap_max < MAX_ARENA_SLOTS)
                mylo_limit_error(vm, "Out of memory: an arena reached its size limit", "heap_max", vm->heap_max);
            mylo_runtime_error(vm, "Out of memory: an arena can't hold more than %d slots", MAX_ARENA_SLOTS);
        }
        long long grown = (long long)vm->arenas[id].capacity * 2;
        if (grown < needed + 1024) grown = needed + 1024;
        if (grown > limit) grown = limit;
        int new_cap = (int)grown;
        double* new_mem = (double*)realloc(vm->arenas[id].memory, new_cap * sizeof(double));
        int* new_types = (int*)realloc(vm->arenas[id].types, new_cap * sizeof(int));
        if (!new_mem || !new_types) {
            fprintf(stderr, "Critical: Heap Allocation Failed in Arena %d\n", id);
            mylo_exit(1);
        }
        memset(new_mem + vm->arenas[id].capacity, 0, (new_cap - vm->arenas[id].capacity) * sizeof(double));
        memset(new_types + vm->arenas[id].capacity, 0, (new_cap - vm->arenas[id].capacity) * sizeof(int));
        vm->arenas[id].memory = new_mem;
        vm->arenas[id].types = new_types;
        vm->arenas[id].capacity = new_cap;
    }
    int offset = vm->arenas[id].head;
    vm->arenas[id].head += size;
    return PACK_PTR(vm->arenas[id].generation, id, offset);
}

void vm_push(VM* vm, double val, int type) {
    if (vm->sp >= vm->stack_capacity - 1) mylo_limit_error(vm, "Stack overflow", "stack_size", vm->stack_capacity);
    vm->sp++;
    vm->stack[vm->sp] = val;
    vm->stack_types[vm->sp] = type;
}

double vm_pop(VM* vm) {
    CHECK_STACK(1);
    return vm->stack[vm->sp--];
}

int make_string(VM* vm, const char *s) {
    for (int j = 0; j < vm->str_count; j++) {
        if (strcmp(vm->string_pool[j], s) == 0) return j;
    }
    if (vm->str_count >= vm->max_strings) mylo_limit_error(vm, "String pool overflow", "max_strings", vm->max_strings);
    size_t len = strlen(s);
    if (len > (size_t)vm->max_string_length) len = (size_t)vm->max_string_length;
    char* copy = (char*)malloc(len + 1);
    if (!copy) {
        fprintf(stderr, "Critical: Out of memory storing a string\n");
        mylo_exit(1);
    }
    memcpy(copy, s, len);
    copy[len] = '\0';
    vm->string_pool[vm->str_count] = copy;
    return vm->str_count++;
}

int make_const(VM* vm, double val) {
    for (int i = 0; i < vm->const_count; i++) {
        if (vm->constants[i] == val) return i;
    }
    if (vm->const_count >= vm->max_constants) mylo_limit_error(vm, "Too many constants", "max_constants", vm->max_constants);
    vm->constants[vm->const_count] = val;
    return vm->const_count++;
}

const char* vm_string(VM* vm, int id) {
    if (!vm || !vm->string_pool || id < 0 || id >= vm->str_count || !vm->string_pool[id]) return "";
    return vm->string_pool[id];
}

int vm_add_source_file(VM* vm, const char* path) {
    if (!vm->source_files) return 0;
    for (int i = 0; i < vm->source_file_count; i++) {
        if (strcmp(vm->source_files[i], path) == 0) return i;
    }
    if (vm->source_file_count >= MAX_SOURCE_FILES) return 0;
    snprintf(vm->source_files[vm->source_file_count], MYLO_VM_PATH_LENGTH, "%s", path);
    return vm->source_file_count++;
}

const char* vm_source_file_at(VM* vm, int ip) {
    if (!vm->file_ids || !vm->source_files || ip < 0 || ip >= vm->code_size) return "";
    int id = vm->file_ids[ip];
    if (id < 0 || id >= vm->source_file_count) return "";
    return vm->source_files[id];
}

// Writes a value's text for string joining, into at most cap bytes.
static void string_operand(VM* vm, double v, int t, char* out, size_t cap) {
    if (t == T_STR) snprintf(out, cap, "%s", vm_string(vm, (int)v));
    else if (t == T_ENUM) snprintf(out, cap, "%s", vm_string(vm, (int)(((unsigned long long)v >> 16) & 0xFFFF)));
    else snprintf(out, cap, "%g", v);
}

// Joins two values into a new interned string, using the VM's scratch buffer.
static int join_strings(VM* vm, double a, int ta, double b, int tb) {
    // Each half holds up to max_string_length bytes plus room for a formatted number.
    size_t half = (size_t)vm->max_string_length + 32;
    char* left = vm->scratch;
    char* right = vm->scratch + half;
    string_operand(vm, a, ta, left, half);
    string_operand(vm, b, tb, right, half);
    size_t max = (size_t)vm->max_string_length;
    size_t ll = strlen(left);
    size_t rl = strlen(right);
    if (ll > max) ll = max;
    if (ll + rl > max) rl = max - ll;
    memmove(left + ll, right, rl);
    left[ll + rl] = '\0';
    return make_string(vm, left);
}

void vm_register_function(VM* vm, const char* name, int addr) {
    if (vm->function_count >= MAX_VM_FUNCTIONS) { printf("VM Limit: Too many functions.\n"); mylo_exit(1); }
    VMFunction* f = &vm->functions[vm->function_count++];
    strncpy(f->name, name, 63);
    f->name[63] = '\0';
    f->addr = addr;
}

int vm_find_function(VM* vm, const char* name) {
    for (int i = 0; i < vm->function_count; i++) {
        if (strcmp(vm->functions[i].name, name) == 0) return vm->functions[i].addr;
    }
    return -1;
}

// --- Printing ---

void print_raw(VM* vm, const char* str) {
    if (MyloConfig.debug_mode && MyloConfig.print_callback) {
        MyloConfig.print_callback(str);
    } else if (MyloConfig.print_to_memory) {
        vm->output_mem_pos += sprintf(vm->output_char_buffer + vm->output_mem_pos, "%s", str);
    } else {
        printf("%s", str);
    }
}

void print_recursive(VM* vm, double val, int type, int depth, int max_elem) {
    if (depth > 10) { print_raw(vm, "..."); return; }
    char buf[64];

    if (type == T_NUM) {
        if (val == (int)val) sprintf(buf, "%d", (int)val);
        else sprintf(buf, "%g", val);
        print_raw(vm, buf);
    } else if (type == T_STR) {
        if (depth > 0) print_raw(vm, "\"");
        print_raw(vm, vm->string_pool[(int)val]);
        if (depth > 0) print_raw(vm, "\"");
    } 
    else if (type == T_ENUM) {
        unsigned long long packed = (unsigned long long)val;
        int str_id = (packed >> 16) & 0xFFFF;
        if (depth > 0) print_raw(vm, "\"");
        print_raw(vm, vm->string_pool[str_id]);
        if (depth > 0) print_raw(vm, "\"");
    }
    else if (type == T_OBJ) {
        int arena_id = UNPACK_ARENA(val);
        int gen = UNPACK_GEN(val);
        if (arena_id < 0 || arena_id >= MAX_ARENAS || !vm->arenas[arena_id].active || vm->arenas[arena_id].generation != gen) {
            print_raw(vm, "[Stale Object Ref]");
            return;
        }

        double* base = vm_resolve_ptr_safe(vm, val);
        if (!base) {
            if (val == 0.0) print_raw(vm, "null");
            else print_raw(vm, "[Invalid Ref]");
            return;
        }
        int* types = vm_resolve_type(vm, val);
        int obj_type = (int)base[HEAP_OFFSET_TYPE];

        if (obj_type == TYPE_ARRAY) {
            print_raw(vm, "[");
            int len = (int)base[HEAP_OFFSET_LEN];
            int limit = (max_elem != -1 && len > max_elem) ? max_elem : len;

            for (int i = 0; i < limit; i++) {
                if (i > 0) print_raw(vm, ", ");
                print_recursive(vm, base[HEAP_HEADER_ARRAY + i], types[HEAP_HEADER_ARRAY + i], depth + 1, max_elem);
            }
            if (len > limit) print_raw(vm, ", ...");
            print_raw(vm, "]");
        } else if (obj_type == TYPE_MAP) {
            print_raw(vm, "{");
            int count = (int)base[HEAP_OFFSET_COUNT];
            int limit = (max_elem != -1 && count > max_elem) ? max_elem : count;

            double* data = vm_resolve_ptr(vm, base[HEAP_OFFSET_DATA]);
            int* data_types = vm_resolve_type(vm, base[HEAP_OFFSET_DATA]);

            if(data) {
                for (int i = 0; i < limit; i++) {
                    if (i > 0) print_raw(vm, ", ");
                    // Let print_recursive handle the key dynamically
                    print_recursive(vm, data[i * 2], data_types[i * 2], 0, max_elem);
                    print_raw(vm, ": ");
                    print_recursive(vm, data[i * 2 + 1], data_types[i * 2 + 1], depth + 1, max_elem);
                }
                if (count > limit) print_raw(vm, ", ...");
            }
            print_raw(vm, "}");
        } else if (obj_type == TYPE_BYTES || obj_type == TYPE_U8) {
            int len = (int)base[HEAP_OFFSET_LEN];
            unsigned char* b = (unsigned char*)&base[HEAP_HEADER_ARRAY];
            print_raw(vm, "b\"");
            int limit = (max_elem != -1 && len > max_elem) ? max_elem : len;
            for (int i = 0; i < limit; i++) {
                if (b[i] >= 32 && b[i] <= 126) sprintf(buf, "%c", b[i]);
                else sprintf(buf, "\\x%02X", b[i]);
                print_raw(vm, buf);
            }
            if (len > limit) print_raw(vm, "...");
            print_raw(vm, "\"");
        } else if (obj_type < 0 && obj_type != TYPE_MAP && obj_type != TYPE_STRUCT && obj_type != TYPE_ENUM) {
            print_raw(vm, "[");
            int len = (int)base[HEAP_OFFSET_LEN];
            char* data = (char*)&base[HEAP_HEADER_ARRAY];
            int limit = (max_elem != -1 && len > max_elem) ? max_elem : len;
            for (int i = 0; i < limit; i++) {
                if (i > 0) print_raw(vm, ", ");
                if (obj_type == TYPE_BOOL || obj_type == TYPE_BOOL_ARRAY) {
                    print_raw(vm, ((unsigned char*)data)[i] ? "true" : "false");
                    continue;
                }
                else if (obj_type == TYPE_I8) sprintf(buf, "%d", ((signed char*)data)[i]);
                else if (obj_type == TYPE_U16) sprintf(buf, "%u", ((unsigned short*)data)[i]);
                else if (obj_type == TYPE_I16 || obj_type == TYPE_I16_ARRAY) sprintf(buf, "%d", ((short*)data)[i]);
                else if (obj_type == TYPE_U32) sprintf(buf, "%u", ((unsigned int*)data)[i]);
                else if (obj_type == TYPE_I32 || obj_type == TYPE_I32_ARRAY) sprintf(buf, "%d", ((int*)data)[i]);
                else if (obj_type == TYPE_U64) sprintf(buf, "%llu", ((unsigned long long*)data)[i]);
                else if (obj_type == TYPE_I64 || obj_type == TYPE_I64_ARRAY) sprintf(buf, "%lld", ((long long*)data)[i]);
                else if (obj_type == TYPE_F16 || obj_type == TYPE_F16_ARRAY) sprintf(buf, "%g", (double)((short*)data)[i]);
                else if (obj_type == TYPE_F32 || obj_type == TYPE_F32_ARRAY) sprintf(buf, "%g", ((float*)data)[i]);
                else if (obj_type == TYPE_F64) sprintf(buf, "%g", ((double*)data)[i]);
                else sprintf(buf, "%g", ((double*)data)[i]);
                print_raw(vm, buf);
            }
            if (len > limit) print_raw(vm, ", ...");
            print_raw(vm, "]");
        } else {
            sprintf(buf, "[Struct Ref:%d]", UNPACK_OFFSET(val));
            print_raw(vm, buf);
        }
    }
}

// --- SLEEK TUI Debugger Implementation ---

// UI Colors (Background Blocks)
#define UI_BG_HEADER    "\033[48;5;236m" // Dark Slate for headers
#define UI_BG_CONTENT   "\033[48;5;234m" // Very Dark Gray for content
#define UI_BG_SELECTED  "\033[48;5;24m"  // Muted Blue for selected line
#define UI_BG_BP        "\033[48;5;88m"  // Dark Red for breakpoint line

// Text Colors
#define UI_FG_WHITE     "\033[38;5;255m"
#define UI_FG_GRAY      "\033[38;5;246m"
#define UI_FG_ACCENT    "\033[38;5;117m" // Light Cyan
#define UI_FG_RED       "\033[38;5;196m"
#define UI_RST          "\033[0m"
#define UI_BOLD         "\033[1m"
#define EXTEND          "\033[K"         // Extend bg color to end of line

#define LINES_CONTEXT 12

static int dbg_breakpoints[64];
static int dbg_bp_count = 0;

void dbg_print_source_window(VM* vm, int current_line, int context_lines) {
    if (!vm->source_code) {
        printf("  [No source code available]\n");
        return;
    }

    // Header
    printf(UI_BG_HEADER UI_BOLD UI_FG_WHITE "  SOURCE CODE  " EXTEND UI_RST "\n");

    int line = 1;
    char* ptr = vm->source_code;
    char* start = ptr;

    while (*ptr) {
        if (*ptr == '\n') {
            if (line >= current_line - context_lines && line <= current_line + context_lines) {
                int len = (int)(ptr - start);
                bool is_bp = false;
                for(int i=0; i<dbg_bp_count; i++) if(dbg_breakpoints[i] == line) is_bp = true;

                // Determine line background and marker
                const char* bg = UI_BG_CONTENT;
                const char* marker = "  ";
                const char* num_col = UI_FG_GRAY;

                if (line == current_line) {
                    bg = UI_BG_SELECTED;
                    marker = is_bp ? UI_FG_RED "● " : UI_FG_ACCENT "➤ ";
                    num_col = UI_FG_WHITE;
                } else if (is_bp) {
                    marker = UI_FG_RED "● ";
                }

                printf("%s%s%s%4d │ %.*s" EXTEND UI_RST "\n", bg, marker, num_col, line, len, start);
            }
            start = ptr + 1;
            line++;
        }
        ptr++;
    }
}

void dbg_print_state_window(VM* vm) {
    printf(UI_BG_HEADER UI_BOLD UI_FG_WHITE "  VM STATE  " EXTEND UI_RST "\n");
    printf(UI_BG_CONTENT UI_FG_ACCENT "  FP: %-4d  SP: %-4d" EXTEND UI_RST "\n", vm->fp, vm->sp);

    // Globals
    printf(UI_BG_CONTENT UI_FG_GRAY "  -- Globals --" EXTEND UI_RST "\n");
    for (int i = 0; i < vm->global_symbol_count; i++) {
        VMSymbol* sym = &vm->global_symbols[i];
        if ((vm->ip - 1) < sym->start_ip || (sym->end_ip != -1 && (vm->ip - 1) > sym->end_ip)) continue;
        if (i > 5) {
            printf(UI_BG_CONTENT UI_FG_GRAY "    ... (%d more)" EXTEND UI_RST "\n", vm->global_symbol_count - 5);
            break;
        }
        int addr = sym->addr;
        printf(UI_BG_CONTENT UI_FG_WHITE "    %-12s: " UI_FG_ACCENT, sym->name);
        print_recursive(vm, vm->globals[addr], vm->global_types[addr], 0, 1);
        printf(EXTEND UI_RST "\n");
    }

    // Locals
    printf(UI_BG_CONTENT UI_FG_GRAY "  -- Locals --" EXTEND UI_RST "\n");
    bool found = false;
    if (vm->local_symbols) {
        for (int i = 0; i < vm->local_symbol_count; i++) {
            VMLocalInfo* sym = &vm->local_symbols[i];
            if ((vm->ip - 1) >= sym->start_ip && (sym->end_ip == -1 || (vm->ip - 1) <= sym->end_ip)) {
                int stack_idx = vm->fp + sym->stack_offset;
                if (stack_idx <= vm->sp) {
                    printf(UI_BG_CONTENT UI_FG_WHITE "    %-12s: " UI_FG_ACCENT, sym->name);
                    print_recursive(vm, vm->stack[stack_idx], vm->stack_types[stack_idx], 0, 1);
                    printf(EXTEND UI_RST "\n");
                    found = true;
                }
            }
        }
    }
    if (!found) printf(UI_BG_CONTENT UI_FG_GRAY "    (None)" EXTEND UI_RST "\n");
}

// Helpers for interactive commands
double* find_debug_var(VM* vm, char* name, int* out_type) {
    // 1. Search Locals
    if (vm->local_symbols) {
        for (int i = 0; i < vm->local_symbol_count; i++) {
            VMLocalInfo* sym = &vm->local_symbols[i];
            // Check if variable is active in current scope
            if (strcmp(sym->name, name) == 0 && (vm->ip - 1) >= sym->start_ip && (sym->end_ip == -1 || (vm->ip - 1) <= sym->end_ip)) {
                int stack_idx = vm->fp + sym->stack_offset;
                if (stack_idx <= vm->sp) {
                    if (out_type) *out_type = vm->stack_types[stack_idx];
                    return &vm->stack[stack_idx];
                }
            }
        }
    }
    // 2. Search Globals
    for (int i = 0; i < vm->global_symbol_count; i++) {
        VMSymbol* sym = &vm->global_symbols[i];
        if (strcmp(sym->name, name) == 0 && (vm->ip - 1) >= sym->start_ip && (sym->end_ip == -1 || (vm->ip - 1) <= sym->end_ip)) {
            int addr = sym->addr;
            if (out_type) *out_type = vm->global_types[addr];
            return &vm->globals[addr];
        }
    }
    return NULL;
}

void enter_debugger(VM* vm) {
    // Clear screen (ANSI)
    printf("\033[2J\033[H");

    int current_line = vm->lines[vm->ip > 0 ? vm->ip - 1 : 0];

    dbg_print_source_window(vm, current_line, LINES_CONTEXT);
    dbg_print_state_window(vm);

    printf(UI_BG_HEADER UI_BOLD UI_FG_WHITE "  DEBUG CONSOLE  " EXTEND UI_RST "\n");

    while (1) {
        printf(UI_BG_CONTENT UI_FG_ACCENT "mylo-db > " UI_RST);
        char buf[128];
        if (!fgets(buf, 128, stdin)) return;

        // Trim newline
        buf[strcspn(buf, "\n")] = 0;

        if (buf[0] == 'n' && buf[1] == '\0') { // Next Line
            int start_line = current_line;
            while (vm->ip < vm->code_size) {
                 int op = vm_step(vm, false);
                 if (op == -1) exit(0);
                 if (op == OP_DEBUGGER) break;
                 int new_line = vm->lines[vm->ip];
                 if (new_line != start_line && new_line != 0) break;
            }
            enter_debugger(vm);
            return;
        }
        else if (buf[0] == 's' && buf[1] == '\0') { // Step
            int op = vm_step(vm, true);
            if (op == -1) exit(0);
            enter_debugger(vm);
            return;
        }
        else if (buf[0] == 'c' && buf[1] == '\0') { // Continue
            return;
        }
        else if (buf[0] == 'b' && buf[1] == ' ') { // Breakpoint
            int line = atoi(buf + 2);
            if (line > 0) {
                dbg_breakpoints[dbg_bp_count++] = line;
                printf("Breakpoint set at line %d\n", line);
            }
        }
        else if (buf[0] == 'p' && buf[1] == ' ') { // Print variable
            char* var_name = buf + 2;
            while(*var_name == ' ') var_name++;
            int type = 0;
            double* ptr = find_debug_var(vm, var_name, &type);
            if (ptr) {
                print_recursive(vm, *ptr, type, 0, -1);
                printf("\n");
            } else {
                printf("Variable '%s' not found.\n", var_name);
            }
        }
        else if (strncmp(buf, "set ", 4) == 0) { // Set variable
            char* ptr = buf + 4;
            while(*ptr == ' ') ptr++;
            char* var_name = ptr;
            char* val_str = strchr(ptr, ' ');
            if (val_str) {
                *val_str = '\0';
                val_str++;
                while(*val_str == ' ') val_str++; // Skip spaces

                int type = 0;
                double* val_ptr = find_debug_var(vm, var_name, &type);
                if (val_ptr) {
                    if (val_str[0] == '"') {
                        // String literal
                        val_str++;
                        char* end = strrchr(val_str, '"');
                        if (end) *end = '\0';
                        *val_ptr = (double)make_string(vm, val_str);
                        printf("Updated %s to \"%s\"\n", var_name, val_str);
                    } else {
                        // Number
                        double v = strtod(val_str, NULL);
                        *val_ptr = v;
                        printf("Updated %s to %g\n", var_name, v);
                    }
                } else {
                    printf("Variable '%s' not found.\n", var_name);
                }
            } else {
                printf("Usage: set <var> <value>\n");
            }
        }
        else if (buf[0] == 'q') {
            exit(0);
        }
        else {
            printf("Commands:\n");
            printf("  n          Next line\n");
            printf("  s          Step instruction\n");
            printf("  c          Continue\n");
            printf("  b <line>   Set breakpoint\n");
            printf("  p <var>    Print variable\n");
            printf("  set <x> v  Set variable x to v\n");
            printf("  q          Quit\n");
        }
    }
}

// ... Logic Implementation ... (Math, etc unchanged) ...
static inline double get_array_elem_value(double* base, int* types, int hType, int i, int* out_type) {
    if (hType == TYPE_ARRAY) {
        if (out_type && types) *out_type = types[HEAP_HEADER_ARRAY + i];
        return base[HEAP_HEADER_ARRAY + i];
    }
    if (out_type) *out_type = T_NUM;
    char* data = (char*)&base[HEAP_HEADER_ARRAY];
    switch(hType) {
        case TYPE_U8:
        case TYPE_BYTES:
        case TYPE_BOOL:
        case TYPE_BOOL_ARRAY: return (double)((unsigned char*)data)[i];
        case TYPE_I8:         return (double)((signed char*)data)[i];
        case TYPE_U16:        return (double)((unsigned short*)data)[i];
        case TYPE_I16:        return (double)((short*)data)[i];
        case TYPE_F16:        return (double)((float)((short*)data)[i]);
        case TYPE_U32:        return (double)((unsigned int*)data)[i];
        case TYPE_I32:        return (double)((int*)data)[i];
        case TYPE_F32:        return (double)((float*)data)[i];
        case TYPE_U64:        return (double)((unsigned long long*)data)[i];
        case TYPE_I64:        return (double)((long long*)data)[i];
        case TYPE_F64:        return ((double*)data)[i];
        default:              return ((double*)data)[i];
    }
}

static void broadcast_compare(VM* vm, int op, double obj_val, double scalar_val, int scalar_type, bool obj_is_lhs) {
    double* base = vm_resolve_ptr(vm, obj_val);
    int* types = vm_resolve_type(vm, obj_val);
    int hType = (int)base[0];
    int len = (int)base[1];

    int elem_size = get_type_size(TYPE_BOOL_ARRAY);
    int doubles_needed = (len * elem_size + 7) / 8;
    double newPtr = heap_alloc(vm, doubles_needed + HEAP_HEADER_ARRAY);
    double* newBase = vm_resolve_ptr(vm, newPtr);
    base = vm_resolve_ptr(vm, obj_val);
    types = vm_resolve_type(vm, obj_val);

    newBase[0] = (double)TYPE_BOOL_ARRAY;
    newBase[1] = (double)len;
    unsigned char* dst = (unsigned char*)&newBase[HEAP_HEADER_ARRAY];

    for(int i = 0; i < len; i++) {
        int elType = T_NUM;
        double el = get_array_elem_value(base, types, hType, i, &elType);

        bool cmp_res = false;
        if (scalar_type == T_STR && elType == T_STR) {
            const char* s_lhs = vm->string_pool[(int)(obj_is_lhs ? el : scalar_val)];
            const char* s_rhs = vm->string_pool[(int)(obj_is_lhs ? scalar_val : el)];
            int cmp = strcmp(s_lhs, s_rhs);
            switch(op) {
                case OP_LT:  cmp_res = (cmp < 0); break;
                case OP_GT:  cmp_res = (cmp > 0); break;
                case OP_LE:  cmp_res = (cmp <= 0); break;
                case OP_GE:  cmp_res = (cmp >= 0); break;
                case OP_EQ:  cmp_res = (cmp == 0); break;
                case OP_NEQ: cmp_res = (cmp != 0); break;
            }
        } else {
            double lhs = obj_is_lhs ? el : scalar_val;
            double rhs = obj_is_lhs ? scalar_val : el;
            switch(op) {
                case OP_LT:  cmp_res = (lhs < rhs); break;
                case OP_GT:  cmp_res = (lhs > rhs); break;
                case OP_LE:  cmp_res = (lhs <= rhs); break;
                case OP_GE:  cmp_res = (lhs >= rhs); break;
                case OP_EQ:  cmp_res = (lhs == rhs); break;
                case OP_NEQ: cmp_res = (lhs != rhs); break;
            }
        }
        dst[i] = cmp_res ? 1 : 0;
    }
    vm_push(vm, newPtr, T_OBJ);
}

static void broadcast_compare_arrays(VM* vm, int op, double a_val, double b_val) {
    double* pa = vm_resolve_ptr(vm, a_val);
    double* pb = vm_resolve_ptr(vm, b_val);
    int* typesA = vm_resolve_type(vm, a_val);
    int* typesB = vm_resolve_type(vm, b_val);
    int typeA = (int)pa[0];
    int typeB = (int)pb[0];
    int lenA = (int)pa[1];
    int lenB = (int)pb[1];

    if (lenA != lenB) {
        if (op == OP_EQ) { vm_push(vm, 0.0, T_NUM); return; }
        if (op == OP_NEQ) { vm_push(vm, 1.0, T_NUM); return; }
        RUNTIME_ERROR("Cannot compare arrays of different lengths");
    }

    int elem_size = get_type_size(TYPE_BOOL_ARRAY);
    int doubles_needed = (lenA * elem_size + 7) / 8;
    double newPtr = heap_alloc(vm, doubles_needed + HEAP_HEADER_ARRAY);
    double* newBase = vm_resolve_ptr(vm, newPtr);
    pa = vm_resolve_ptr(vm, a_val);
    pb = vm_resolve_ptr(vm, b_val);
    typesA = vm_resolve_type(vm, a_val);
    typesB = vm_resolve_type(vm, b_val);

    newBase[0] = (double)TYPE_BOOL_ARRAY;
    newBase[1] = (double)lenA;
    unsigned char* dst = (unsigned char*)&newBase[HEAP_HEADER_ARRAY];

    for(int i = 0; i < lenA; i++) {
        int elTypeA = T_NUM, elTypeB = T_NUM;
        double elA = get_array_elem_value(pa, typesA, typeA, i, &elTypeA);
        double elB = get_array_elem_value(pb, typesB, typeB, i, &elTypeB);

        bool cmp_res = false;
        if (elTypeA == T_STR && elTypeB == T_STR) {
            const char* s_lhs = vm->string_pool[(int)elA];
            const char* s_rhs = vm->string_pool[(int)elB];
            int cmp = strcmp(s_lhs, s_rhs);
            switch(op) {
                case OP_LT:  cmp_res = (cmp < 0); break;
                case OP_GT:  cmp_res = (cmp > 0); break;
                case OP_LE:  cmp_res = (cmp <= 0); break;
                case OP_GE:  cmp_res = (cmp >= 0); break;
                case OP_EQ:  cmp_res = (cmp == 0); break;
                case OP_NEQ: cmp_res = (cmp != 0); break;
            }
        } else {
            switch(op) {
                case OP_LT:  cmp_res = (elA < elB); break;
                case OP_GT:  cmp_res = (elA > elB); break;
                case OP_LE:  cmp_res = (elA <= elB); break;
                case OP_GE:  cmp_res = (elA >= elB); break;
                case OP_EQ:  cmp_res = (elA == elB); break;
                case OP_NEQ: cmp_res = (elA != elB); break;
            }
        }
        dst[i] = cmp_res ? 1 : 0;
    }
    vm_push(vm, newPtr, T_OBJ);
}

static void broadcast_math(VM* vm, int op, double obj_val, double scalar_val, int scalar_type, bool obj_is_lhs) {
    double* base = vm_resolve_ptr(vm, obj_val);
    int* types = vm_resolve_type(vm, obj_val);
    int hType = (int)base[0];
    int len = (int)base[1];

    double newPtr = heap_alloc(vm, len + HEAP_HEADER_ARRAY);
    // The allocation can move the arena, so look everything up again.
    base = vm_resolve_ptr(vm, obj_val);
    types = vm_resolve_type(vm, obj_val);
    double* newBase = vm_resolve_ptr(vm, newPtr);
    int* newTypes = vm_resolve_type(vm, newPtr);

    newBase[0] = TYPE_ARRAY;
    newBase[1] = (double)len;

    for(int i=0; i<len; i++) {
        double el = 0;
        int elType = T_NUM;
        if (hType == TYPE_ARRAY) {
            el = base[HEAP_HEADER_ARRAY+i];
            elType = types[HEAP_HEADER_ARRAY+i];
        } else {
            char* data = (char*)&base[HEAP_HEADER_ARRAY];
            switch(hType) {
                case TYPE_U8:
                case TYPE_BYTES:
                case TYPE_BOOL:
                case TYPE_BOOL_ARRAY: el = (double)((unsigned char*)data)[i]; break;
                case TYPE_I8:         el = (double)((signed char*)data)[i]; break;
                case TYPE_U16:        el = (double)((unsigned short*)data)[i]; break;
                case TYPE_I16:        el = (double)((short*)data)[i]; break;
                case TYPE_F16:        el = (double)((float)((short*)data)[i]); break;
                case TYPE_U32:        el = (double)((unsigned int*)data)[i]; break;
                case TYPE_I32:        el = (double)((int*)data)[i]; break;
                case TYPE_F32:        el = (double)((float*)data)[i]; break;
                case TYPE_U64:        el = (double)((unsigned long long*)data)[i]; break;
                case TYPE_I64:        el = (double)((long long*)data)[i]; break;
                case TYPE_F64:        el = ((double*)data)[i]; break;
                default:              el = ((double*)data)[i]; break;
            }
            elType = T_NUM;
        }

        if (scalar_type == T_NUM && elType == T_NUM) {
             double lhs = obj_is_lhs ? el : scalar_val;
             double rhs = obj_is_lhs ? scalar_val : el;
             double res = 0;
             if (op == OP_ADD) res = lhs + rhs;
             else if (op == OP_SUB) res = lhs - rhs;
             else if (op == OP_MUL) res = lhs * rhs;
             else if (op == OP_DIV) res = lhs / rhs;
             else if (op == OP_MOD) res = fmod(lhs, rhs);
             newBase[HEAP_HEADER_ARRAY+i] = res;
             newTypes[HEAP_HEADER_ARRAY+i] = T_NUM;
        }
        // --- NEW STRING BROADCAST SUPPORT ---
        else if (op == OP_ADD && scalar_type == T_STR && elType == T_STR) {
             double lhs = obj_is_lhs ? el : scalar_val;
             double rhs = obj_is_lhs ? scalar_val : el;
             int id = join_strings(vm, lhs, T_STR, rhs, T_STR);
             newBase[HEAP_HEADER_ARRAY+i] = (double)id;
             newTypes[HEAP_HEADER_ARRAY+i] = T_STR;
        }
        // --- NEW BYTES BROADCAST SUPPORT ---
        else if (op == OP_ADD && scalar_type == T_OBJ && elType == T_OBJ) {
             double* o1 = vm_resolve_ptr_safe(vm, obj_is_lhs ? el : scalar_val);
             double* o2 = vm_resolve_ptr_safe(vm, obj_is_lhs ? scalar_val : el);
             if (o1 && o2 && (int)o1[0] == TYPE_BYTES && (int)o2[0] == TYPE_BYTES) {
                 int l1 = (int)o1[1];
                 int l2 = (int)o2[1];
                 double new_bytes = heap_alloc(vm, ((l1 + l2) + 7) / 8 + 2);
                 double* nb = vm_resolve_ptr(vm, new_bytes);
                 o1 = vm_resolve_ptr_safe(vm, obj_is_lhs ? el : scalar_val);
                 o2 = vm_resolve_ptr_safe(vm, obj_is_lhs ? scalar_val : el);
                 base = vm_resolve_ptr(vm, obj_val);
                 types = vm_resolve_type(vm, obj_val);
                 newBase = vm_resolve_ptr(vm, newPtr);
                 newTypes = vm_resolve_type(vm, newPtr);
                 nb[0] = TYPE_BYTES;
                 nb[1] = (double)(l1 + l2);
                 unsigned char* dst = (unsigned char*)&nb[2];
                 memcpy(dst, (unsigned char*)&o1[2], l1);
                 memcpy(dst + l1, (unsigned char*)&o2[2], l2);

                 newBase[HEAP_HEADER_ARRAY+i] = new_bytes;
                 newTypes[HEAP_HEADER_ARRAY+i] = T_OBJ;
             } else {
                 newBase[HEAP_HEADER_ARRAY+i] = 0; newTypes[HEAP_HEADER_ARRAY+i] = T_NUM;
             }
        }
        else {
             newBase[HEAP_HEADER_ARRAY+i] = 0;
             newTypes[HEAP_HEADER_ARRAY+i] = T_NUM;
        }
    }
    vm_push(vm, newPtr, T_OBJ);
}

// True for arrays whose elements get_array_elem_value() can read. Bytes are left out, as adding
// them to a list appends or broadcasts them whole.
static bool is_element_array(int type) {
    return type == TYPE_ARRAY || type == TYPE_BOOL_ARRAY || (type <= TYPE_I16 && type >= TYPE_F32) ||
           (type <= TYPE_U8 && type >= TYPE_F64);
}

static void exec_math_op(VM* vm, int op) {
    CHECK_STACK(2);
    double b = vm_pop(vm); int tb = vm->stack_types[vm->sp + 1];
    double a = vm->stack[vm->sp]; int ta = vm->stack_types[vm->sp];
    
    bool is_num_a = (ta == T_NUM || ta == T_ENUM);
    bool is_num_b = (tb == T_NUM || tb == T_ENUM);

    if (is_num_a && is_num_b) {
        double val_a = (ta == T_ENUM) ? (double)((unsigned long long)a & 0xFFFF) : a; // <-- Change here
        double val_b = (tb == T_ENUM) ? (double)((unsigned long long)b & 0xFFFF) : b; // <-- Change here
        double res = 0;
        if (op == OP_ADD) res = val_a + val_b;
        else if (op == OP_SUB) res = val_a - val_b;
        else if (op == OP_MUL) res = val_a * val_b;
        else if (op == OP_DIV) res = val_a / val_b;
        else if (op == OP_MOD) res = fmod(val_a, val_b);
        vm->stack[vm->sp] = res;
        vm->stack_types[vm->sp] = T_NUM; // Returns standard number
        return;
    }

    if (ta == T_NUM && tb == T_NUM) {
        double res = 0;
        if (op == OP_ADD) res = a + b;
        else if (op == OP_SUB) res = a - b;
        else if (op == OP_MUL) res = a * b;
        else if (op == OP_DIV) res = a / b;
        else if (op == OP_MOD) res = fmod(a, b);
        vm->stack[vm->sp] = res;
        vm->stack_types[vm->sp] = T_NUM;
        return;
    }
    if (op == OP_ADD && ta == T_STR && tb == T_STR) {
        int id = join_strings(vm, a, T_STR, b, T_STR);
        vm->stack[vm->sp] = (double)id;
        vm->stack_types[vm->sp] = T_STR;
        return;
    }

    // --- ARRAY & BYTES & TYPED ARRAY CONCATENATION ---
    if (op == OP_ADD && ta == T_OBJ && tb == T_OBJ) {
        double* pa = vm_resolve_ptr_safe(vm, a);
        double* pb = vm_resolve_ptr_safe(vm, b);
        if (pa && pb) {
            int typeA = (int)pa[HEAP_OFFSET_TYPE];
            int typeB = (int)pb[HEAP_OFFSET_TYPE];
            int lenA = (int)pa[HEAP_OFFSET_LEN];
            int lenB = (int)pb[HEAP_OFFSET_LEN];

            // 1. Generic arrays, or any mix of array types, such as an f64[] and a literal
            bool mixed = typeA != typeB && is_element_array(typeA) && is_element_array(typeB);
            if ((typeA == TYPE_ARRAY && typeB == TYPE_ARRAY) || mixed) {
                double ptr = heap_alloc(vm, lenA + lenB + HEAP_HEADER_ARRAY);
                // The allocation can move the arena, so look these up after it.
                pa = vm_resolve_ptr(vm, a);
                pb = vm_resolve_ptr(vm, b);
                int* typesA = vm_resolve_type(vm, a);
                int* typesB = vm_resolve_type(vm, b);
                double* base = vm_resolve_ptr(vm, ptr);
                int* types = vm_resolve_type(vm, ptr);

                base[HEAP_OFFSET_TYPE] = TYPE_ARRAY;
                base[HEAP_OFFSET_LEN] = (double)(lenA + lenB);

                for(int i=0; i<lenA; i++) {
                    base[HEAP_HEADER_ARRAY + i] = get_array_elem_value(pa, typesA, typeA, i, &types[HEAP_HEADER_ARRAY + i]);
                }
                for(int i=0; i<lenB; i++) {
                    base[HEAP_HEADER_ARRAY + lenA + i] = get_array_elem_value(pb, typesB, typeB, i, &types[HEAP_HEADER_ARRAY + lenA + i]);
                }
                vm->stack[vm->sp] = ptr; // overwrite 'a'
                vm->stack_types[vm->sp] = T_OBJ;
                return;
            }
            // 2. Byte Arrays
            else if (typeA == TYPE_BYTES && typeB == TYPE_BYTES) {
                 // TYPE_BYTES layout: [TYPE, LEN, byte0, byte1...] (Offsets: 0, 1, 2...)
                 double ptr = heap_alloc(vm, ((lenA + lenB) + 7) / 8 + 2);
                 double* base = vm_resolve_ptr(vm, ptr);
                 pa = vm_resolve_ptr(vm, a);
                 pb = vm_resolve_ptr(vm, b);
                 base[0] = TYPE_BYTES;
                 base[1] = (double)(lenA + lenB);

                 unsigned char* dst = (unsigned char*)&base[2];
                 unsigned char* srcA = (unsigned char*)&pa[2];
                 unsigned char* srcB = (unsigned char*)&pb[2];

                 memcpy(dst, srcA, lenA);
                 memcpy(dst + lenA, srcB, lenB);

                 vm->stack[vm->sp] = ptr;
                 vm->stack_types[vm->sp] = T_OBJ;
                 return;
            }
            // 3. Typed Arrays
            else if (typeA == typeB && typeA < 0 && typeA != TYPE_ARRAY && typeA != TYPE_MAP && typeA != TYPE_STRUCT && typeA != TYPE_ENUM) {
                int elem_size = get_type_size(typeA);
                int total_len = lenA + lenB;
                // Calculate doubles needed: header(2) + data
                // Data size in bytes: total_len * elem_size
                // Doubles for data: (bytes + 7) / 8
                int doubles_needed = 2 + (total_len * elem_size + 7) / 8;

                double ptr = heap_alloc(vm, doubles_needed);
                double* base = vm_resolve_ptr(vm, ptr);
                pa = vm_resolve_ptr(vm, a);
                pb = vm_resolve_ptr(vm, b);

                base[0] = (double)typeA;
                base[1] = (double)total_len;

                char* dst = (char*)&base[2];
                char* srcA = (char*)&pa[2];
                char* srcB = (char*)&pb[2];

                int bytesA = lenA * elem_size;
                int bytesB = lenB * elem_size;

                memcpy(dst, srcA, bytesA);
                memcpy(dst + bytesA, srcB, bytesB);

                vm->stack[vm->sp] = ptr;
                vm->stack_types[vm->sp] = T_OBJ;
                return;
            }
        }
    }
    // ---------------------------------------

    // Two arrays of numbers combine element by element. Only + is different, as it joins them.
    if (ta == T_OBJ && tb == T_OBJ && op != OP_ADD) {
        double* pa = vm_resolve_ptr_safe(vm, a);
        double* pb = vm_resolve_ptr_safe(vm, b);
        if (pa && pb && is_element_array((int)pa[HEAP_OFFSET_TYPE]) && is_element_array((int)pb[HEAP_OFFSET_TYPE])) {
            int typeA = (int)pa[HEAP_OFFSET_TYPE], typeB = (int)pb[HEAP_OFFSET_TYPE];
            int len = (int)pa[HEAP_OFFSET_LEN];
            if (len != (int)pb[HEAP_OFFSET_LEN]) {
                mylo_runtime_error(vm, "Arrays must be the same length for math, not %d and %d", len, (int)pb[HEAP_OFFSET_LEN]);
            }
            double ptr = heap_alloc(vm, len + HEAP_HEADER_ARRAY);
            pa = vm_resolve_ptr(vm, a);
            pb = vm_resolve_ptr(vm, b);
            int* typesA = vm_resolve_type(vm, a);
            int* typesB = vm_resolve_type(vm, b);
            double* base = vm_resolve_ptr(vm, ptr);
            int* types = vm_resolve_type(vm, ptr);
            base[HEAP_OFFSET_TYPE] = TYPE_ARRAY;
            base[HEAP_OFFSET_LEN] = (double)len;
            for (int i = 0; i < len; i++) {
                int t1, t2;
                double x = get_array_elem_value(pa, typesA, typeA, i, &t1);
                double y = get_array_elem_value(pb, typesB, typeB, i, &t2);
                if (t1 != T_NUM || t2 != T_NUM) mylo_runtime_error(vm, "Only arrays of numbers can be used in math together");
                base[HEAP_HEADER_ARRAY + i] = op == OP_SUB ? x - y : op == OP_MUL ? x * y : op == OP_DIV ? x / y : fmod(x, y);
                types[HEAP_HEADER_ARRAY + i] = T_NUM;
            }
            vm->stack[vm->sp] = ptr;
            vm->stack_types[vm->sp] = T_OBJ;
            return;
        }
    }

    if (ta == T_OBJ || tb == T_OBJ) {
        double arrVal = (ta == T_OBJ) ? a : b;
        double scalVal = (ta == T_OBJ) ? b : a;
        int scalType = (ta == T_OBJ) ? tb : ta;
        bool objIsLhs = (ta == T_OBJ);
        vm_pop(vm);
        broadcast_math(vm, op, arrVal, scalVal, scalType, objIsLhs);
        return;
    }
    
    if (op == OP_ADD && (ta == T_STR || tb == T_STR)) {
        int id = join_strings(vm, a, ta, b, tb);
        vm->stack[vm->sp] = (double)id;
        vm->stack_types[vm->sp] = T_STR;
        return;
    }
    RUNTIME_ERROR("Invalid types for math operation");
}

static void exec_compare_op(VM* vm, int op) {
    CHECK_STACK(2);
    double b = vm_pop(vm); int tb = vm->stack_types[vm->sp + 1];
    double a = vm->stack[vm->sp]; int ta = vm->stack_types[vm->sp];

    if (ta == T_OBJ && tb == T_OBJ) {
        double* pa = vm_resolve_ptr_safe(vm, a);
        double* pb = vm_resolve_ptr_safe(vm, b);
        if (pa && pb) {
            int typeA = (int)pa[0];
            int typeB = (int)pb[0];
            bool isArrA = (typeA <= TYPE_ARRAY && typeA != TYPE_MAP && typeA != TYPE_STRUCT && typeA != TYPE_ENUM);
            bool isArrB = (typeB <= TYPE_ARRAY && typeB != TYPE_MAP && typeB != TYPE_STRUCT && typeB != TYPE_ENUM);
            if (isArrA && isArrB) {
                vm_pop(vm);
                broadcast_compare_arrays(vm, op, a, b);
                return;
            }
        }
    }

    if (ta == T_OBJ || tb == T_OBJ) {
        double arrVal = (ta == T_OBJ) ? a : b;
        double scalVal = (ta == T_OBJ) ? b : a;
        int scalType = (ta == T_OBJ) ? tb : ta;
        bool objIsLhs = (ta == T_OBJ);
        double* pa = vm_resolve_ptr_safe(vm, arrVal);
        if (pa) {
            int typeA = (int)pa[0];
            bool isArr = (typeA <= TYPE_ARRAY && typeA != TYPE_MAP && typeA != TYPE_STRUCT && typeA != TYPE_ENUM);
            if (isArr) {
                vm_pop(vm);
                broadcast_compare(vm, op, arrVal, scalVal, scalType, objIsLhs);
                return;
            }
        }
    }
    
    // Extract integer if comparing enums
    double val_a = (ta == T_ENUM) ? (double)((unsigned long long)a & 0xFFFF) : a;
    double val_b = (tb == T_ENUM) ? (double)((unsigned long long)b & 0xFFFF) : b;

    double res = 0;
    switch(op) {
        case OP_LT: res = (val_a < val_b); break;
        case OP_GT: res = (val_a > val_b); break;
        case OP_LE: res = (val_a <= val_b); break;
        case OP_GE: res = (val_a >= val_b); break;
        case OP_EQ: res = (val_a == val_b); break;
        case OP_NEQ: res = (val_a != val_b); break;
    }
    vm->stack[vm->sp] = res;
    vm->stack_types[vm->sp] = T_NUM;
}

static void exec_var_op(VM* vm, int op) {
    int arg = vm->bytecode[vm->ip++];
    
    if (op == OP_SET) {
        CHECK_STACK(1);
        vm->globals[arg] = vm->stack[vm->sp];
        vm->global_types[arg] = vm->stack_types[vm->sp];
        vm->sp--;
        // NO GLOBAL PROTECTION: Top-level scripts must cleanly sweep loop memory!
        
    } else if (op == OP_GET) {
        vm_push(vm, vm->globals[arg], vm->global_types[arg]);
    } else if (op == OP_LVAR) {
        int fp = (int)vm->fp;
        vm_push(vm, vm->stack[fp + arg], vm->stack_types[fp + arg]);
    } else if (op == OP_SVAR) {
        CHECK_STACK(1);
        int fp = (int)vm->fp;
        double val = vm->stack[vm->sp];
        int type = vm->stack_types[vm->sp];
        int target_idx = fp + arg;
        
        vm->stack[target_idx] = val;
        vm->stack_types[target_idx] = type;
        vm->sp--;
        
        // Smart Local Protection
        if (type == T_OBJ) {
            int obj_offset = UNPACK_OFFSET(val);
            // GC handles memory, no explicit protection needed
        }
    }
}

static void exec_flow_op(VM* vm, int op) {
    if (op == OP_JMP) {
        vm->ip = vm->bytecode[vm->ip];
    } else if (op == OP_JZ) {
        int target = vm->bytecode[vm->ip++];
        if (vm_pop(vm) == 0.0) vm->ip = target;
    } else if (op == OP_JNZ) {
        int target = vm->bytecode[vm->ip++];
        if (vm_pop(vm) != 0.0) vm->ip = target;
    } else if (op == OP_CALL) {
        int target = vm->bytecode[vm->ip++];
        int argc = vm->bytecode[vm->ip++];
        CHECK_STACK(argc);
        // The call frame takes two more slots for the return address and frame pointer.
        if (vm->sp + 2 >= vm->stack_capacity - 1) mylo_limit_error(vm, "Stack overflow", "stack_size", vm->stack_capacity);
        int args_start = vm->sp - argc + 1;
        for(int i=0; i<argc; i++) {
            vm->stack[vm->sp + 2 - i] = vm->stack[vm->sp - i];
            vm->stack_types[vm->sp + 2 - i] = vm->stack_types[vm->sp - i];
        }
        vm->stack[args_start] = (double)vm->ip;
        vm->stack[args_start+1] = (double)vm->fp;
        vm->stack_types[args_start] = T_NUM;
        vm->stack_types[args_start+1] = T_NUM;
        vm->sp += 2;
        vm->fp = args_start + 2;
        vm->ip = target;
    } else if (op == OP_RET) {
        CHECK_STACK(1);
        double rv = vm->stack[vm->sp];
        int rt = vm->stack_types[vm->sp];

        while (vm->scope_sp > 0) {
            VMScope* scope = &vm->scope_stack[vm->scope_sp - 1];
            if (scope->fp != vm->fp) break;
            vm->scope_sp--; // Pop the scope
        }

        // Standard Return Logic
        vm->sp = vm->fp - 3;
        int fp = (int)vm->fp;
        vm->fp = (int)vm->stack[fp-1];
        vm->ip = (int)vm->stack[fp-2];
        vm_push(vm, rv, rt);
    }
}


static void exec_alloc_op(VM* vm, int op) {
    if (op == OP_ALLOC) {
        int size = vm->bytecode[vm->ip++];
        int struct_id = vm->bytecode[vm->ip++];
        // Alloc size + 2 to store (ID, SIZE, Fields...)
        double ptr = heap_alloc(vm, size + 2);
        double* base = vm_resolve_ptr(vm, ptr);
        base[0] = (double)struct_id;
        base[1] = (double)size; // Store size!
        vm_push(vm, ptr, T_OBJ);
    } else if (op == OP_HSET) {
        int off = vm->bytecode[vm->ip++];
        int expected_id = vm->bytecode[vm->ip++];
        CHECK_STACK(2);
        double v = vm_pop(vm); int t = vm->stack_types[vm->sp+1];
        double p = vm->stack[vm->sp];
        double* base = vm_resolve_ptr(vm, p);
        int* types = vm_resolve_type(vm, p);
        if((int)base[0] != expected_id) RUNTIME_ERROR("HSET Type mismatch");
        base[2+off] = v; // Offset by 2
        types[2+off] = t;
    } else if (op == OP_HGET) {
        int off = vm->bytecode[vm->ip++];
        int expected_id = vm->bytecode[vm->ip++];
        CHECK_STACK(1);
        double p = vm->stack[vm->sp];
        double* base = vm_resolve_ptr(vm, p);
        int* types = vm_resolve_type(vm, p);
        if((int)base[0] != expected_id) RUNTIME_ERROR("HGET Type mismatch");
        vm->stack[vm->sp] = base[2+off]; // Offset by 2
        vm->stack_types[vm->sp] = types[2+off];
    }
}


// The position that an index means, counting from the end if it's negative.
static int array_index(VM* vm, double key, int len) {
    int idx = (int)key;
    if (idx < 0) idx += len;
    if (idx < 0 || idx >= len) RUNTIME_ERROR("Index OOB");
    return idx;
}

static void exec_array_op(VM* vm, int op) {
    if (op == OP_ARR) {
        int count = vm->bytecode[vm->ip++];
        double ptr = heap_alloc(vm, count+2);
        double* base = vm_resolve_ptr(vm, ptr);
        int* types = vm_resolve_type(vm, ptr);
        base[HEAP_OFFSET_TYPE] = TYPE_ARRAY;
        base[HEAP_OFFSET_LEN] = (double)count;
        for(int i=count; i>0; i--) {
            base[HEAP_HEADER_ARRAY+i-1] = vm->stack[vm->sp];
            types[HEAP_HEADER_ARRAY+i-1] = vm->stack_types[vm->sp];
            vm->sp--;
        }
        vm_push(vm, ptr, T_OBJ);
    } else if (op == OP_AGET) {
        CHECK_STACK(2);
        double key = vm_pop(vm); int kt = vm->stack_types[vm->sp+1];
        double ptr = vm_pop(vm); int pt = vm->stack_types[vm->sp+1];

        if (pt == T_STR) {
            const char* s = vm->string_pool[(int)ptr];
            int len = (int)strlen(s);
            int idx = (int)key;
            if (idx < 0) idx += len;
            if (idx < 0 || idx >= len) RUNTIME_ERROR("String Index OOB");
            char ch[2] = { s[idx], '\0' };
            int sid = make_string(vm, ch);
            vm_push(vm, (double)sid, T_STR);
            return;
        }

        double* base = pt == T_OBJ ? vm_resolve_ptr(vm, ptr) : NULL;
        int* types = vm_resolve_type(vm, ptr);
        int type = base ? (int)base[HEAP_OFFSET_TYPE] : 0;
        if (!base || type >= 0) RUNTIME_ERROR("Can't get an item of this: it isn't an array, map or string");

        if (type <= TYPE_ARRAY && type != TYPE_MAP) {
            int idx = array_index(vm, key, (int)base[HEAP_OFFSET_LEN]);

            if (type == TYPE_ARRAY) {
                vm_push(vm, base[HEAP_HEADER_ARRAY+idx], types[HEAP_HEADER_ARRAY+idx]);
            } else {
                char* data = (char*)&base[HEAP_HEADER_ARRAY];
                double res = 0;
                switch(type) {
                    case TYPE_U8:
                    case TYPE_BYTES:
                    case TYPE_BOOL:
                    case TYPE_BOOL_ARRAY: res = (double)((unsigned char*)data)[idx]; break;
                    case TYPE_I8:         res = (double)((signed char*)data)[idx]; break;
                    case TYPE_U16:        res = (double)((unsigned short*)data)[idx]; break;
                    case TYPE_I16:        res = (double)((short*)data)[idx]; break;
                    case TYPE_F16:        res = (double)((float)((short*)data)[idx]); break;
                    case TYPE_U32:        res = (double)((unsigned int*)data)[idx]; break;
                    case TYPE_I32:        res = (double)((int*)data)[idx]; break;
                    case TYPE_F32:        res = (double)((float*)data)[idx]; break;
                    case TYPE_U64:        res = (double)((unsigned long long*)data)[idx]; break;
                    case TYPE_I64:        res = (double)((long long*)data)[idx]; break;
                    case TYPE_F64:        res = ((double*)data)[idx]; break;
                    default:              res = ((double*)data)[idx]; break;
                }
                vm_push(vm, res, T_NUM);
            }
        } else if (type == TYPE_MAP) {
            int count = (int)base[HEAP_OFFSET_COUNT];
            double* data = vm_resolve_ptr(vm, base[HEAP_OFFSET_DATA]);
            int* data_types = vm_resolve_type(vm, base[HEAP_OFFSET_DATA]);
            bool found = false;
            for(int i=0; i<count; i++) {
                // Ensure the types match
                if(data[i*2] == key && data_types[i*2] == kt) {
                    vm_push(vm, data[i*2 + 1], data_types[i*2 + 1]);
                    found = true; break;
                }
            }
            if (!found) {
                int empty = make_string(vm, "");
                vm_push(vm, (double)empty, T_STR);
            }
        }
    } else if (op == OP_ALEN) {
        CHECK_STACK(1);
        double ptr = vm_pop(vm);
        int pt = vm->stack_types[vm->sp+1];
        if (pt == T_STR) {
            const char* s = vm->string_pool[(int)ptr];
            vm_push(vm, (double)strlen(s), T_NUM);
        } else {
            double* base = pt == T_OBJ ? vm_resolve_ptr(vm, ptr) : NULL;
            int type = base ? (int)base[HEAP_OFFSET_TYPE] : 0;
            // Types from 0 up are structs.
            if (!base || type >= 0) RUNTIME_ERROR("Can't loop over this: it isn't an array, map or string");
            if (type == TYPE_MAP) vm_push(vm, base[HEAP_OFFSET_COUNT], T_NUM);
            else vm_push(vm, base[HEAP_OFFSET_LEN], T_NUM);
        }
    } else if (op == OP_ASET) {
        CHECK_STACK(3);
        double val = vm_pop(vm); int vt = vm->stack_types[vm->sp+1];
        double key = vm_pop(vm); int kt = vm->stack_types[vm->sp+1];
        double ptr = vm_pop(vm); int pt = vm->stack_types[vm->sp+1];
        double* base = pt == T_OBJ ? vm_resolve_ptr(vm, ptr) : NULL;
        int* types = vm_resolve_type(vm, ptr);
        int type = base ? (int)base[0] : 0;
        if (!base || type >= 0) RUNTIME_ERROR("Can't set an item of this: it isn't an array or map");

        if (type == TYPE_ARRAY) {
            int idx = array_index(vm, key, (int)base[HEAP_OFFSET_LEN]);
            base[2+idx] = val; types[2+idx] = vt;
        } else if (type == TYPE_MAP) {
            int cap = (int)base[1];
            int count = (int)base[2];
            double data_ptr = base[3];
            double* data = vm_resolve_ptr(vm, data_ptr);
            int* data_types = vm_resolve_type(vm, data_ptr);
            bool found = false;
            for(int i=0; i<count; i++) {
                // Add `kt` type check so numbers and strings don't collide
                if (data[i*2] == key && data_types[i*2] == kt) {
                    data[i*2+1] = val; data_types[i*2+1] = vt;
                    found = true; break;
                }
            }
            if(!found) {
                if (count >= cap) {
                    int new_cap = cap * 2;
                    double new_data_ptr = heap_alloc(vm, new_cap*2);
                    // The allocation can move the arena, so look these up after it.
                    base = vm_resolve_ptr(vm, ptr);
                    data = vm_resolve_ptr(vm, data_ptr);
                    data_types = vm_resolve_type(vm, data_ptr);
                    double* new_data = vm_resolve_ptr(vm, new_data_ptr);
                    int* new_types = vm_resolve_type(vm, new_data_ptr);
                    for(int i=0; i<count*2; i++) {
                         new_data[i] = data[i]; new_types[i] = data_types[i];
                    }
                    base[1] = (double)new_cap;
                    base[3] = new_data_ptr;
                    data = new_data; data_types = new_types;

                }
                data[count*2] = key;
                data_types[count*2] = kt; // Use the actual type instead of T_STR
                data[count*2+1] = val;
                data_types[count*2+1] = vt;
                base[2] = (double)(count+1);
            }
        }
        else {
             int idx = array_index(vm, key, (int)base[HEAP_OFFSET_LEN]);
             // The items are packed numbers, so nothing else can go in.
             if (vt == T_ENUM) val = (double)((unsigned long long)val & 0xFFFF);
             else if (vt != T_NUM) RUNTIME_ERROR("Type Mismatch: Expected Number");
             char* data = (char*)&base[HEAP_HEADER_ARRAY];
             switch(type) {
                case TYPE_U8:
                case TYPE_BYTES:
                case TYPE_BOOL:
                case TYPE_BOOL_ARRAY: ((unsigned char*)data)[idx] = (unsigned char)val; break;
                case TYPE_I8:         ((signed char*)data)[idx] = (signed char)val; break;
                case TYPE_U16:        ((unsigned short*)data)[idx] = (unsigned short)val; break;
                case TYPE_I16:        ((short*)data)[idx] = (short)val; break;
                case TYPE_F16:        ((short*)data)[idx] = (short)val; break;
                case TYPE_U32:        ((unsigned int*)data)[idx] = (unsigned int)val; break;
                case TYPE_I32:        ((int*)data)[idx] = (int)val; break;
                case TYPE_F32:        ((float*)data)[idx] = (float)val; break;
                case TYPE_U64:        ((unsigned long long*)data)[idx] = (unsigned long long)val; break;
                case TYPE_I64:        ((long long*)data)[idx] = (long long)val; break;
                case TYPE_F64:        ((double*)data)[idx] = (double)val; break;
                default:              ((double*)data)[idx] = (double)val; break;
             }
        }
        vm_push(vm, val, vt); // Popped by the statement.
    } else if (op == OP_MAP) {
        int cap = MAP_INITIAL_CAP;
        double map = heap_alloc(vm, 4);
        double data = heap_alloc(vm, cap*2);
        double* base = vm_resolve_ptr(vm, map);
        base[0] = TYPE_MAP;
        base[1] = (double)cap;
        base[2] = 0;
        base[3] = data;
        vm_push(vm, map, T_OBJ);
    } else if (op == OP_MAKE_ARR) {
        int count = vm->bytecode[vm->ip++];
        int type_id = vm->bytecode[vm->ip++];
        int elem_size = get_type_size(type_id);
        int doubles_needed = (count * elem_size + 7) / 8;

        double ptr = heap_alloc(vm, doubles_needed + HEAP_HEADER_ARRAY);
        double* base = vm_resolve_ptr(vm, ptr);
        base[0] = (double)type_id;
        base[1] = (double)count;
        char* data_ptr = (char*)&base[HEAP_HEADER_ARRAY];

        for(int i = count - 1; i >= 0; i--) {
            double val = vm->stack[vm->sp--];
            switch(type_id) {
                case TYPE_U8:
                case TYPE_BYTES:
                case TYPE_BOOL:
                case TYPE_BOOL_ARRAY: data_ptr[i] = (unsigned char)val; break;
                case TYPE_I8:         ((signed char*)data_ptr)[i] = (signed char)val; break;
                case TYPE_U16:        ((unsigned short*)data_ptr)[i] = (unsigned short)val; break;
                case TYPE_I16:        ((short*)data_ptr)[i] = (short)val; break;
                case TYPE_F16:        ((short*)data_ptr)[i] = (short)val; break;
                case TYPE_U32:        ((unsigned int*)data_ptr)[i] = (unsigned int)val; break;
                case TYPE_I32:        ((int*)data_ptr)[i] = (int)val; break;
                case TYPE_F32:        ((float*)data_ptr)[i] = (float)val; break;
                case TYPE_U64:        ((unsigned long long*)data_ptr)[i] = (unsigned long long)val; break;
                case TYPE_I64:        ((long long*)data_ptr)[i] = (long long)val; break;
                case TYPE_F64:        ((double*)data_ptr)[i] = (double)val; break;
                default:              ((double*)data_ptr)[i] = (double)val; break;
            }
        }
        vm_push(vm, ptr, T_OBJ);
    }
}

static void exec_slice_op(VM* vm, int op) {
    if (op == OP_SLICE) {
        CHECK_STACK(3);
        double e = vm_pop(vm);
        double s = vm_pop(vm);
        double ptr = vm_pop(vm);
        int pt = vm->stack_types[vm->sp+1];

        if (pt == T_STR) {
            const char* str_val = vm->string_pool[(int)ptr];
            int len = (int)strlen(str_val);
            int start = (int)s; int end = (int)e;
            if (start < 0) start += len;
            if (end < 0) end += len;
            if (start < 0) start = 0;
            if (end >= len) end = len - 1;
            int newlen = (end >= start) ? (end - start + 1) : 0;
            if (start >= len) newlen = 0;
            char* sub = vm->scratch;
            if (newlen > vm->max_string_length) newlen = vm->max_string_length;
            if (newlen > 0) memcpy(sub, str_val + start, newlen);
            sub[newlen] = '\0';
            int sid = make_string(vm, sub);
            vm_push(vm, (double)sid, T_STR);
            return;
        }

        double* base = vm_resolve_ptr(vm, ptr);
        int* types = vm_resolve_type(vm, ptr);
        int type = (int)base[HEAP_OFFSET_TYPE];
        int len = (int)base[HEAP_OFFSET_LEN];

        int start = (int)s; int end = (int)e;
        if (start < 0) start += len;
        if (end < 0) end += len;
        if (start < 0) start = 0;
        if (end >= len) end = len - 1;
        int newlen = (end >= start) ? (end - start + 1) : 0;
        if (start >= len) newlen = 0;

        if (type == TYPE_ARRAY) {
            double newptr = heap_alloc(vm, newlen + 2);
            double* newbase = vm_resolve_ptr(vm, newptr);
            int* newtypes = vm_resolve_type(vm, newptr);
            newbase[0] = TYPE_ARRAY; newbase[1] = (double)newlen;
            for (int i = 0; i < newlen; i++) {
                newbase[2 + i] = base[2 + start + i];
                newtypes[2 + i] = types[2 + start + i];
            }
            vm_push(vm, newptr, T_OBJ);
        } else {
            int elem_size = get_type_size(type);
            double newptr = heap_alloc(vm, (newlen * elem_size + 7) / 8 + 2);
            double* newbase = vm_resolve_ptr(vm, newptr);
            newbase[0] = (double)type; newbase[1] = (double)newlen;
            char* src = (char*)&base[HEAP_HEADER_ARRAY];
            char* dst = (char*)&newbase[HEAP_HEADER_ARRAY];
            if (newlen > 0) memcpy(dst, src + start * elem_size, newlen * elem_size);
            vm_push(vm, newptr, T_OBJ);
        }
    } else if (op == OP_SLICE_SET) {
        CHECK_STACK(4);
        double val = vm_pop(vm);
        double e = vm_pop(vm);
        double s = vm_pop(vm);
        double ptr = vm->stack[vm->sp]; vm_pop(vm);
        double* base = vm_resolve_ptr(vm, ptr);
        int* types = vm_resolve_type(vm, ptr);
        int type = (int)base[0];
        int len = (int)base[1];

        int start = (int)s; int end = (int)e;
        if (start < 0) start += len; if (end < 0) end += len;
        if (start < 0) start = 0; if (end >= len) end = len - 1;
        int slice_len = (end >= start) ? (end - start + 1) : 0;

        if (type == TYPE_ARRAY) {
            double* vbase = vm_resolve_ptr(vm, val);
            int* vtypes = vm_resolve_type(vm, val);
            if (vbase && (int)vbase[0] == TYPE_ARRAY) {
                int vlen = (int)vbase[1];
                int copy_len = (slice_len < vlen) ? slice_len : vlen;
                for(int i=0; i<copy_len; i++) {
                    base[2+start+i] = vbase[2+i];
                    types[2+start+i] = vtypes[2+i];
                }
            } else if (vbase) {
                int vlen = (int)vbase[1];
                int copy_len = (slice_len < vlen) ? slice_len : vlen;
                int src_type = (int)vbase[0];
                char* src = (char*)&vbase[HEAP_HEADER_ARRAY];
                for (int i = 0; i < copy_len; i++) {
                    double d = 0;
                    switch (src_type) {
                        case TYPE_U8:
                        case TYPE_BYTES:
                        case TYPE_BOOL:
                        case TYPE_BOOL_ARRAY: d = (double)((unsigned char*)src)[i]; break;
                        case TYPE_I8:         d = (double)((signed char*)src)[i]; break;
                        case TYPE_U16:        d = (double)((unsigned short*)src)[i]; break;
                        case TYPE_I16:        d = (double)((short*)src)[i]; break;
                        case TYPE_F16:        d = (double)((short*)src)[i]; break;
                        case TYPE_U32:        d = (double)((unsigned int*)src)[i]; break;
                        case TYPE_I32:        d = (double)((int*)src)[i]; break;
                        case TYPE_F32:        d = (double)((float*)src)[i]; break;
                        case TYPE_U64:        d = (double)((unsigned long long*)src)[i]; break;
                        case TYPE_I64:        d = (double)((long long*)src)[i]; break;
                        case TYPE_F64:        d = ((double*)src)[i]; break;
                        default:              d = ((double*)src)[i]; break;
                    }
                    base[2+start+i] = d;
                    types[2+start+i] = T_NUM;
                }
            }
        } else {
            double* vbase = vm_resolve_ptr(vm, val);
            if (vbase) {
                int elem_size = get_type_size(type);
                int vlen = (int)vbase[1];
                int copy_len = (slice_len < vlen) ? slice_len : vlen;
                char* dst = (char*)&base[HEAP_HEADER_ARRAY];
                if ((int)vbase[0] == TYPE_ARRAY) {
                    for (int i = 0; i < copy_len; i++) {
                        double d = vbase[2 + i];
                        int idx = start + i;
                        switch (type) {
                            case TYPE_U8:
                            case TYPE_BYTES:
                            case TYPE_BOOL:
                            case TYPE_BOOL_ARRAY: ((unsigned char*)dst)[idx] = (unsigned char)d; break;
                            case TYPE_I8:         ((signed char*)dst)[idx] = (signed char)d; break;
                            case TYPE_U16:        ((unsigned short*)dst)[idx] = (unsigned short)d; break;
                            case TYPE_I16:        ((short*)dst)[idx] = (short)d; break;
                            case TYPE_F16:        ((short*)dst)[idx] = (short)d; break;
                            case TYPE_U32:        ((unsigned int*)dst)[idx] = (unsigned int)d; break;
                            case TYPE_I32:        ((int*)dst)[idx] = (int)d; break;
                            case TYPE_F32:        ((float*)dst)[idx] = (float)d; break;
                            case TYPE_U64:        ((unsigned long long*)dst)[idx] = (unsigned long long)d; break;
                            case TYPE_I64:        ((long long*)dst)[idx] = (long long)d; break;
                            case TYPE_F64:        ((double*)dst)[idx] = (double)d; break;
                            default:              ((double*)dst)[idx] = d; break;
                        }
                    }
                } else if ((int)vbase[0] == type) {
                    char* src = (char*)&vbase[HEAP_HEADER_ARRAY];
                    memcpy(dst + start * elem_size, src, copy_len * elem_size);
                } else {
                    char* src = (char*)&vbase[HEAP_HEADER_ARRAY];
                    int src_type = (int)vbase[0];
                    for (int i = 0; i < copy_len; i++) {
                        double d = 0;
                        switch (src_type) {
                            case TYPE_U8:
                            case TYPE_BYTES:
                            case TYPE_BOOL:
                            case TYPE_BOOL_ARRAY: d = (double)((unsigned char*)src)[i]; break;
                            case TYPE_I8:         d = (double)((signed char*)src)[i]; break;
                            case TYPE_U16:        d = (double)((unsigned short*)src)[i]; break;
                            case TYPE_I16:        d = (double)((short*)src)[i]; break;
                            case TYPE_F16:        d = (double)((short*)src)[i]; break;
                            case TYPE_U32:        d = (double)((unsigned int*)src)[i]; break;
                            case TYPE_I32:        d = (double)((int*)src)[i]; break;
                            case TYPE_F32:        d = (double)((float*)src)[i]; break;
                            case TYPE_U64:        d = (double)((unsigned long long*)src)[i]; break;
                            case TYPE_I64:        d = (double)((long long*)src)[i]; break;
                            case TYPE_F64:        d = ((double*)src)[i]; break;
                            default:              d = ((double*)src)[i]; break;
                        }
                        int idx = start + i;
                        switch (type) {
                            case TYPE_U8:
                            case TYPE_BYTES:
                            case TYPE_BOOL:
                            case TYPE_BOOL_ARRAY: ((unsigned char*)dst)[idx] = (unsigned char)d; break;
                            case TYPE_I8:         ((signed char*)dst)[idx] = (signed char)d; break;
                            case TYPE_U16:        ((unsigned short*)dst)[idx] = (unsigned short)d; break;
                            case TYPE_I16:        ((short*)dst)[idx] = (short)d; break;
                            case TYPE_F16:        ((short*)dst)[idx] = (short)d; break;
                            case TYPE_U32:        ((unsigned int*)dst)[idx] = (unsigned int)d; break;
                            case TYPE_I32:        ((int*)dst)[idx] = (int)d; break;
                            case TYPE_F32:        ((float*)dst)[idx] = (float)d; break;
                            case TYPE_U64:        ((unsigned long long*)dst)[idx] = (unsigned long long)d; break;
                            case TYPE_I64:        ((long long*)dst)[idx] = (long long)d; break;
                            case TYPE_F64:        ((double*)dst)[idx] = (double)d; break;
                            default:              ((double*)dst)[idx] = d; break;
                        }
                    }
                }
            }
        }
        vm_push(vm, val, T_OBJ);
    }
}

static void exec_monitor(VM* vm) {
    //printf("\n================ [ VM MONITOR ] ================\n");
    printf(UI_BG_HEADER UI_BOLD UI_FG_WHITE "  Memory Monitor" EXTEND UI_RST "\n");

    printf(UI_BG_CONTENT UI_BOLD UI_FG_GRAY "  Arenas" EXTEND UI_RST "\n");
    printf("  Current Arena: %d, Head: %d / %d\n", vm->current_arena, vm->arenas[vm->current_arena].head, vm->arenas[vm->current_arena].capacity);
    for (int i = 1; i < MAX_ARENAS; i++) {
        if (vm->arenas[i].active && i != vm->current_arena) {
            printf("  Arena %d: Head: %d / %d\n", i, vm->arenas[i].head, vm->arenas[i].capacity);
        }
    }

    //printf("\n--- Globals ---\n");
    printf(UI_BG_CONTENT UI_BOLD UI_FG_GRAY "\n   Globals" EXTEND UI_RST "\n");
    if (vm->global_symbols) {
        for (int i = 0; i < vm->global_symbol_count; i++) {
            VMSymbol* sym = &vm->global_symbols[i];
            if ((vm->ip - 1) >= sym->start_ip && (sym->end_ip == -1 || (vm->ip - 1) <= sym->end_ip)) {
                int addr = sym->addr;
                printf("  %s: ", sym->name);
                print_recursive(vm, vm->globals[addr], vm->global_types[addr], 0, MYLO_MONITOR_DEPTH);
                printf("\n");
            }
        }
    }

    //printf("\n--- Locals (Frame FP: %d) ---\n", vm->fp);
    printf(UI_BG_CONTENT UI_BOLD UI_FG_GRAY "\n   Locals (Frame #%d)" EXTEND UI_RST "\n", vm->fp);

    bool found_any = false;
    if (vm->local_symbols) {
        for (int i = 0; i < vm->local_symbol_count; i++) {
            VMLocalInfo* sym = &vm->local_symbols[i];
            if ((vm->ip - 1) >= sym->start_ip && (sym->end_ip == -1 || (vm->ip - 1) <= sym->end_ip)) {
                int stack_idx = vm->fp + sym->stack_offset;
                if (stack_idx <= vm->sp) {
                    printf("  %s: ", sym->name);
                    print_recursive(vm, vm->stack[stack_idx], vm->stack_types[stack_idx], 0, MYLO_MONITOR_DEPTH);
                    printf("\n");
                    found_any = true;
                }
            }
        }
    }
    if (!found_any) printf("  (None)\n");
   //printf("================================================\n");
}

static void exec_cast_op(VM* vm, int target_type, bool is_check_only) {
    if (target_type == TYPE_ANY) return;

    double val = vm->stack[vm->sp];
    int current_type = vm->stack_types[vm->sp];
    
    if (current_type == T_ENUM) {
        if (target_type == TYPE_ENUM) {
            return;
        }
        if (target_type == TYPE_STR) {
            if (!is_check_only) {
                int str_id = ((unsigned long long)val >> 16) & 0xFFFF;
                vm->stack[vm->sp] = (double)str_id;
                vm->stack_types[vm->sp] = T_STR;
            }
            return;
        }
        // Extract raw number for integer casts (i32, byte, etc.)
        val = (double)((unsigned long long)val & 0xFFFF);
        if (!is_check_only) {
            vm->stack[vm->sp] = val;
            vm->stack_types[vm->sp] = T_NUM;
        }
        current_type = T_NUM;
    }

    if (target_type == TYPE_U8 || target_type == TYPE_U16 || target_type == TYPE_U32 || target_type == TYPE_U64 ||
        target_type == TYPE_I8 || target_type == TYPE_I16 || target_type == TYPE_I32 || target_type == TYPE_I64 ||
        target_type == TYPE_F16 || target_type == TYPE_F32 || target_type == TYPE_F64 ||
        target_type == TYPE_BOOL || target_type == TYPE_BOOL_ARRAY || target_type == TYPE_BYTES) {

        if (current_type != T_NUM) RUNTIME_ERROR("Type Mismatch: Expected Number");

        if (!is_check_only) {
            // Going through 64 bits wraps the same way everywhere. C doesn't define a double
            // that's too big for a smaller type, and ARM and x86 differ.
            double rounded = floor(val);
            long long whole = rounded >= -9223372036854775808.0 && rounded < 9223372036854775808.0 ? (long long)rounded : 0;
            if (target_type == TYPE_U8 || target_type == TYPE_BYTES) {
                vm->stack[vm->sp] = (double)((unsigned char)whole);
            } else if (target_type == TYPE_U16) {
                vm->stack[vm->sp] = (double)((unsigned short)whole);
            } else if (target_type == TYPE_U32) {
                vm->stack[vm->sp] = (double)((unsigned int)whole);
            } else if (target_type == TYPE_U64) {
                vm->stack[vm->sp] = (double)((unsigned long long)floor(val));
            } else if (target_type == TYPE_I8) {
                vm->stack[vm->sp] = (double)((signed char)whole);
            } else if (target_type == TYPE_I16) {
                vm->stack[vm->sp] = (double)((short)whole);
            } else if (target_type == TYPE_I32) {
                vm->stack[vm->sp] = (double)((int)whole);
            } else if (target_type == TYPE_I64) {
                vm->stack[vm->sp] = (double)((long long)floor(val));
            } else if (target_type == TYPE_BOOL || target_type == TYPE_BOOL_ARRAY) {
                vm->stack[vm->sp] = (val != 0.0) ? 1.0 : 0.0;
            }
            // f16, f32, f64 stay as floating point
        }
    }
    else if (target_type == TYPE_STR) {
        if (current_type != T_STR) RUNTIME_ERROR("Type Mismatch: Expected String");
    }
    else if (target_type == TYPE_ARRAY || target_type == TYPE_MAP) {
        if (current_type != T_OBJ) RUNTIME_ERROR("Type Mismatch: Expected Object");
    }
    else if (target_type >= 0) { // Struct ID
        if (current_type != T_OBJ) RUNTIME_ERROR("Type Mismatch: Expected Object");
        double* base = vm_resolve_ptr(vm, val);
        if (!base || (int)base[0] != target_type) RUNTIME_ERROR("Type Mismatch: Expected Struct ID %d", target_type);
    }
    else if (target_type == TYPE_ENUM) {
        if (current_type != T_ENUM) RUNTIME_ERROR("Type Mismatch: Expected Enum");
    }
}

// --- VM Execution Loop ---

int vm_step(VM* vm, bool debug_trace) {
    // 1. TUI Breakpoint Check
    if (vm->cli_debug_mode) {
         int curr = vm->lines[vm->ip];
         bool hit = false;
         for(int i=0; i<dbg_bp_count; i++) {
             // Stop if on a breakpoint AND we haven't already stopped on this line
             if (dbg_breakpoints[i] == curr && curr != vm->last_debug_line) hit = true;
         }

         if (hit) {
             vm->last_debug_line = curr;
             enter_debugger(vm);
         }

         // If we moved to a new line, reset the last_stop
         if (curr != vm->last_debug_line) vm->last_debug_line = -1;
    }

    if (vm->ip >= vm->code_size) return -1;

    if (debug_trace) {
        int op = vm->bytecode[vm->ip];
        if (op >= 0 && op <= OP_CAST_ARR) {
            printf("[TRACE] IP:%04d Line:%d SP:%2d OP:%s\n", vm->ip, vm->lines[vm->ip], vm->sp, OP_NAMES[op]);
        }
    }

    int op = vm->bytecode[vm->ip++];
    switch (op) {
        // Stack & Constants
        case OP_PSH_NUM: { int idx = vm->bytecode[vm->ip++]; vm_push(vm, vm->constants[idx], T_NUM); break; }
        case OP_PSH_STR: { int idx = vm->bytecode[vm->ip++]; vm_push(vm, (double)idx, T_STR); break; }
        case OP_DUP: CHECK_STACK(1); vm_push(vm, vm->stack[vm->sp], vm->stack_types[vm->sp]); break;
        case OP_DUP2: // Copies the top two values, in order.
            CHECK_STACK(2);
            vm_push(vm, vm->stack[vm->sp - 1], vm->stack_types[vm->sp - 1]);
            vm_push(vm, vm->stack[vm->sp - 1], vm->stack_types[vm->sp - 1]);
            break;
        case OP_POP: vm_pop(vm); break;

        // Math & Logic
        case OP_ADD:
        case OP_SUB:
        case OP_MUL:
        case OP_DIV:
        case OP_MOD: exec_math_op(vm, op); break;
        case OP_LT:
        case OP_GT:
        case OP_LE:
        case OP_GE:
        case OP_EQ:
        case OP_NEQ: exec_compare_op(vm, op); break;

        // Variables
        case OP_SET:
        case OP_GET:
        case OP_LVAR:
        case OP_SVAR: exec_var_op(vm, op); break;

        // Flow Control
        case OP_JMP:
        case OP_JZ:
        case OP_JNZ:
        case OP_CALL:
        case OP_RET: exec_flow_op(vm, op); break;
        case OP_HLT: return -1;

        // Memory & Objects
        case OP_ALLOC:
        case OP_HSET:
        case OP_HGET: exec_alloc_op(vm, op); break;

        // Arrays & Maps
        case OP_ARR:
        case OP_AGET:
        case OP_ALEN:
        case OP_ASET:
        case OP_MAP:
        case OP_MAKE_ARR: exec_array_op(vm, op); break;

        // Slices
        case OP_SLICE:
        case OP_SLICE_SET: exec_slice_op(vm, op); break;

        // Misc
        case OP_PSH_ENUM: { int idx = vm->bytecode[vm->ip++]; vm_push(vm, vm->constants[idx], T_ENUM); break; }
        case OP_CAT: {
            CHECK_STACK(2);
            double b = vm_pop(vm); int bt = vm->stack_types[vm->sp + 1];
            double a = vm->stack[vm->sp]; int at = vm->stack_types[vm->sp];
            int id = join_strings(vm, a, at, b, bt);
            vm->stack[vm->sp] = (double)id;
            vm->stack_types[vm->sp] = T_STR;
            break;
        }
        case OP_PRN: {
            CHECK_STACK(1);
            double v = vm->stack[vm->sp]; int t = vm->stack_types[vm->sp]; vm->sp--;
            print_recursive(vm, v, t, 0, -1);
            print_raw(vm, "\n");
            break;
        }
        case OP_NATIVE: {
            int id = vm->bytecode[vm->ip++];
            if(vm->natives[id]) vm->natives[id](vm);
            else RUNTIME_ERROR("Unknown Native ID %d", id);
            break;
        }
        case OP_MK_BYTES: {
            CHECK_STACK(1);
            double v = vm_pop(vm);
            const char* s = vm->string_pool[(int)v];
            int len = strlen(s);
            double ptr = heap_alloc(vm, (len+7)/8 + 2);
            double* base = vm_resolve_ptr(vm, ptr);
            base[0] = TYPE_BYTES; base[1] = (double)len;
            char* b = (char*)&base[2];
            memcpy(b, s, len);
            vm_push(vm, ptr, T_OBJ);
            break;
        }
        case OP_EMBED: {
            int len = vm->bytecode[vm->ip++];
            double ptr = heap_alloc(vm, (len+7)/8 + 2);
            double* base = vm_resolve_ptr(vm, ptr);
            base[0] = TYPE_BYTES; base[1] = (double)len;
            unsigned char* dst = (unsigned char*)&base[2];
            for(int i=0; i<len; i++) dst[i] = (unsigned char)vm->bytecode[vm->ip++];
            vm_push(vm, ptr, T_OBJ);
            break;
        }
        case OP_SCOPE_ENTER: {
            break;
        }
        case OP_SCOPE_EXIT: {
            break;
        }
        // Iterators
        case OP_IT_KEY:
        case OP_IT_VAL:
        case OP_IT_DEF: {
            CHECK_STACK(2);
            double idx_val = vm_pop(vm);
            double obj_val = vm_pop(vm);
            int idx = (int)idx_val;

            // A string gives its characters, one byte each, as indexing does.
            if (vm->stack_types[vm->sp + 1] == T_STR) {
                const char* s = vm_string(vm, (int)obj_val);
                if (idx < 0 || idx >= (int)strlen(s)) RUNTIME_ERROR("Iterator OOB");
                char ch[2] = { s[idx], '\0' };
                if (op == OP_IT_KEY) vm_push(vm, (double)idx, T_NUM);
                else vm_push(vm, (double)make_string(vm, ch), T_STR);
                break;
            }

            double* base = vm_resolve_ptr(vm, obj_val);
            int* types = vm_resolve_type(vm, obj_val);
            int type = (int)base[0];

            if (type <= TYPE_ARRAY && type != TYPE_MAP) {
                int len = (int)base[1];
                if (idx < 0 || idx >= len) RUNTIME_ERROR("Iterator OOB");
                if (op == OP_IT_KEY) vm_push(vm, (double)idx, T_NUM);
                else {
                    if (type == TYPE_ARRAY) vm_push(vm, base[2+idx], types[2+idx]);
                    else {
                        char* data = (char*)&base[HEAP_HEADER_ARRAY];
                        double res = 0;
                        switch(type) {
                            case TYPE_U8:
                            case TYPE_BYTES:
                            case TYPE_BOOL:
                            case TYPE_BOOL_ARRAY: res = (double)((unsigned char*)data)[idx]; break;
                            case TYPE_I8:         res = (double)((signed char*)data)[idx]; break;
                            case TYPE_U16:        res = (double)((unsigned short*)data)[idx]; break;
                            case TYPE_I16:        res = (double)((short*)data)[idx]; break;
                            case TYPE_F16:        res = (double)((float)((short*)data)[idx]); break;
                            case TYPE_U32:        res = (double)((unsigned int*)data)[idx]; break;
                            case TYPE_I32:        res = (double)((int*)data)[idx]; break;
                            case TYPE_F32:        res = (double)((float*)data)[idx]; break;
                            case TYPE_U64:        res = (double)((unsigned long long*)data)[idx]; break;
                            case TYPE_I64:        res = (double)((long long*)data)[idx]; break;
                            case TYPE_F64:        res = ((double*)data)[idx]; break;
                            default:              res = ((double*)data)[idx]; break;
                        }
                        vm_push(vm, res, T_NUM);
                    }
                }
            } else if (type == TYPE_MAP) {
                int count = (int)base[HEAP_OFFSET_COUNT];
                if (idx < 0 || idx >= count) RUNTIME_ERROR("Iterator OOB");
                double* data = vm_resolve_ptr(vm, base[HEAP_OFFSET_DATA]);
                int* data_types = vm_resolve_type(vm, base[HEAP_OFFSET_DATA]);
                if (op == OP_IT_VAL) vm_push(vm, data[idx*2+1], data_types[idx*2+1]);
                else vm_push(vm, data[idx*2], data_types[idx*2]);
            }
            break;
        }

        // Scoped Arenas
        case OP_NEW_ARENA: {
            int id = -1;
            for (int i = 1; i < MAX_ARENAS; i++) {
                if (!vm->arenas[i].active) { id = i; break; }
            }
            if (id == -1) RUNTIME_ERROR("Max Regions Reached");
            init_arena(vm, id);
            if (vm->arena_sp < MAX_ARENAS) {
                vm->arena_stack[vm->arena_sp++] = vm->current_arena;
            }
            vm->current_arena = id;
            break;
        }
        case OP_DEL_ARENA: {
            int id = vm->current_arena;
            if (id > 0) {
                free_arena(vm, id);
            }
            if (vm->arena_sp > 0) {
                vm->current_arena = vm->arena_stack[--vm->arena_sp];
            } else {
                vm->current_arena = 0;
            }
            break;
        }
        case OP_SET_CTX: {
            int id = (int)vm_pop(vm);
            if (id >= 0 && id < MAX_ARENAS) {
                vm->current_arena = id;
            }
            break;
        }
        case OP_NEW_ARENA_PUSH: {
            int id = -1;
            for (int i = 1; i < MAX_ARENAS; i++) {
                if (!vm->arenas[i].active) { id = i; break; }
            }
            if (id == -1) RUNTIME_ERROR("Max Regions Reached");
            init_arena(vm, id);
            vm_push(vm, (double)id, T_NUM);
            break;
        }
        case OP_PUSH_CTX: {
            if (vm->arena_sp < MAX_ARENAS) {
                vm->arena_stack[vm->arena_sp++] = vm->current_arena;
            }
            break;
        }
        case OP_POP_CTX: {
            if (vm->arena_sp > 0) {
                vm->current_arena = vm->arena_stack[--vm->arena_sp];
            } else {
                vm->current_arena = 0;
            }
            break;
        }
        case OP_FREE_ARENA: {
            CHECK_STACK(1);
            int id = (int)vm_pop(vm);
            if (id > 0 && id < MAX_ARENAS) {
                free_arena(vm, id);
                if (vm->current_arena == id) {
                    if (vm->arena_sp > 0) vm->current_arena = vm->arena_stack[--vm->arena_sp];
                    else vm->current_arena = 0;
                }
            }
            break;
        }
        case OP_MONITOR: exec_monitor(vm); break;

        case OP_CAST: {
            int target = vm->bytecode[vm->ip++];
            exec_cast_op(vm, target, false);
            break;
        }
        case OP_CHECK_TYPE: {
            int target = vm->bytecode[vm->ip++];
            exec_cast_op(vm, target, true);
            break;
        }
        case OP_RANGE: {
            CHECK_STACK(2);
            double stop = vm_pop(vm);
            double start = vm_pop(vm); // Pop but we need to push array back, so just pop both.

            // Auto-direction: 0...5 (step 1), 5...0 (step -1)
            double step = (stop >= start) ? 1.0 : -1.0;
            int count = (int)(fabs(stop - start)) + 1;
            if (count < 0) count = 0; // Safety

            double ptr = heap_alloc(vm, count + HEAP_HEADER_ARRAY);
            double* base = vm_resolve_ptr(vm, ptr);
            int* types = vm_resolve_type(vm, ptr);

            base[HEAP_OFFSET_TYPE] = TYPE_ARRAY;
            base[HEAP_OFFSET_LEN] = (double)count;

            double val = start;
            for(int i=0; i<count; i++) {
                base[HEAP_HEADER_ARRAY + i] = val;
                types[HEAP_HEADER_ARRAY + i] = T_NUM;
                val += step;
            }

            vm_push(vm, ptr, T_OBJ);
            break;
        }
        // 2. TUI Manual Breakpoint
        case OP_DEBUGGER:
            if (vm->cli_debug_mode) {
                // Manually trigger entry
                vm->last_debug_line = vm->lines[vm->ip];
                enter_debugger(vm);
            }
            break;
        case OP_CAST_ARR: {
            int target_type = vm->bytecode[vm->ip++];
            CHECK_STACK(1);
            double val = vm->stack[vm->sp];
            double* vbase = vm_resolve_ptr(vm, val);
            if (vbase) {
                int src_type = (int)vbase[0];
                if (src_type != target_type) {
                    int vlen = (int)vbase[1];
                    int elem_size = get_type_size(target_type);
                    int doubles_needed;
                    if (target_type == TYPE_ARRAY) {
                        doubles_needed = vlen;
                    } else {
                        doubles_needed = (vlen * elem_size + 7) / 8;
                    }
                    double ptr = heap_alloc(vm, doubles_needed + HEAP_HEADER_ARRAY);
                    double* base = vm_resolve_ptr(vm, ptr);
                    int* types = vm_resolve_type(vm, ptr);
                    vbase = vm_resolve_ptr(vm, val);
                    base[0] = (double)target_type;
                    base[1] = (double)vlen;
                    char* dst = (char*)&base[HEAP_HEADER_ARRAY];

                    for (int i = 0; i < vlen; i++) {
                        double d = 0;
                        if (src_type == TYPE_ARRAY) {
                            d = vbase[HEAP_HEADER_ARRAY + i];
                        } else {
                            char* src = (char*)&vbase[HEAP_HEADER_ARRAY];
                            switch (src_type) {
                                case TYPE_U8:
                                case TYPE_BYTES:
                                case TYPE_BOOL:
                                case TYPE_BOOL_ARRAY: d = (double)((unsigned char*)src)[i]; break;
                                case TYPE_I8:         d = (double)((signed char*)src)[i]; break;
                                case TYPE_U16:        d = (double)((unsigned short*)src)[i]; break;
                                case TYPE_I16:        d = (double)((short*)src)[i]; break;
                                case TYPE_F16:        d = (double)((short*)src)[i]; break;
                                case TYPE_U32:        d = (double)((unsigned int*)src)[i]; break;
                                case TYPE_I32:        d = (double)((int*)src)[i]; break;
                                case TYPE_F32:        d = (double)((float*)src)[i]; break;
                                case TYPE_U64:        d = (double)((unsigned long long*)src)[i]; break;
                                case TYPE_I64:        d = (double)((long long*)src)[i]; break;
                                case TYPE_F64:        d = ((double*)src)[i]; break;
                                default:              d = ((double*)src)[i]; break;
                            }
                        }

                        if (target_type == TYPE_ARRAY) {
                            base[HEAP_HEADER_ARRAY + i] = d;
                            types[HEAP_HEADER_ARRAY + i] = T_NUM;
                        } else {
                            switch (target_type) {
                                case TYPE_U8:
                                case TYPE_BYTES:
                                case TYPE_BOOL:
                                case TYPE_BOOL_ARRAY: ((unsigned char*)dst)[i] = (unsigned char)d; break;
                                case TYPE_I8:         ((signed char*)dst)[i] = (signed char)d; break;
                                case TYPE_U16:        ((unsigned short*)dst)[i] = (unsigned short)d; break;
                                case TYPE_I16:        ((short*)dst)[i] = (short)d; break;
                                case TYPE_F16:        ((short*)dst)[i] = (short)d; break;
                                case TYPE_U32:        ((unsigned int*)dst)[i] = (unsigned int)d; break;
                                case TYPE_I32:        ((int*)dst)[i] = (int)d; break;
                                case TYPE_F32:        ((float*)dst)[i] = (float)d; break;
                                case TYPE_U64:        ((unsigned long long*)dst)[i] = (unsigned long long)d; break;
                                case TYPE_I64:        ((long long*)dst)[i] = (long long)d; break;
                                case TYPE_F64:        ((double*)dst)[i] = (double)d; break;
                                default:              ((double*)dst)[i] = d; break;
                            }
                        }
                    }
                    vm->stack[vm->sp] = ptr;
                    vm->stack_types[vm->sp] = T_OBJ;
                }
            }
            break;
        }
    }
    return op;
}

void run_vm_from(VM* vm, int start_ip, bool debug_trace) {
    vm->ip = start_ip;
    while (vm->ip < vm->code_size) {
        if (vm_step(vm, debug_trace) == -1) break;
    }
}

void run_vm(VM* vm, bool debug_trace) {
    run_vm_from(vm, 0, debug_trace);
}



void get_lib_name(char* out, const char* base_name) {
    char temp[1024];
    strcpy(temp, base_name);
    char* dot = strrchr(temp, '.');
    if (dot) *dot = '\0';

#ifdef _WIN32
    sprintf(out, "%s.dll", temp);
#else
    if (temp[0] == '/' || (temp[0] == '.' && temp[1] == '/')) {
        sprintf(out, "%s.so", temp);
    } else {
        sprintf(out, "./%s.so", temp);
    }
#endif
}

void* load_library(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return NULL;
    fclose(f);

#ifdef _WIN32
    HMODULE h = LoadLibraryA(path);
    if (!h)
        fprintf(stderr, "Failed to load library %s (Error: %lu)\n", path, GetLastError());
    return (void*)h;
#else
    // RTLD_GLOBAL allows the plugin to see symbols if we exported them,
    // but we are using the struct method now, so standard load is fine.
    void* h = dlopen(path, RTLD_NOW);
    if (!h)
        fprintf(stderr, "Failed to load library %s (%s)\n", path, dlerror());
    return h;
#endif
}

void* get_symbol(void* handle, const char* symbol) {
#ifdef _WIN32
    if (handle) {
        return (void*)GetProcAddress((HMODULE)handle, symbol);
    }
    void* proc = (void*)GetProcAddress(GetModuleHandle(NULL), symbol);
    if (proc) return proc;

    static const char* common_dlls[] = {
        "ucrtbase.dll",
        "msvcrt.dll",
        "kernel32.dll",
        "ntdll.dll",
        "user32.dll"
    };
    for (size_t i = 0; i < sizeof(common_dlls) / sizeof(common_dlls[0]); i++) {
        HMODULE hMod = GetModuleHandleA(common_dlls[i]);
        if (!hMod) {
            hMod = LoadLibraryA(common_dlls[i]);
        }
        if (hMod) {
            proc = (void*)GetProcAddress(hMod, symbol);
            if (proc) return proc;
        }
    }
    return NULL;
#else
    if (!handle) {
#ifdef RTLD_DEFAULT
        handle = RTLD_DEFAULT;
#else
        handle = ((void*)0);
#endif
    }
    return dlsym(handle, symbol);
#endif
}


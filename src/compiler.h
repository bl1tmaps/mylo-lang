#ifndef MYLO_COMPILER_H
#define MYLO_COMPILER_H

#include "defines.h"
#include <stdbool.h>
#include "vm.h" // Needed for VM* definition

// Symbol Table Entry
typedef struct {
    char name[MAX_IDENTIFIER];
    int addr;
    int type_id;
    bool is_array;
    int scope_depth;
} Symbol;

// Local Variable Entry
typedef struct {
    char name[MAX_IDENTIFIER];
    int offset;
    int type_id;
    bool is_array;
    int scope_depth;
} LocalSymbol;

typedef struct {
    char name[MAX_IDENTIFIER];
    int stack_offset; // Offset relative to FP
    int start_ip;     // Variable becomes valid here
    int end_ip;       // Variable dies here
} DebugSym;

typedef struct {
    char name[MAX_IDENTIFIER];
    int addr;
    int param_count; // Including a method's self
} FuncDebugInfo;

extern FuncDebugInfo funcs[MAX_GLOBALS];
extern int func_count;

typedef struct {
    char name[MAX_IDENTIFIER];
    int value;
} EnumEntry;

extern EnumEntry enum_entries[MAX_ENUM_MEMBERS];
extern int enum_entry_count;

#define MAX_DEBUG_SYMBOLS 4096
extern DebugSym debug_symbols[MAX_DEBUG_SYMBOLS];
extern int debug_symbol_count;

typedef struct {
    char name[MAX_IDENTIFIER];
    char type[MAX_IDENTIFIER];
} FFIArg;

typedef struct {
    int id;
    char c_symbol_name[MAX_IDENTIFIER];
    char func_name[MAX_IDENTIFIER];
    char code_body[MAX_C_BLOCK_SIZE];
    FFIArg args[MAX_FFI_ARGS];
    int arg_count;
    char return_type[MAX_IDENTIFIER];
    void* native_symbol;
    bool is_bound;
    bool is_cfn;
} FFIBlock;

extern FFIBlock ffi_blocks[MAX_NATIVES];
extern int ffi_count;
extern int bound_ffi_count;
void dynamic_cfn_invoker(VM* vm);
extern char current_file_dir[1024];

// Expose the tables to the Debugger
extern Symbol globals[MAX_GLOBALS];
extern int global_count;

extern LocalSymbol locals[MAX_GLOBALS];
extern int local_count;

// What out.c, from --build, has to be compiled with.
#define MYLO_BUILD_SOURCES "src/vm.c src/mylolib.c src/utils.c src/debug_adapter.c src/compiler.c src/vm_options.c"

// Compiler entry point
void parse(VM* vm, char *source);
// Names the main script, so debuggers and errors can refer to it. Call before parse().
void compiler_set_main_file(VM* vm, const char* path);
// The file being compiled, so a compile error can say where it is. "" if unknown.
const char* compiler_current_file(void);
void compile_to_c_source(VM* vm, const char *output_filename);
void generate_binding_c_source(VM* vm, const char *output_filename);
void compile_repl(VM* vm, char* source, int* out_start_ip);
void compiler_reset();
// Struct names and field names from the last compile, for debuggers. NULL if out of range.
const char* compiler_struct_name(int id);
const char* compiler_struct_field(int id, int field);
void create_standalone_executable(VM* vm, const char* output_filename, const char* host_exe_path);
bool load_self_contained(VM* vm, const char* exe_path);
#endif

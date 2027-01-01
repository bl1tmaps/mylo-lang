#ifndef MYLO_DEFINES_H
#define MYLO_DEFINES_H

// VM Memory Limits
// These are the defaults. Each can be changed at runtime with a mylovm.conf file or
// -X key=value (see vm_options.h); VMs read the limits from their own fields, not these.
#define STACK_SIZE 2048
#define MAX_CODE 5368709
#define MAX_HEAP 100000000
#define MAX_GLOBALS 2048
#define MAX_CONSTANTS 1024
#define MAX_ARENAS 64         // 6 bits
#define DEFAULT_ARENA_SLOTS 1048576
#define MAX_ARENA_SLOTS (1 << 28) // PTR_OFFSET_BITS
#define MAX_SOURCE_FILES 256

// String Limits
#define MAX_STRINGS 10000
#define MAX_STRING_LENGTH 1024
#define MAX_C_HEADERS 32

// Compilation Limits
#define MAX_IDENTIFIER 256
#define MAX_STRUCTS 64
#define MAX_FIELDS 64
#define MAX_METHODS 128     // per struct
#define MAX_NATIVES 256     // the standard library plus every imported C function
#define MAX_FFI_ARGS 16
#define MAX_C_BLOCK_SIZE 1024
#define MAX_LOOP_NESTING 32
#define MAX_JUMPS_PER_LOOP 64
#define MAX_ENUM_MEMBERS 1024
#define MAX_SEARCH_PATHS 16

// Output
#define OUTPUT_BUFFER_SIZE 128000

// Types
#define TYPE_ANY -99
#define TYPE_STR -97
#define TYPE_STRING TYPE_STR
#define TYPE_VOID -96

#define TYPE_ARRAY -1
#define TYPE_BYTES -2
#define TYPE_MAP -3

#define TYPE_U8   -30
#define TYPE_U16  -31
#define TYPE_U32  -32
#define TYPE_U64  -33

#define TYPE_I8   -34
#define TYPE_I16  -10
#define TYPE_I32  -11
#define TYPE_I64  -12

#define TYPE_F16  -13
#define TYPE_F32  -14
#define TYPE_F64  -35

#define TYPE_STRUCT -40
#define TYPE_ENUM   -41
#define TYPE_BOOL   -21
#define TYPE_BOOL_ARRAY -20

#define TYPE_I16_ARRAY  -10
#define TYPE_I32_ARRAY  -11
#define TYPE_I64_ARRAY  -12
#define TYPE_F16_ARRAY  -13
#define TYPE_F32_ARRAY  -14

// Heap Layout Constants
#define HEAP_OFFSET_TYPE 0
#define HEAP_OFFSET_LEN 1
#define HEAP_OFFSET_CAP 1
#define HEAP_OFFSET_COUNT 2
#define HEAP_OFFSET_DATA 3

#define HEAP_HEADER_STRUCT 2
#define HEAP_HEADER_ARRAY 2
#define HEAP_HEADER_MAP 4
#define MYLO_MONITOR_DEPTH 4

#define MAP_INITIAL_CAP 16
#define MAX_VM_FUNCTIONS 1024
#define MAX_BUS_ENTRIES 2048
#define MAX_WORKERS 128

// FFI
#define MAX_STD_ARGS 12

// --- POINTER PACKING (Safe Generational Arenas) ---
// Offset: 28 bits (up to 256MB per arena)
// Arena:   6 bits (64 arenas)
// Gen:    14 bits (16k generations)

#define PTR_OFFSET_BITS 28
#define PTR_ARENA_BITS 6
#define PTR_GEN_BITS 14

#define PACK_PTR(gen, arena, offset) \
    ((double)( \
        ((unsigned long long)(offset)) | \
        ((unsigned long long)(arena) << PTR_OFFSET_BITS) | \
        ((unsigned long long)(gen) << (PTR_OFFSET_BITS + PTR_ARENA_BITS)) \
    ))

#define UNPACK_OFFSET(ptr) \
    ((int)((unsigned long long)(ptr) & 0xFFFFFFF))

#define UNPACK_ARENA(ptr) \
    ((int)(((unsigned long long)(ptr) >> PTR_OFFSET_BITS) & 0x3F))

#define UNPACK_GEN(ptr) \
    ((int)(((unsigned long long)(ptr) >> (PTR_OFFSET_BITS + PTR_ARENA_BITS)) & 0x3FFF))


// For bundles

#define MYLO_MAGIC "MYLO_EXE"
#define MAX_DEPENDENCIES 128

typedef struct {
    long bytecode_size;
    long const_size;     // Size of constants block
    long string_size;    // Size of string pool
    long dependency_size;
    long symbol_size;
    long function_size; // func table size
    long ffi_size;      // Size of FFI blocks table
    char magic[9];       // "MYLO_EXE\0"
} StandaloneFooter;



#endif

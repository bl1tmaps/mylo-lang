//
// Created by Bradley Pearce on 19/01/2026.
//

#ifndef MYLO_TEST_GENERATE_LIST_H
#define MYLO_TEST_GENERATE_LIST_H


#include <cstring>
#include "test_include.h"

// Toggle this define to print the source code for each test
#define PRINT_TEST_CODE false
#define PRINT_MACHINE_CODE false


// Mylo includes
extern "C" {
    #include "../src/vm.h"
    #include "../src/compiler.h"
    void compiler_reset();
    // declarations from compiler.c
    void parse(VM* vm, char* src);
    void mylo_reset(VM* vm); // If needed, or just rely on vm_init
}

// Tests the test harness
inline TestOutput test_test() {
    return {true};
}

inline TestOutput test_hello_world() {
    VM vm = {0};
    vm_init(&vm);
    MyloConfig.print_to_memory = true;

    // Note: escape the quote properly for C string "print(\"hello\")"
    std::string src = "print(\"hello\")";
    parse(&vm, const_cast<char *>(src.c_str()));
    run_vm(&vm, false);

    // Reset config so other tests don't break
    MyloConfig.print_to_memory = false;

    // Check if the output buffer actually contains the output
    // Note: OP_PRN adds a newline "\n"
    TestOutput output;
    // Check string pool
    output.result = (strcmp(vm.string_pool[(int)vm.globals[0]], "hello") == 0);
    output.result_string = output.result ? "" : "Expected 'hello' and got '" + std::string(vm.string_pool[(int)vm.globals[0]]) + "'";
    vm_cleanup(&vm);
    return output;
}

// The test VM, exposed here for post test hooks
VM test_vm;

inline TestOutput run_error_test(const std::string& src) {
    vm_init(&test_vm);
    compiler_reset();
    bool threw = false;
    try {
        parse(&test_vm, const_cast<char *>(src.c_str()));
    } catch (std::exception &e) {
        threw = true;
    }
    vm_cleanup(&test_vm);
    return {threw, threw ? "" : "Expected compiler error but got none"};
}

inline TestOutput run_source_test(const std::string& src, const std::string& expected, bool clean_up = true) {
    vm_init(&test_vm);
    compiler_reset();
    MyloConfig.print_to_memory = true;
    
    if (PRINT_TEST_CODE) {
        std::cout << std::endl;
        std::cout << src << std::endl;
    }

    parse(&test_vm, const_cast<char *>(src.c_str()));
    run_vm(&test_vm, PRINT_MACHINE_CODE);

    // Reset config so other tests don't break
    MyloConfig.print_to_memory = false;

    // Check if the output buffer actually contains the output
    // Note: OP_PRN adds a newline "\n"
    TestOutput output;
    output.result = (strcmp(test_vm.output_char_buffer, expected.c_str()) == 0);
    output.result_string = output.result ? "" : "Expected '" + expected + "'" + "and got '" + std::string(test_vm.output_char_buffer) + "'";
    if (clean_up)
        vm_cleanup(&test_vm);
    return output;
}

// Runs src, which must stop with an error that contains message. compile says which kind:
// one from the compiler, before anything runs, or one from the running program.
inline TestOutput run_message_test(const std::string& src, const std::string& message, bool compile) {
    vm_init(&test_vm);
    compiler_reset();
    MyloConfig.print_to_memory = true;
    MyloConfig.debug_mode = true; // Passes the whole message to the error callback.
    bool compiled = false;
    std::string got = "no error";
    try {
        parse(&test_vm, const_cast<char *>(src.c_str()));
        compiled = true;
        run_vm(&test_vm, false);
    } catch (std::exception &e) {
        got = e.what();
    }
    MyloConfig.debug_mode = false;
    MyloConfig.print_to_memory = false;
    vm_cleanup(&test_vm);
    bool result = got.find(message) != std::string::npos && compiled == !compile;
    return {result, "Expected '" + message + "' and got '" + got + "' from\n" + src};
}
inline TestOutput run_compile_error_test(const std::string& src, const std::string& message) {
    return run_message_test(src, message, true);
}
inline TestOutput run_runtime_error_test(const std::string& src, const std::string& message) {
    return run_message_test(src, message, false);
}

// The first failure, or a pass.
inline TestOutput all_of(const std::vector<TestOutput>& results) {
    for (auto &r : results) if (!r.result) return r;
    return {true, ""};
}

inline TestOutput test_math_simple() {
    std::string src = """"
    "print((((5 + 2)*7)+1)/2)\n";
    std::string expected = """"
        "25\n"; // As it is an array, it is promoted to num array :')
    return run_source_test(src, expected);
}

inline TestOutput test_logic() {
    std::string src = """"
    "if (0 < 1) {print(1)} else {print(0)}\n"
    "if (1 > 1) {print(0)} else {print(1)}\n"
    "if (1 >= 1) {print(1)} else {print(0)}\n"
    "if (1 == 1) {print(1)} else {print(0)}\n"
    "if (1 || 0) {print(1)} else {print(0)}\n"
    "if (1 != 0) {print(1)} else {print(0)}\n"
    "if (0 <= 1) {print(1)} else {print(0)}\n"
    "if (1 && 1) {print(1)} else {print(0)}\n";

    std::string expected = """"
        "1\n1\n1\n1\n1\n1\n1\n1\n"; // As it is an array, it is promoted to num array :')
    return run_source_test(src, expected);
}


inline TestOutput test_change_types() {
    // Redefinition / type mutation in same scope must cause compiler error
    return run_error_test("x: string = \"hi\"\nx = 1\n");
}

inline TestOutput test_ifs() {

    // Note: escape the quote properly for C string "print(\"hello\")"
    std::string src = """"
    "x: i32 = 5\n"
    "if x <= 5 {\n"
        "print(\"it is less than or equals 5\")\n"
    "} else {\n"
        "print(\"its greater than 5\")"
    "}";

    std::string expected = """"
    "it is less than or equals 5\n";

    return run_source_test(src, expected);
}

inline TestOutput test_elif() {

    // Note: escape the quote properly for C string "print(\"hello\")"
    std::string src = """"
    "x: i32 = 6\n"
    "if x <= 5 {\n"
        "print(\"it is less than or equals 5\")\n"
    "} elif x == 6 {\n"
        "print(\"Ok\")"
    "} else { print(2) }";

    std::string expected = """"
    "Ok\n";

    return run_source_test(src, expected);
}

inline TestOutput test_fib() {

    // Note: escape the quote properly for C string "print(\"hello\")"
    std::string src = """"
    "fn fib(n) {\n"
        "if (n < 2) {\n"
            "ret n\n"
        "}\n"
        // Recursively call fib
        "ret fib(n - 1) + fib(n - 2)\n"
    "}\n"
    "print(\"Calculating Fib(10)...\")\n"
    "result: i32 = fib(10)\n"
    "print(result)";

    std::string expected = """"
    "Calculating Fib(10)...\n"
    "55\n";

    return run_source_test(src, expected);
}

inline TestOutput test_ternary() {

    // Note: escape the quote properly for C string "print(\"hello\")"
    std::string src = """"
    "x: i32 = 3\n"
    "print(f\"hello { x > 3 ? \"little one\" else \"not little one}\")";


    std::string expected = """"
    "hello not little one\n";

    return run_source_test(src, expected);
}

inline TestOutput test_literal_loop() {
    std::string src = """"
    "for (i in 0...5) {\n"
    "print(i)"
    "}";

    std::string expected = """"
    "0\n1\n2\n3\n4\n5\n";

    return run_source_test(src, expected);
}

inline TestOutput test_literal_reverse() {
    std::string src = """"
    "for (i in 5...0) {\n"
    "print(i)"
    "}";

    std::string expected = """"
    "5\n4\n3\n2\n1\n0\n";

    return run_source_test(src, expected);
}

inline TestOutput test_variable_loop() {
    std::string src = """"
    "x: i32 = 3\n"
    "for (i in x...5) {\n"
    "print(i)"
    "}"
    "for (i in 5...x) {\n"
    "print(i)"
    "}";

    std::string expected = """"
    "3\n4\n5\n5\n4\n3\n";

    return run_source_test(src, expected);
}

inline TestOutput test_struct() {

    std::string src = """"
    "struct my_struct {\n"
        "age: u32\n"
        "name: string\n"
    "}\n"

    "person : my_struct = { age=30, name=\"Andy\" }\n"
    "age: u32 = person.age\n"

    "print(person)\n"
    "print(age)\n"
    "print(person.name)\n";

    std::string expected = """"
    "[Struct Ref:0]\n"
    "30\n"
    "Andy\n";

    return run_source_test(src, expected);
}

inline TestOutput test_maps() {

    std::string src = """"
    // 1. Creation: Map literal syntax
    "my_map: map = { \"name\"=\"foo\", \"age\"=32 }\n"

    // Print the map object (should be Ref: 0 if it's the first allocation)
    "print(my_map)\n"

    // 2. Read: Access by key
    "print(my_map[\"name\"])\n"
    "print(my_map[\"age\"])\n"

    // 3. Update: Change existing value
    "my_map[\"name\"] = \"bar\"\n"
    "print(my_map[\"name\"])\n"

    // 4. Insert: Add new key-value pair
    "my_map[\"city\"] = \"London\"\n"
    "print(my_map[\"city\"])\n"

    // 5. Contains check
    "if (contains(my_map, \"city\")) {\n"
        "print(\"Found\")\n"
    "}\n";

    std::string expected = """"
    "{name: \"foo\", age: 32}\n"
    "foo\n"
    "32\n"
    "bar\n"
    "London\n"
    "Found\n";

    return run_source_test(src, expected);
}

inline TestOutput test_to_num() {

    std::string src = """"
    // 1. Creation: Map literal syntax
    "x: string = \"1\"\n"
    "if (to_num(x) == 1) {\n"
    "print(x)\n"
    "}"
    "y: string = \"2.8\"\n"
    "if (to_num(y) == 2.8) {\n"
    "print(y)\n"
    "}";

    std::string expected = """"
    "1\n"
    "2.8\n";

    return run_source_test(src, expected);
}

inline TestOutput test_to_str() {

    std::string src = """"
    // 1. Creation: Map literal syntax
    "x: i32 = 1\n"
    "if (to_string(x) == \"1\") {\n"
        "print(x)\n"
    "}"
    "y: f64 = 2.8\n"
    "if (to_string(y) == \"2.8\") {\n"
    "print(y)\n"
    "}";

    std::string expected = """"
    "1\n"
    "2.8\n";

    return run_source_test(src, expected);
}

inline TestOutput test_string_interp() {

    std::string src = """"
    "name: string = \"Ben\"\n"
    "age: f64 = 37.5\n"
    "s: string = f\"I am {name}, and I am {age + 2.5}\"\n"
    "print(s)";

    std::string expected = """"
    "I am Ben, and I am 40\n";

    return run_source_test(src, expected);
}

inline TestOutput test_scope() {

    std::string src = """"
    "x: i32 = 5\n"

    "fn foo() {\n"
        "x: i32 = 10\n"
        "ret x\n"
    "}\n"

    "y: i32 = foo()\n"
    "print(x)"
    "print(y)";

    std::string expected = """"
    "5\n10\n";

    return run_source_test(src, expected);
}

inline TestOutput test_namespace() {

    std::string src = """"
    "foo: i32 = 5\n"
    "mod MySpace {\n"
        "fn foo() {\n"
            "ret 10\n"
        "}\n"
    "}\n"
    "print(foo)\n"
    "print(MySpace::foo())\n";

    std::string expected = """"
    "5\n10\n";

    return run_source_test(src, expected);
}

inline TestOutput test_while_for() {

    std::string src = """"
    "i: i32 = 0\n"
    "for (i < 2) {\n"
        "print(i)\n"
        "i = i + 1\n"
    "}\n";

    std::string expected = """"
    "0\n1\n";

    return run_source_test(src, expected);
}

inline TestOutput test_var_access() {

    std::string src = """"
    "struct my_struct {\n"
        "name: string\n"
    "}\n"
    "person : my_struct = {name=\"Andy\"}\n"

    "fn hi(n : my_struct) {\n"
        "print(f\"Hi {n.name}\")\n"
        "ret\n"
    "}\n"
    "fn change_name(x : my_struct) {\n"
        "x.name = \"Darren\""
        "ret x\n"
    "}\n"
    "hi(change_name(person))\n";

    std::string expected = """"
    "Hi Darren\n";

    return run_source_test(src, expected);
}

inline TestOutput test_arrays() {

    std::string src = """"
    "my_list: string[] = [\"m\", \"o\", \"o\", \"n\"]\n"

    // prints 'm'
    "print(my_list[0])\n"

    "for (x in my_list) {\n"
        "print(x)\n"
    "}\n"

    "next_list: i32[] = [1, 2, 33]\n"
    "for (x in next_list) {\n"
        "print(x)\n"
    "}\n";

    std::string expected = """"
    "m\nm\no\no\nn\n1\n2\n33\n";

    return run_source_test(src, expected);
}

inline TestOutput test_list_array() {

    std::string src = """"
    "struct Color {\n"
        "rgba: i32\n"
    "}\n"
    "my_list: Color[] = [{rgba= 255}, {rgba= 444}]\n"

    "for (x: Color in my_list) {\n"
        "print(x.rgba)\n"
    "}\n";

    std::string expected = """"
    "255\n444\n";

    return run_source_test(src, expected);
}

inline TestOutput test_list_concat() {

    std::string src = """"
    "struct Color {\n"
        "rgba: i32\n"
    "}\n"
    "my_list: Color[] = []\n"
    "my_list = my_list + [{rgba=500}, {rgba=800}, {rgba=22}]\n"
    "print(my_list[1].rgba)\n";

    std::string expected = """"
    "800\n";

    return run_source_test(src, expected);
}

inline TestOutput test_typed_list_concat() {
    std::string src =
    "a: f64[] = [1, 2.5]\n"
    "a = a + [3]\n"
    "print(a)\n"
    "b: i32[] = [1, 2]\n"
    "print(b + [3, 4])\n"
    "print([0] + b)\n"
    "c: u8[] = [7]\n"
    "print(c + b)\n"
    "for (i in 0...2) { a = a + [i * 0.5] }\n"
    "print(a)\n";

    std::string expected = "[1, 2.5, 3]\n[1, 2, 3, 4]\n[0, 1, 2]\n[7, 1, 2]\n[1, 2.5, 3, 0, 0.5, 1]\n";
    return run_source_test(src, expected);
}

inline TestOutput test_elementwise_math() {
    std::string src =
    "a: f64[] = [1, 2.5, 4]\n"
    "b: i32[] = [2, 2, 5]\n"
    "print(a * b)\n"
    "print(a * a - b)\n"
    "print(b / [2, 4, 5])\n"
    "print(b % [2, 3, 3])\n";
    return run_source_test(src, "[2, 5, 20]\n[-1, 4.25, 11]\n[1, 0.5, 1]\n[0, 2, 2]\n");
}

// Each result is too big for what's left of the arena, so the arena moves during the operation.
inline TestOutput test_array_math_while_growing() {
    std::string src =
    "a: f64[] = [0...600000]\n"
    "b: f64[] = a * 2\n"
    "print(b[600000])\n"
    "c: f64[] = b + [5]\n"
    "print(c[600000])\n"
    "print(c[600001])\n"
    "d: f64[] = c + c\n"
    "print(d[1200002])\n";
    return run_source_test(src, "1200000\n1200000\n5\n1200000\n");
}

inline TestOutput test_string_concat() {

    std::string src = """"
    "print(\"He\" + \"llo\")\n"
    "print(\"He\" + 77)\n";

    std::string expected = """"
    "Hello\nHe77\n";

    return run_source_test(src, expected);
}


inline TestOutput test_list_slices() {

    std::string src = """"
    "struct Color {\n"
    "rgba: i32\n"
    "}\n"
    "my_list: Color[] = []\n"
    "my_list = my_list + [{rgba=500}, {rgba=400}, {rgba=300}, {rgba=700}, {rgba=900}]\n"
    "my_list = my_list[1:3]\n"
    // prints 'm'
    "for (x: Color in my_list) {\n"
        "print(x.rgba)\n"
    "}\n";

    std::string expected = """"
    "400\n300\n700\n";

    return run_source_test(src, expected);
}

inline TestOutput test_func_iterator_passing() {

    std::string src = """"
    "struct foo {\n"
        "name: string\n"
    "}\n"

    "fn list_names(n : foo[])\n"
    "{\n"
        "for (x : foo in n) {\n"
            "print(x.name)\n"
        "}\n"
        "ret\n"
    "}\n"
    "myvar0: foo[] = [{name=\"Harry\"}, {name=\"Barry\"}, {name=\"John\"}]\n"

    // This prints 'Harry', 'Barry', 'John'
    "list_names(myvar0)\n";
    std::string expected = """"
    "Harry\nBarry\nJohn\n";

    return run_source_test(src, expected);
}

inline TestOutput test_for_break() {

    std::string src = """"
    "for (x in 0...5) {\n"
        "print(x)\n"
        "if (x > 2) {\n"
            "break\n"
        "}\n"
    "}\n";

    std::string expected = """"
    "0\n1\n2\n3\n";

    return run_source_test(src, expected);
}

inline TestOutput test_for_var_break() {

    std::string src = """"
    "x: i32 = 0\n"
    "for (x < 5) {\n"
        "print(x)\n"
        "if (x > 2) {\n"
            "break\n"
        "}\n"
        "x = x + 1"
    "}\n";

    std::string expected = """"
    "0\n1\n2\n3\n";

    return run_source_test(src, expected);
}

inline TestOutput test_forever() {

    std::string src = """"
    "x: i32 = 0\n"
    "forever {\n"
        "print(x)\n"
        "x = x + 1\n"
        "if (x > 2) {\n"
            "break\n"
        "}\n"
    "}\n";

    std::string expected = """"
    "0\n1\n2\n";

    return run_source_test(src, expected);
}

inline TestOutput test_for_continue() {

    std::string src = """"
    "for (x in 0...5) {\n"
        "if (x < 2) {\n"
            "continue\n"
        "}\n"
        "print(x)\n"
    "}\n";

    std::string expected = """"
    "2\n3\n4\n5\n";

    return run_source_test(src, expected);
}

inline TestOutput test_file_str_io() {

    std::string src = """"
    "write_file(\"test.txt\", \"Line1\n\", \"w\")\n"
    // "a" = append mode (replaces append_file)
    "write_file(\"test.txt\", \"Line2\n\", \"a\")\n"
    "lines: array = read_lines(\"test.txt\")\n"
    "for (line in lines) {\n"
        "print(line)\n"
    "}\n";

    std::string expected = """"
    "Line1\nLine2\n";

    return run_source_test(src, expected);
}

inline TestOutput test_len() {

    std::string src = """"
    "x: i32[] = [1, 2, 3, 4]\n"
    // "a" = append mode (replaces append_file)
    "print(len(x))\n";
    std::string expected = """"
    "4\n";

    return run_source_test(src, expected);
}

inline TestOutput test_file_bin_io() {

    std::string src = """"
    "bytes: u8[] = [65, 66, 67, 10]\n"
    "write_bytes(\"data.bin\", bytes)\n"

    "read_data: array = read_bytes(\"data.bin\", 1)\n"
    "for (b in read_data) {\n"
        "print(b)\n"
    "}\n";

    std::string expected = """"
    "65\n66\n67\n10\n";

    return run_source_test(src, expected);
}

inline TestOutput test_contains() {

    std::string src = """"
    "list: string[] = [\"apple\", \"banana\", \"cherry\"]\n"
    "if (contains(list, \"banana\")) {\n"
        "print(\"A\")\n"
    "}\n"

    "if (contains(\"Teamwork\", \"work\")) {\n"
        "print(\"B\")\n"
    "}\n"
    "if (contains(\"Teamwork\", \"fnarf\")) {\n"
    "}\n"
    "else {"
        "print(\"C\")\n"
    "}";

    std::string expected = """"
    "A\nB\nC\n";

    return run_source_test(src, expected);
}

inline TestOutput test_enums() {

    std::string src = """"
    "enum Transport {\n"
        "car,\n"
        "bike,\n"
        "truck,\n"
    "}\n"
    "myvar: Transport = Transport::car\n"
    "if (myvar == Transport::bike) {\n"
        "print(\"A\")\n"
    "}\n"

    "if (myvar == Transport::car) {\n"
        "print(\"B\")\n"
    "}\n";
    std::string expected = """"
    "B\n";

    return run_source_test(src, expected);
}

inline TestOutput test_module_path_and_import() {

    std::string src = """"
#ifdef MYLO_TESTS_DIR
    "module_path(\"" MYLO_TESTS_DIR "\")\n"
#endif
    // Assumes run from build
    "module_path(\"../tests/\")\n"
    "module_path(\"tests/\")\n"
    "module_path(\"../../tests/\")\n"
    "import \"test_import.mylo\"\n"
    "my_test()\n";
    std::string expected = """"
    "3\n";

    return run_source_test(src, expected);
}

inline TestOutput test_bool() {

    std::string src = """"
    "if (true == false) {\n"
    "print(true)\n"
    "}\n"
    "else {\n"
    "print(false)\n"
    "}\n"
    "if (true == true) {\n"
    "print(true)\n"
    "}\n"
    "else {\n"
    "print(false)\n"
    "}\n";


    std::string expected = """"
    "0\n1\n";

    return run_source_test(src, expected);
}

inline TestOutput test_bytes_print() {

    std::string src = """"
    "header: u8[] = b\"PNG\"\n"
    "print(header)\n";

    std::string expected = """"
    "b\"PNG\"\n";
    return run_source_test(src, expected);
}

inline TestOutput test_bytes_hex_print() {

    std::string src = """"
    "header: u8[] = b\"\\xFF\"\n"
    "print(to_num(header[0]))\n";

    std::string expected = """"
    "255\n";
    return run_source_test(src, expected);
}

inline TestOutput test_byte_iterator() {

    std::string src = """"
    "header: u8[] = b\"1298\"\n"
    "for (x in header) {\n"
    "print(x)\n"
    "}";
    std::string expected = """"
    "49\n50\n57\n56\n";
    return run_source_test(src, expected);
}

inline TestOutput test_map_iterator() {

    std::string src = """"
    "header: map = {\"cat\"=\"Glad\", \"dog\"=\"Meg\"}"
    "for (key, value in header) {\n"
    "print(f\"{key}, {value}\")\n"
    "}";
    std::string expected = """"
    "cat, Glad\ndog, Meg\n";
    return run_source_test(src, expected);
}

inline TestOutput test_map_passing() {

    std::string src = """"
    "fn foo() {\n"
        "header: map = {}\n"
        "for (x in 0...3) {\n"
            "header[x] = x+1\n"
        "}\n"
        "print(header)\n"
        "ret header\n"
    "}\n"
    "o: map = foo()\n"
    "print(o)\n";
    std::string expected = """"
    "{0: 1, 1: 2, 2: 3, 3: 4}\n{0: 1, 1: 2, 2: 3, 3: 4}\n";
    return run_source_test(src, expected);
}

inline TestOutput test_byte_slice_iterator() {

    std::string src = """"
    "header: u8[] = b\"1298\"\n"
    "slice: u8[] = header[1:2]"
    "for (x in slice) {\n"
        "print(x)\n"
    "}";
    std::string expected = """"
    "50\n57\n";
    return run_source_test(src, expected);
}

inline TestOutput test_byte_slice_assignment() {

    std::string src = """"
    "header: u8[] = b\"1111\"\n"
    "header[1:2] = b\"22\"\n"
    "for (x in header) {\n"
        "print(x)\n"
    "}";
    std::string expected = """"
    "49\n50\n50\n49\n";
    return run_source_test(src, expected);
}

inline TestOutput test_array_slice_assignment() {

    std::string src = """"
    "header: i32[] = [1, 2, 3, 4]\n"
    "header[1:2] = [5, 6]\n"
    "for (x in header) {\n"
        "print(x)\n"
    "}";
    std::string expected = """"
    "1\n5\n6\n4\n";
    return run_source_test(src, expected);
}

inline TestOutput test_list_reserve() {

    std::string src = """"
    "header: i32[] = list(5)\n"
    "for (x in header) {\n"
        "print(x)\n"
    "}";
    std::string expected = """"
    "0\n0\n0\n0\n0\n";
    return run_source_test(src, expected);
}

inline TestOutput test_list_add() {

    std::string src = """"
    "header: i32[] = list(4)\n"
    "header = add(header, 1, 22)"
    "for (x in header) {\n"
        "print(x)\n"
    "}";
    std::string expected = """"
    "0\n22\n0\n0\n0\n";
    return run_source_test(src, expected);
}

inline TestOutput test_list_remove() {

    std::string src = """"
    "header: i32[] = list(4)\n"
    "header = add(header, 1, 22)\n"
    "header = remove(header, 0)"
    "for (x in header) {\n"
        "print(x)\n"
    "}";
    std::string expected = """"
    "22\n0\n0\n0\n";
    return run_source_test(src, expected);
}

inline TestOutput test_map_remove() {

    std::string src = """"
    "header: map = {\"cat\"=\"Glad\", \"dog\"=\"Meg\"}\n"
    "header = remove(header, \"cat\")\n"
    "for (key, value in header) {\n"
    "print(f\"{key}, {value}\")\n"
    "}";
    std::string expected = """"
    "dog, Meg\n";
    return run_source_test(src, expected);
}

inline TestOutput test_arr_str_slice_assignment() {

    std::string src = """"
    "header: string[] = [\"cart\", \"dorg\", \"fox\", \"rat\"]\n"
    "header[0:1] = [\"cat\", \"dog\"]\n"
    "for (x in header) {\n"
        "print(x)\n"
    "}";
    std::string expected = """"
    "cat\ndog\nfox\nrat\n";
    return run_source_test(src, expected);
}


inline TestOutput test_vector_ops_add() {

    std::string src = """"
    "x: i32[] = [1,2,3,4,5]\n"
    "x = x[2:3] + x[2]\n"
    "for (y in x) {\n"
        "print(y)\n"
    "}";
    std::string expected = """"
    "6\n7\n";
    return run_source_test(src, expected);
}

inline TestOutput test_vector_ops_mul() {

    std::string src = """"
    "x: i32[] = [1,2,3,4,5]\n"
    "x = x * x[2]\n"
    "for (y in x) {\n"
        "print(y)\n"
    "}";
    std::string expected = """"
    "3\n6\n9\n12\n15\n";
    return run_source_test(src, expected);
}

inline TestOutput test_vector_str_add() {

    std::string src = """"
    "x: string[] = [\"cat\",\"dog\"]\n"
    "x = x + \"fish\"\n"
    "for (y in x) {\n"
        "print(y)\n"
    "}";
    std::string expected = """"
    "catfish\ndogfish\n";
    return run_source_test(src, expected);
}

inline TestOutput test_vector_byte_add() {

    std::string src = """"
    "x: array = [b\"\\xFE\",b\"\\xFE\"]\n"
    "x = x + b\"\\xFE\"\n"
    "for (y in x) {\n"
        "print(y)\n"
    "}";
    std::string expected = """"
    "b\"\\xFE\\xFE\"\nb\"\\xFE\\xFE\"\n";
    return run_source_test(src, expected);
}

inline TestOutput test_bytes_vector_add() {

    std::string src = """"
    "header: u8[] = b\"\\xFE\\xFE\"\n"
    "header = header + 1"
    "print(to_num(header[0]))\n";
    std::string expected = """"
    "255\n";
    return run_source_test(src, expected);
}


inline TestOutput test_where_str() {

    std::string src = """"
        "header: string = \"ohblast\""
        "print(where(header,\"blast\"))\n";
    std::string expected = """"
        "2\n";
    return run_source_test(src, expected);
}

inline TestOutput test_where_list() {

    std::string src = """"
        "header: i32[] = [1,2,3,4,5]\n"
        "print(where(header,4))\n";
    std::string expected = """"
        "3\n";
    return run_source_test(src, expected);
}

inline TestOutput test_split_str() {

    std::string src = """"
        "header: string = \"a,b,c\"\n"
        "parts: array = split(header, \",\")\n"
        "print(parts[0])\n"
        "print(parts[1])\n";
    std::string expected = """"
        "a\nb\n";
    return run_source_test(src, expected);
}

inline TestOutput test_print_array() {

    std::string src = """"
        "header: string = \"[1,2,3,4,5,6,7,8,99]\"\n"
        "print(header)\n";
    std::string expected = """"
        "[1,2,3,4,5,6,7,8,99]\n";
    return run_source_test(src, expected);
}

inline TestOutput test_print_map() {

    std::string src = """"
        "header: map = {\"foo\"=99, \"bar\"=88}\n"
        "print(header)\n";
    std::string expected = """"
        "{foo: 99, bar: 88}\n";
    return run_source_test(src, expected);
}

inline TestOutput test_range() {

    std::string src = """"
        "header: array = range(0,2,10)\n"
        "print(header)\n";
    std::string expected = """"
        "[0, 2, 4, 6, 8, 10]\n";
    return run_source_test(src, expected);
}

inline TestOutput test_range_rev() {
    std::string src = """"
        "header: array = range(10,2,-2)\n"
        "print(header)\n";
    std::string expected = """"
        "[10, 8, 6, 4, 2, 0, -2]\n";
    return run_source_test(src, expected);
}

inline TestOutput test_range_dec() {
    std::string src = """"
        "header: array = range(-0.1,0.1,0)\n"
        "print(header)\n";
    std::string expected = """"
        "[-0.1, 0]\n";
    return run_source_test(src, expected);
}

inline TestOutput test_for_list() {
    std::string src = """"
        "fn foo(x) { ret x*2} \n"
        "header: array = range(0,1,3)\n"
        "x: array = for_list(\"foo\", header)\n"
        "print(x)";
    std::string expected = """"
        "[0, 2, 4, 6]\n";
    return run_source_test(src, expected);
}

inline TestOutput test_for_list_str() {
    std::string src = """"
        "fn foo(x) { ret f\"{x}fish\"} \n"
        "header: string[] = [\"cat\",\"dog\"]\n"
        "x: array = for_list(\"foo\", header)\n"
        "print(x)";
    std::string expected = """"
        "[\"catfish\", \"dogfish\"]\n";
    return run_source_test(src, expected);
}

inline TestOutput test_filter_i32() {
    std::string src = """"
        "my_list : i32[] = [0...10]\n"
        "fn bigger_than_5(x: i32) -> bool {\n"
        "    ret x > 5\n"
        "}\n"
        "print(filter(my_list, \"bigger_than_5\"))\n"
        "print(filter(\"bigger_than_5\", my_list))\n";
    std::string expected = """"
        "[6, 7, 8, 9, 10]\n"
        "[6, 7, 8, 9, 10]\n";
    return run_source_test(src, expected);
}

inline TestOutput test_for_list_i32() {
    std::string src = """"
        "my_list : i32[] = [1...5]\n"
        "fn double_val(x: i32) -> i32 {\n"
        "    ret x * 2\n"
        "}\n"
        "print(for_list(my_list, \"double_val\"))\n"
        "print(for_list(\"double_val\", my_list))\n";
    std::string expected = """"
        "[2, 4, 6, 8, 10]\n"
        "[2, 4, 6, 8, 10]\n";
    return run_source_test(src, expected);
}

inline TestOutput test_filter_struct_array() {
    std::string src = """"
        "struct Item {\n"
        "    id: i32,\n"
        "    price: f64\n"
        "}\n"
        "fn is_expensive(item: Item) -> bool {\n"
        "    ret item.price > 50.0\n"
        "}\n"
        "items: Item[] = [{id = 1, price = 19.99}, {id = 2, price = 89.5}, {id = 3, price = 120.0}]\n"
        "res: Item[] = filter(items, \"is_expensive\")\n"
        "print(len(res))\n"
        "for (it: Item in res) {\n"
        "    print(it.id)\n"
        "}\n";
    std::string expected = """"
        "2\n"
        "2\n"
        "3\n";
    return run_source_test(src, expected);
}

inline TestOutput test_for_list_struct_array() {
    std::string src = """"
        "struct Item {\n"
        "    id: i32,\n"
        "    price: f64\n"
        "}\n"
        "fn get_id(item: Item) -> i32 {\n"
        "    ret item.id\n"
        "}\n"
        "items: Item[] = [{id = 10, price = 5.0}, {id = 20, price = 15.0}]\n"
        "ids: i32[] = for_list(items, \"get_id\")\n"
        "print(ids)\n";
    std::string expected = """"
        "[10, 20]\n";
    return run_source_test(src, expected);
}

inline TestOutput test_filter_f64() {
    std::string src = """"
        "floats: f64[] = [1.2, 5.5, 3.1, 9.8]\n"
        "fn above_four(x: f64) -> bool {\n"
        "    ret x > 4.0\n"
        "}\n"
        "print(filter(floats, \"above_four\"))\n";
    std::string expected = """"
        "[5.5, 9.8]\n";
    return run_source_test(src, expected);
}

inline TestOutput test_param_filter_both_orders() {
    std::string src = """"
        "my_list: i32[] = [1, 5, 10, 15, 20]\n"
        "fn greater_than(x: i32, threshold: i32) -> bool {\n"
        "    ret x > threshold\n"
        "}\n"
        "print(param_filter(my_list, \"greater_than\", 9))\n"
        "print(param_filter(\"greater_than\", my_list, 9))\n";
    std::string expected = """"
        "[10, 15, 20]\n"
        "[10, 15, 20]\n";
    return run_source_test(src, expected);
}

inline TestOutput test_min() {
    std::string src = """"
        "print(min(0.4, 0.2))\n";
    std::string expected = """"
        "0.2\n";
    return run_source_test(src, expected);
}

inline TestOutput test_max() {
    std::string src = """"
        "print(max(0.4, 0.2))\n";
    std::string expected = """"
        "0.4\n";
    return run_source_test(src, expected);
}

inline TestOutput test_dist() {
    std::string src = """"
        "print(distance(0,0,1,1))\n";
    std::string expected = """"
        "1.41421\n";
    return run_source_test(src, expected);
}

inline TestOutput test_mix() {
    std::string src = """"
        "print(mix(0,1,.5))\n";
    std::string expected = """"
        "0.5\n";
    return run_source_test(src, expected);
}

inline TestOutput test_list_min_max() {
    std::string src = """"
    "nums: i32[] = [10, 5, 20, 2]\n"
    "print(min_list(nums))\n" // 2
    "print(max_list(nums))\n"; // 20\n";
    std::string expected = """"
        "2\n20\n";
    return run_source_test(src, expected);
}


inline TestOutput test_strong_types_list() {
    std::string src = """"
    "pixels: u8[] = [255, 0, 128]\n"  // Stored as bytes in heap
    "mesh: f32[] = [1.5, 0.2, -3.4]\n" // Stored as floats in heap
    "counts: i32[] = [1000, 2000]\n"   // Stored as ints in heap
    "print(pixels)\n"
    "print(mesh)\n"
    "print(counts)\n";
    std::string expected = """"
        "b\"\\xFF\\x00\\x80\"\n[1.5, 0.2, -3.4]\n[1000, 2000]\n";
    return run_source_test(src, expected);
}


// Region tests removed because GC supersedes regions

inline TestOutput test_loop_scoping() {
    std::string src = 
    "x: i32 = 0\n"
    "forever {f: array = range(0,1,1000)\n x = x + 1 \n if (x > 2) {break}}\n"
    "x = 0 \n for (f in range(0,1,1000)){\n x = x + 1 \n if (x > 2) {break}}\n"
    "print(1)";
    std::string expected = 
        "1\n";
    auto x = run_source_test(src, expected, false);
    vm_cleanup(&test_vm);
    return x;
}

inline TestOutput test_strong_types_i() {
    std::string src = """"
            "z : i64 = 67.2 + 33.7\n"
            "x : i32 = 67.2 + 33.7\n"
            "y : i16 = 67.2 + 33.7\n"
            "print(z)\n"
            "print(x)\n"
            "print(y)\n";
    std::string expected = """"
            "100\n100\n100\n";
    return run_source_test(src, expected);
}

inline TestOutput test_type_promototion_bool() {
    std::string src = """"
    "x: u8[] = b\"\\xFE\"\n"
    "print(x + 2)\n";
    std::string expected = """"
        "[256]\n"; // As it is an array, it is promoted to num array :')
    return run_source_test(src, expected);
}

inline TestOutput test_typed_struct() {
    std::string src = """"
    "struct A {\n"
    "a : i16\n"
    "b : i32\n"
    "}\n"
    "x : A = {a=88.2, b=11.33}\n"
    "print(f\"{x.a},{x.b}\")\n";
    std::string expected = """"
        "88,11\n"; // As it is an array, it is promoted to num array :')
    return run_source_test(src, expected);
}

inline TestOutput test_thread() {
    std::string src = 
    "bus_set(\"input\", 100)\n"
    "fn foo_1() {\n"
    "   input: i32 = bus_get(\"input\")\n"
    "   bus_set(\"result\", input + 42)\n"
    "}\n"
    "worker_id: i32 = create_worker(\"foo_1\")\n"
    "if (worker_id < 0) {print(-1)}\n"
    "running: i32 = 1\n forever { if (running != 1) { break } \n  status: i32 = check_worker(worker_id) \n"
    "if (status == 1) { running = 0} }\n"
    "dock_worker(worker_id)\n"
    "print(bus_get(\"result\"))";
    std::string expected = 
        "142\n";
    return run_source_test(src, expected);
}

inline TestOutput test_bus() {
    std::string src = 
    "fn foo_1() {\n"
    "   bus_set(\"test\", 42)\n"
    "}\n"
    "worker_id: i32 = create_worker(\"foo_1\")\n"
    "if (worker_id < 0) {print(-1)}\n"
    "running: i32 = 1\n forever { if (running != 1) { break } \n  status: i32 = check_worker(worker_id) \n"
    "if (status == 1) { running = 0} }\n"
    "dock_worker(worker_id)\n"
    "t: i32 = bus_get(\"test\")\n"
    "print(t)";
    std::string expected = 
        "42\n"; 
    return run_source_test(src, expected);
}

// Region tests removed because GC supersedes regions

inline TestOutput test_nested_for_loop() {

    std::string src = """"
    "for (x in 0...2) {\n"
    "for (y in 0...2) {\n"
        "print(f\"{x}, {y}\")\n"
    "}"
    "}\n";
    std::string expected = """"
    "0, 0\n"
    "0, 1\n"
    "0, 2\n"
    "1, 0\n"
    "1, 1\n"
    "1, 2\n"
    "2, 0\n"
    "2, 1\n"
    "2, 2\n";

    return run_source_test(src, expected);
}

inline TestOutput test_type_chaining() {

    std::string src = """"
    "struct Vec3 {"
    "x: i32\n"
    "y: i32\n"
    "z: i32\n"
    "}\n"
    "struct Foo {\n"
    "c : Vec3\n"
    "}\n"
    "t : Foo = {}\n"
    "t.c = {x=255, y=0, z=0}\n"
    "print(t.c.x)\n"
    "t.c.y = 99\n"
    "print(t.c.y)\n";

    std::string expected = """"
    "255\n99\n";
    return run_source_test(src, expected);
}

inline TestOutput test_nested_scope_conditional_return() {

    std::string src = """"
    "fn bar(x) {\n"
    "if (x > 5) {\n"
        "ret 0...2\n"
    "}ret 1\n"
    "}\n"
    "print(bar(10))";

    std::string expected = """"
    "[0, 1, 2]\n";

    return run_source_test(src, expected);
}

inline TestOutput test_print_interp_len() {

    std::string src = """"
    "x: string = \"hi\"\n"
    "print(f\"123456789123456789123456789123456789123456789123456789123456789123456789123456789123456789{x}\")";

    std::string expected = """"
    "123456789123456789123456789123456789123456789123456789123456789123456789123456789123456789hi\n";

    return run_source_test(src, expected);
}

inline TestOutput test_forever_stack_leak() {
    std::string src =
    "i: i32 = 0\n"
    "forever {\n"
    "    // 1. Define a local variable (allocated on stack)\n"
    "    x: i32 = 10\n"
    "    \n"
    "    // 2. Define a local array (allocated on heap + ref on stack)\n"
    "    y: i32[] = [1, 2]\n"
    "    \n"
    "    // 3. Loop causing inner scope allocations\n"
    "    for (z in y) {\n"
    "        a: i32 = z + 1\n"
    "    }\n"
    "    \n"
    "    // 4. Loop Condition\n"
    "    i = i + 1\n"
    "    if (i > 1000) { break }\n"
    "}\n"
    "print(i)";

    // Reset VM
    vm_init(&test_vm);
    compiler_reset();
    MyloConfig.print_to_memory = true;

    parse(&test_vm, const_cast<char *>(src.c_str()));
    run_vm(&test_vm, false);

    MyloConfig.print_to_memory = false;

    TestOutput output;

    // VALIDATION:
    // If sp (Stack Pointer) is not -1, items were left on the stack.
    if (test_vm.sp != -1) {
        output.result = false;
        output.result_string = "Stack Leak Detected! SP is " + std::to_string(test_vm.sp) + " (Expected -1)";
    } else {
        output.result = true;
    }

    vm_cleanup(&test_vm);
    return output;
}

inline TestOutput test_conditional_scoped_var_fn() {

    std::string src = """"
    "struct Dummy {\n"
    "    val: i32\n"
    "}\n"

    "fn test_if_scope() {\n"
    "    trigger: i32 = 0\n"

        // The compiler will assign 'inner_var' to stack offset 1
    "    if (trigger == 1) {\n"
    "        inner_var: i32 = 99\n"
    "        print(inner_var)\n"
    "    }\n"

        // The compiler will assign 'obj' to stack offset 2.
        // However, because the 'if' condition was false, 'inner_var' was never
        // pushed to the physical VM stack. 'obj' is actually sitting at offset 1!
        "obj: Dummy = {val: 42}\n"

        // The VM attempts to read offset 2, finds uninitialized memory (0.0),
        // and throws a "Type Mismatch" when trying to access '.val'
        "print(obj.val)\n"
    "}\n"
    "test_if_scope()";
    std::string expected = """"
    "42\n";

    return run_source_test(src, expected);
}

inline TestOutput test_conditional_scoped_var_forever() {

    std::string src = """"
    "struct Dummy {\n"
    "    val: i32\n"
    "}\n"

    "forever {\n"
    "    trigger: i32 = 0\n"

        // The compiler will assign 'inner_var' to stack offset 1
    "    if (trigger == 1) {\n"
    "        inner_var: i32 = 99\n"
    "        print(inner_var)\n"
    "    }\n"

        // The compiler will assign 'obj' to stack offset 2.
        // However, because the 'if' condition was false, 'inner_var' was never
        // pushed to the physical VM stack. 'obj' is actually sitting at offset 1!
        "obj: Dummy = {val: 42}\n"

        // The VM attempts to read offset 2, finds uninitialized memory (0.0),
        // and throws a "Type Mismatch" when trying to access '.val'
        "print(obj.val)\n"
        "break\n"
    "}\n";
    std::string expected = """"
    "42\n";

    return run_source_test(src, expected);
}

inline TestOutput test_conditional_scoped_var_for() {

    std::string src = """"
    "struct Dummy {\n"
    "    val: i32\n"
    "}\n"

    "for (x in 0...1) {\n"
    "    trigger: i32 = 0\n"

        // The compiler will assign 'inner_var' to stack offset 1
    "    if (trigger == 1) {\n"
    "        inner_var: i32 = 99\n"
    "        print(inner_var)\n"
    "    }\n"

        // The compiler will assign 'obj' to stack offset 2.
        // However, because the 'if' condition was false, 'inner_var' was never
        // pushed to the physical VM stack. 'obj' is actually sitting at offset 1!
        "obj: Dummy = {val: 42}\n"

        // The VM attempts to read offset 2, finds uninitialized memory (0.0),
        // and throws a "Type Mismatch" when trying to access '.val'
        "print(obj.val)\n"
        "break\n"
    "}\n";
    std::string expected = """"
    "42\n";

    return run_source_test(src, expected);
}

inline TestOutput test_enum_string_repl() {

    std::string src = """"
    "enum GOO {"
    "poo,"
    "too,"
    "}"
    "print(GOO::poo)"
    "print(f\">{GOO::too}\")\n";
    std::string expected = """"
    "poo\n>too\n";

    return run_source_test(src, expected);
}

inline TestOutput test_type_infer() {

    std::string src = """"
    "enum GOO {\n"
    "poo,\n"
    "too,\n"
    "}\n"
    "print(type(GOO::poo))\n"
    "x: string = \"hi\"\n"
    "y: i32 = 99\n"
    "print(type(x))\n"
    "print(type(y))\n";
    std::string expected = """"
    "GOO\nstring\ni32\n";

    return run_source_test(src, expected);
}

inline TestOutput test_enum_iter() {
    std::string src = """"
    "enum GOO {\n"
    "poo,\n"
    "too,\n"
    "}\n"
    "enum FOO {\n"
    "zoo,\n"
    "boo,\n"
    "}\n"
    "for (x in GOO) { print(x)}\n"
    "for (x in FOO) { print(x)}\n";

    std::string expected = """"
    "poo\ntoo\nzoo\nboo\n";

    return run_source_test(src, expected);
}

inline TestOutput test_oo() {
    std::string src = 
    "struct Point {\n"
    "    x: i32\n"
    "    y: i32\n"
    "    fn get_x(self) {\n"
    "        ret self.x\n"
    "    }\n"
    "    fn distance(self, other: Point) {\n"
    "        ret self.x + self.y + other.x + other.y\n"
    "    }\n"
    "}\n"
    "p1 : Point = { x=1, y=2 }\n"
    "p2 : Point = { x=3, y=4 }\n"
    "print(p1.get_x())\n"
    "print(p1.distance(p2))\n";
    std::string expected = """"
        "1\n"
        "10\n";  
    return run_source_test(src, expected);
}


inline TestOutput test_out_of_scope_error() {
    return run_error_test("{x: u8 = 5} print(x)\n");
}

inline TestOutput test_unannotated_declaration_error() {
    return run_error_test("x = 8\n");
}

inline TestOutput test_same_scope_redecl_error() {
    return run_error_test("x: string = \"foo\"\nx: u32 = 4\n");
}

// A file ending inside a function body must report an error, not loop forever
// (the IDE parses half-typed buffers on every keystroke).
inline TestOutput test_unclosed_function_error() {
    return run_error_test("fn foo() {\n    print(\"hi\")\n");
}

inline TestOutput test_arena_scope_error() {
    return run_error_test("{[my_arena]\nx : u32 = 5\n}\nprint(x)\n");
}

inline TestOutput test_arena_execution() {
    std::string src =
    "{[my_arena]\n"
    "    x: u32 = 5\n"
    "    arr: u32[] = [1, 2, 3]\n"
    "    print(x)\n"
    "    print(arr[1])\n"
    "}\n"
    "print(\"arena done\")\n";
    std::string expected = "5\n2\narena done\n";
    return run_source_test(src, expected);
}

inline TestOutput test_all_strict_types() {
    std::string src =
    "a: u8 = 255\n"
    "b: u16 = 65535\n"
    "c: u32 = 4294967295\n"
    "d: u64 = 1000\n"
    "e: i8 = -128\n"
    "f: i16 = -32768\n"
    "g: i32 = -2147483648\n"
    "h: i64 = 5000\n"
    "i: f16 = 1.5\n"
    "j: f32 = 2.5\n"
    "k: f64 = 3.5\n"
    "s: string = \"strict\"\n"
    "print(a)\n"
    "print(e)\n"
    "print(k)\n"
    "print(s)\n";
    std::string expected = "255\n-128\n3.5\nstrict\n";
    return run_source_test(src, expected);
}

inline TestOutput test_num_type_removed_error() {
    return run_error_test("x: num = 5\n");
}

inline TestOutput test_bracketed_range_array() {
    std::string src =
    "a: i32[] = [0...5]\n"
    "print(a)\n"
    "b: array = [0...3]\n"
    "print(b)\n"
    "print([1...4])\n"
    "c: i32[] = [10, 20]\n"
    "c = [0...2]\n"
    "print(c)\n";
    std::string expected =
    "[0, 1, 2, 3, 4, 5]\n"
    "[0, 1, 2, 3]\n"
    "[1, 2, 3, 4]\n"
    "[0, 1, 2]\n";
    return run_source_test(src, expected);
}

inline TestOutput test_cfn_dynamic_resolution() {
    std::string src =
    "cfn atoi(x: str) -> f32\n"
    "print(f\"{atoi(\"42\")}\")\n";
    std::string expected = "42\n";
    return run_source_test(src, expected);
}

inline TestOutput test_region_block_execution() {
    std::string src =
    "x: i64 = 999\n"
    "region myregion {\n"
    "    v: i32 = 777\n"
    "    arr: i32[] = [10, 20, 30]\n"
    "    print(v)\n"
    "    print(arr[1])\n"
    "}\n"
    "print(x)\n";
    std::string expected = "777\n20\n999\n";
    return run_source_test(src, expected);
}

inline TestOutput test_anonymous_region_execution() {
    std::string src =
    "region {\n"
    "    arr: i32[] = [1, 2, 3]\n"
    "    print(arr[0])\n"
    "    print(arr[2])\n"
    "}\n"
    "print(\"done\")\n";
    std::string expected = "1\n3\ndone\n";
    return run_source_test(src, expected);
}

inline TestOutput test_nested_region_execution() {
    std::string src =
    "region outer {\n"
    "    a: i32 = 100\n"
    "    region inner {\n"
    "        b: i32 = 200\n"
    "        print(a + b)\n"
    "    }\n"
    "    print(a)\n"
    "}\n";
    std::string expected = "300\n100\n";
    return run_source_test(src, expected);
}

inline TestOutput test_region_scope_error() {
    return run_error_test("region myreg {\n    v: i32 = 42\n}\nprint(v)\n");
}

inline TestOutput test_region_inside_function() {
    std::string src =
    "fn test_func() -> i32 {\n"
    "    region temp_reg {\n"
    "        v: i32 = 123\n"
    "        ret v * 2\n"
    "    }\n"
    "}\n"
    "print(test_func())\n";
    std::string expected = "246\n";
    return run_source_test(src, expected);
}

inline TestOutput test_named_region_declaration_and_clear() {
    std::string src =
    "region foo\n"
    "foo::x : i32 = 6555\n"
    "print(foo::x)\n"
    "clear foo\n";
    std::string expected = "6555\n";
    return run_source_test(src, expected);
}

inline TestOutput test_named_region_array_allocation() {
    std::string src =
    "region foo\n"
    "foo::arr : i32[] = [10, 20, 30]\n"
    "print(foo::arr[0])\n"
    "print(foo::arr[1])\n"
    "clear(foo)\n";
    std::string expected = "10\n20\n";
    return run_source_test(src, expected);
}

inline TestOutput test_named_region_access_after_clear_error() {
    return run_error_test("region foo\nfoo::x : i32 = 6555\nclear foo\nprint(foo::x)\n");
}

inline TestOutput test_named_region_across_functions() {
    std::string src =
    "region foo\n"
    "fn populate() {\n"
    "    foo::data : i32[] = [42, 84]\n"
    "}\n"
    "fn print_data() {\n"
    "    print(foo::data[0])\n"
    "    print(foo::data[1])\n"
    "}\n"
    "populate()\n"
    "print_data()\n"
    "clear foo\n";
    std::string expected = "42\n84\n";
    return run_source_test(src, expected);
}

inline TestOutput test_struct_method_statement() {
    std::string src =
    "struct Counter {\n"
    "    val: i32\n"
    "    fn increment(self) {\n"
    "        self.val = self.val + 1\n"
    "    }\n"
    "}\n"
    "c: Counter = {val=10}\n"
    "c.increment()\n"
    "print(c.val)\n";
    std::string expected = "11\n";
    return run_source_test(src, expected);
}

inline TestOutput test_standalone_bundle_cfn() {
    compiler_reset();
    VM compile_vm = {0};
    vm_init(&compile_vm);

    std::string src =
        "cfn atoi(x: str) -> f32\n"
        "val: f32 = atoi(\"42\")\n"
        "print(val)\n";

    parse(&compile_vm, const_cast<char*>(src.c_str()));

    // Create a dummy host file
    const char* dummy_host = "test_dummy_host.bin";
    FILE* f_host = fopen(dummy_host, "wb");
    if (!f_host) {
        vm_cleanup(&compile_vm);
        return {false, "Failed to create dummy host file"};
    }
    const char dummy_data[] = "MYLO_TEST_DUMMY_HOST";
    fwrite(dummy_data, 1, sizeof(dummy_data), f_host);
    fclose(f_host);

    const char* bundle_out = "test_bundle.bin";
    create_standalone_executable(&compile_vm, bundle_out, dummy_host);

    // Now test load_self_contained into a fresh VM instance
    VM bundle_vm = {0};
    vm_init(&bundle_vm);

    bool loaded = load_self_contained(&bundle_vm, bundle_out);
    if (!loaded) {
        remove(dummy_host);
        remove(bundle_out);
        vm_cleanup(&compile_vm);
        vm_cleanup(&bundle_vm);
        return {false, "load_self_contained failed to parse bundle"};
    }

    MyloConfig.print_to_memory = true;
    run_vm(&bundle_vm, false);
    MyloConfig.print_to_memory = false;

    TestOutput out;
    std::string expected = "42\n";
    if (strcmp(bundle_vm.output_char_buffer, expected.c_str()) == 0) {
        out.result = true;
    } else {
        out.result = false;
        out.result_string = "Expected '" + expected + "', got '" + std::string(bundle_vm.output_char_buffer) + "'";
    }

    remove(dummy_host);
    remove(bundle_out);
    vm_cleanup(&compile_vm);
    vm_cleanup(&bundle_vm);
    return out;
}

inline TestOutput test_array_element_maths() {
    std::string src = """"
        "arr: i32[] = [0...10]\n"
        "print(arr/2.)";
    std::string expected = """"
        "[0, 0.5, 1, 1.5, 2, 2.5, 3, 3.5, 4, 4.5, 5]\n";
    return run_source_test(src, expected);
}

inline TestOutput test_array_element_boolean() {
    std::string src = """"
        "arr: i32[] = [0...5]\n"
        "print(arr > 2)";
    std::string expected = """"
        "[false, false, false, true, true, true]\n";
    return run_source_test(src, expected);
}

inline TestOutput test_array_element_branch() {
    std::string src = """"
        "arr: i32[] = [0...5]\n"
        "if (arr) { print(arr[0]) }";
    std::string expected = """"
        "0\n";
    return run_source_test(src, expected);
}

inline TestOutput test_array_element_branch_if_any_all() {
    std::string src = """"
        "arr: i32[] = [0, 0, 0, 0, 1]\n"
        "if (any(arr)) { print(true) }\n"
        "if (all(arr)) { print(true) }\n";
    std::string expected = """"
        "1\n";
    return run_source_test(src, expected);
}

inline TestOutput test_string_loop() {
    std::string loops =
        "for (c in \"abc\") { print(c) }\n"
        "for (i, c in \"hi\") { print(f\"{i}{c}\") }\n"
        "for (c in \"\") { print(\"never\") }\n"
        "for (c in \"xyz\") { if (c == \"y\") { continue } print(c) }\n";
    return all_of({
        run_source_test(loops, "a\nb\nc\n0h\n1i\nx\nz\n"),
        run_source_test("fn f(s: string) {\n" + loops + "}\nf(\"\")\n", "a\nb\nc\n0h\n1i\nx\nz\n"),
    });
}

inline TestOutput test_loop_over_wrong_type() {
    return all_of({
        run_runtime_error_test("for (i in 5) { }", "Can't loop over this"),
        run_runtime_error_test("struct P { x: i32 }\np: P = {x=1}\nfor (i in p) { }", "Can't loop over this"),
    });
}

inline TestOutput test_compound_assignment() {
    std::string ops = "n += 5\nprint(n)\nn -= 2\nprint(n)\nn *= 3 + 1\nprint(n)\nn /= 5\nprint(n)\n"
                      "n %= 2\nprint(n)\nn++\nprint(n)\nn--\nn--\nprint(n)\n";
    std::string results = "6\n4\n16\n3\n1\n2\n0\n"; // 16 / 5 is stored in an i32 as 3.
    return all_of({
        run_source_test("n: i32 = 1\n" + ops, results),
        run_source_test("fn f(n: i32) {\n" + ops + "}\nf(1)\n", results),
        run_source_test("n: i32 = 1\nfn f() {\n" + ops + "}\nf()\n", results),
        run_source_test("mod M { n: i32 = 1\nfn f() { n += 2 } }\nM::f()\nM::n *= 5\nprint(M::n)\n", "15\n"),
        run_source_test("s: string = \"a\"\ns += \"b\"\ns += 1\nprint(s)\n", "ab1\n"),
        run_source_test("a: f64[] = [1]\na += [2]\nprint(a)\na *= 10\nprint(a)\n", "[1, 2]\n[10, 20]\n"),
        run_source_test("region r\nr::a: i32[] = [1]\nr::a += [2]\nprint(r::a)\nclear r\n", "[1, 2]\n"),
    });
}

inline TestOutput test_compound_assignment_targets() {
    return all_of({
        // Array items: typed, untyped and bytes.
        run_source_test("a: i32[] = [1, 2, 3]\na[0] += 5\na[1]++\na[2] -= 10\nprint(a)\n", "[6, 3, -7]\n"),
        run_source_test("a: array = [1, \"x\"]\na[0]--\na[1] += \"y\"\nprint(a)\n", "[0, \"xy\"]\n"),
        run_source_test("b: u8[] = [250]\nb[0] += 1\nprint(b[0])\n", "251\n"),
        run_source_test("g: array = [[1, 2], [3, 4]]\ng[1][0] *= 7\nprint(g)\n", "[[1, 2], [21, 4]]\n"),
        run_source_test("m: map = {\"a\" = 1}\nm[\"a\"] += 2\nm[\"a\"]++\nprint(m)\n", "{a: 4}\n"),
        // Fields, which keep their type, and chains of them.
        run_source_test("struct In { n: i32 }\nstruct Out { part: In, all: i32[]\n fn up(self) { self.part.n++ } }\n"
                        "o: Out = {part={n=7}, all=[1, 2]}\no.up()\no.part.n /= 3\no.all[1] += 5\n"
                        "print(o.part.n)\nprint(o.all)\n", "2\n[1, 7]\n"),
        // The target runs once.
        run_source_test("calls: i32 = 0\nfn at() { calls++ ret 0 }\na: i32[] = [5]\n"
                        "a[at()] += 1\na[at()]++\nprint(a)\nprint(calls)\n", "[7]\n2\n"),
    });
}

inline TestOutput test_compound_assignment_errors() {
    std::string misplaced = "goes after a variable, item or field";
    std::vector<TestOutput> results = {
        run_compile_error_test("n += 1\n", "'n' is not declared"),
        run_compile_error_test("s: string = \"a\"\ns++\n", "'++' needs a number"),
        run_runtime_error_test("n: i32 = 1\nn += \"a\"\n", "Expected Number"),
        run_runtime_error_test("s: string = \"a\"\ns -= \"b\"\n", "Invalid types for math"),
        run_runtime_error_test("a: i32[] = [1]\na[1] += 1\n", "Index OOB"),
        run_runtime_error_test("m: map = {}\nm[\"new\"] -= 1\n", "Invalid types for math"),
    };
    for (const char* line : {"++n", "--n", "a[0:1] += 1", "f() += 1", "x: i32 += 1", "x: i32 = n++", "x: i32 = n--",
                             "print(f\"{n++}\")", "print(f\"{n--}\")", "x: i32 = n\n--x", "n++ ++", "5 += 1"}) {
        results.push_back(run_compile_error_test(
            "n: i32 = 1\na: i32[] = [1, 2]\nfn f() { ret 1 }\n" + std::string(line) + "\nprint(n)\n", misplaced));
    }
    return all_of(results);
}

inline TestOutput test_minus_minus_expression() {
    return run_source_test("n: i32 = 5\nprint(n--1)\nprint(n - -n)\nprint(5 --n)\nprint(--n)\nprint(1---n)\n", "6\n10\n10\n5\n-4\n");
}

inline TestOutput test_block_comments() {
    return all_of({
        run_source_test("/* a\n n += 1 -- \"it's\" */ print(1) /**/ print(2 /* two */)\n", "1\n2\n"),
        run_compile_error_test("print(1)\n/* never\nclosed", "no closing */"),
    });
}

inline TestOutput test_copy() {
    return all_of({
        run_source_test("a: i32[] = [1, 2, 3]\nb: i32[] = copy(a)\nb[0] = 9\nprint(a)\nprint(b)\nprint(type(b))\n", "[1, 2, 3]\n[9, 2, 3]\ni32[]\n"),
        run_source_test("a: u8[] = b\"abcdefghi\"\nb: u8[] = copy(a)\nb[8] = 65\nprint(a)\nprint(b)\n", "b\"abcdefghi\"\nb\"abcdefghA\"\n"),
        run_source_test("a: array = [1, \"x\"]\nb: array = copy(a)\nb[1] = 2\nprint(a)\nprint(b)\n", "[1, \"x\"]\n[1, 2]\n"),
        run_source_test("a: map = {\"x\" = 1}\nb: map = copy(a)\nb[\"x\"] = 2\nfor (i in 1...20) { b[f\"{i}\"] = i }\n"
                        "print(a)\nprint(len(b))\nprint(b[\"20\"])\n", "{x: 1}\n21\n20\n"),
        run_source_test("struct P { x: i32, name: string }\na: P = {x=1, name=\"p\"}\nb: P = copy(a)\nb.x = 2\n"
                        "print(a.x)\nprint(b.x)\nprint(b.name)\n", "1\n2\np\n"),
        run_source_test("print(copy(5))\nprint(copy(\"s\"))\nprint(copy([]))\nprint(copy({}))\n", "5\ns\n[]\n{}\n"),
    });
}

inline TestOutput test_copy_is_deep() {
    return all_of({
        run_source_test("struct P { at: i32[], m: map }\na: P[] = [{at=[1], m={\"k\" = [2]}}]\nb: P[] = copy(a)\n"
                        "b[0].at[0] = 7\nin_b: map = b[0].m\nlist: array = in_b[\"k\"]\nlist[0] = 8\n"
                        "print(a[0].at)\nprint(a[0].m)\nprint(b[0].at)\nprint(b[0].m)\n", "[1]\n{k: [2]}\n[7]\n{k: [8]}\n"),
        // One row used twice is still one row in the copy, and not the original's.
        run_source_test("row: i32[] = [0]\na: array = [row, row]\nb: array = copy(a)\nb[0][0] = 5\nprint(a)\nprint(b)\n", "[[0], [0]]\n[[5], [5]]\n"),
        // A loop, and a chain too long to recurse along.
        run_source_test("a: array = [1, 2]\na[0] = a\nb: array = copy(a)\nb[1] = 3\nc: array = b[0]\nprint(c[1])\nprint(a[1])\n", "3\n2\n"),
        run_source_test("a: array = [0]\nfor (i in 1...200000) { a = [a] }\nb: array = copy(a)\nprint(len(b))\n", "1\n"),
        // Copying out of a region keeps it. Enough copies make the arena move.
        run_source_test("kept: array = []\nregion r\nr::a: array = [[1, 2]]\nkept = copy(r::a)\nclear r\nprint(kept)\n", "[[1, 2]]\n"),
        run_source_test("a: array = [list(100000), {\"k\" = 1}]\nfor (i in 1...30) { a = copy(a) }\nprint(len(a[0]))\nprint(a[1])\n", "100000\n{k: 1}\n"),
    });
}

inline TestOutput test_short_circuit() {
    std::string f = "fn t(n) { print(f\"t{n}\") ret 5 }\nfn f(n) { print(f\"f{n}\") ret 0 }\n";
    return all_of({
        // Only what's needed runs, and the result is 1 or 0.
        run_source_test(f + "print(f(1) && t(2))\nprint(t(1) && t(2))\nprint(t(1) || f(2))\nprint(f(1) || t(2))\nprint(f(1) || f(2))\n",
                        "f1\n0\nt1\nt2\n1\nt1\n1\nf1\nt2\n1\nf1\nf2\n0\n"),
        run_source_test(f + "print(t(1) && f(2) && t(3))\nprint(f(1) || t(2) || t(3))\nprint(f(1) && t(2) || t(3) && t(4))\n",
                        "t1\nf2\n0\nf1\nt2\n1\nf1\nt3\nt4\n1\n"),
        run_source_test("fn g(n: i32[], i: i32) {\nif (i < len(n) && n[i] > 0) { ret \"yes\" }\nret i >= len(n) || n[i] == 0 ? \"no\" else \"minus\" }\n"
                        "print(g([1, -1], 0))\nprint(g([1, -1], 1))\nprint(g([1, -1], 2))\n", "yes\nminus\nno\n"),
        run_source_test("i: i32 = 0\nn: i32[] = [1, 1, 1]\nfor (i < len(n) && n[i] == 1) { i++ }\nprint(i)\n", "3\n"),
        run_source_test("a: i32[] = [1 && 2, 0 || 0, 3 > 2 && 2 > 1]\nprint(a)\n", "[1, 0, 1]\n"),
    });
}

inline TestOutput test_add_remove_typed() {
    std::vector<TestOutput> results;
    for (const char* type : {"i8", "i16", "i32", "i64", "u16", "u32", "u64", "f32", "f64"}) {
        std::string t = type;
        // Long enough to need another slot, and add() leaves the original alone.
        results.push_back(run_source_test(
            "a: " + t + "[] = [1, 2, 3, 4, 5, 6, 7, 8]\nb: " + t + "[] = add(a, 2, 99)\nprint(b)\n"
            "print(add(a, 100, 9))\nprint(add(a, -1, 9))\nprint(a)\n"
            // remove() changes the array it's given, and returns it.
            "remove(a, 0)\na = remove(a, -1)\nremove(a, 50)\nprint(a)\nprint(len(a))\nprint(a + b == a)\n",
            "[1, 2, 99, 3, 4, 5, 6, 7, 8]\n[1, 2, 3, 4, 5, 6, 7, 8, 9]\n[1, 2, 3, 4, 5, 6, 7, 9, 8]\n[1, 2, 3, 4, 5, 6, 7, 8]\n"
            "[2, 3, 4, 5, 6, 7]\n6\n0\n"));
    }
    results.push_back(run_source_test("b: u8[] = add(b\"ac\", 1, 98)\nprint(b)\nremove(b, 0)\nprint(b)\n", "b\"abc\"\nb\"bc\"\n"));
    results.push_back(run_source_test("b: bool[] = [true, false]\nb = add(b, 0, false)\nremove(b, 1)\nprint(b)\n", "[false, false]\n"));
    results.push_back(run_source_test("a: i32[] = []\na = add(a, 0, 1)\nremove(a, 0)\nremove(a, 0)\nprint(a)\n", "[]\n"));
    results.push_back(run_source_test("a: array = [1, \"x\", 3]\nremove(a, 0)\na = add(a, 1, \"y\")\nprint(a)\n", "[\"x\", \"y\", 3]\n"));
    return all_of(results);
}

inline TestOutput test_add_remove_errors() {
    return all_of({
        run_runtime_error_test("a: i32[] = [1]\na = add(a, 0, \"x\")\n", "only holds numbers"),
        run_runtime_error_test("m: map = {}\nadd(m, 0, 1)\n", "add() expects an array"),
        run_runtime_error_test("add(5, 0, 1)\n", "add() expects an array"),
        run_runtime_error_test("remove(5, 0)\n", "remove() expects an array or a map"),
        run_runtime_error_test("struct P { x: i32 }\np: P = {x=1}\nremove(p, 0)\n", "remove() expects an array or a map"),
    });
}

inline TestOutput test_write_past_end() {
    std::vector<TestOutput> results = {
        run_source_test("a: i32[] = [1, 2]\na[1] = 5\na[-2] = 4\nprint(a)\n", "[4, 5]\n"),
        run_source_test("a: array = [1, 2]\na[-1] = \"x\"\na[-1] += \"y\"\nprint(a)\n", "[1, \"xy\"]\n"),
        run_source_test("m: map = {}\nfor (i in 1...40) { m[f\"{i}\"] = i }\nprint(len(m))\nprint(m[\"40\"])\n", "40\n40\n"),
        run_runtime_error_test("a: i32[] = [1]\na[0] = \"x\"\n", "Expected Number"),
        run_runtime_error_test("s: string = \"abc\"\ns[0] = \"x\"\n", "Can't set an item of this"),
        run_runtime_error_test("n: i32 = 5\nn[0] = 1\n", "Can't set an item of this"),
        run_runtime_error_test("n: i32 = 5\nprint(n[0])\n", "Can't get an item of this"),
    };
    for (const char* array : {"[1, 2]", "[]", "b\"ab\""}) {
        for (const char* type : {"array", "i32[]", "u8[]", "f64[]"}) {
            for (const char* index : {"2", "5", "-3", "1000000000"}) {
                if (array[0] == 'b' && type[0] != 'u') continue;
                results.push_back(run_runtime_error_test(
                    std::string("a: ") + type + " = " + array + "\na[" + index + "] = 9\n", "Index OOB"));
            }
        }
    }
    return all_of(results);
}

inline TestOutput test_argument_count() {
    std::string code = "fn none() { ret 0 }\nfn one(a) { ret a }\nfn two(a: i32, b: i32) { ret a + b }\n"
                       "mod M { fn inner(a) { ret a } }\ncfn atoi(text: str) -> i32\n"
                       "struct P {\n x: i32\n fn get(self) { ret self.x }\n fn plus(self, n) { ret self.x + n }\n fn bad() { ret 1 } }\n"
                       "p: P = {x=1}\n";
    std::vector<TestOutput> results = {
        run_source_test(code + "none()\nprint(one(two(1, 2)) + M::inner(4))\nprint(p.plus(p.get()) + atoi(\"5\"))\n"
                        "fn down(n) { if (n == 0) { ret 0 } ret down(n - 1) }\nprint(down(3))\n", "7\n7\n0\n"),
        run_compile_error_test(code + "p.bad()\n", "needs 'self'"),
        // The error is on the line of the call.
        run_compile_error_test("fn one(a) { ret a }\none()\n\nprint(1)\n", "[Line 2] Error: 'one' takes 1 argument, not 0"),
    };
    std::pair<const char*, const char*> wrong[] = {
        {"none(1)", "'none' takes 0 arguments, not 1"},
        {"one()", "'one' takes 1 argument, not 0"},
        {"one(1, 2)", "'one' takes 1 argument, not 2"},
        {"two(1)", "'two' takes 2 arguments, not 1"},
        {"M::inner()", "takes 1 argument, not 0"},
        {"p.get(1)", "'get' takes 0 arguments, not 1"},
        {"p.plus()", "'plus' takes 1 argument, not 0"},
        {"p.plus(1, 2)", "'plus' takes 1 argument, not 2"},
        {"len()", "'len' takes 1 argument, not 0"},
        {"len([], 1)", "'len' takes 1 argument, not 2"},
        {"atoi()", "'atoi' takes 1 argument, not 0"},
        {"atoi(\"1\", 2)", "'atoi' takes 1 argument, not 2"},
    };
    for (auto &w : wrong) {
        results.push_back(run_compile_error_test(code + w.first + "\n", w.second));
        results.push_back(run_compile_error_test(code + "print(" + w.first + ")\n", w.second));
    }
    results.push_back(run_compile_error_test("fn down(n) { ret down() }\n", "'down' takes 1 argument, not 0"));
    return all_of(results);
}

inline void test_generate_list() {
    ADD_TEST("Test Test", test_test);
    ADD_TEST("Test Print", test_hello_world);
    ADD_TEST("Test Simple Math", test_math_simple);
    ADD_TEST("Test Logic", test_logic);
    ADD_TEST("Test Change Types", test_change_types);
    ADD_TEST("Test Fib(10)", test_fib);
    ADD_TEST("Test If Statements", test_ifs);
    ADD_TEST("Test Elseif Statements", test_elif);
    ADD_TEST("Test Ternary Operation", test_ternary);
    ADD_TEST("Test Literal Loop", test_literal_loop);
    ADD_TEST("Test Variable Loop", test_variable_loop);
    ADD_TEST("Test While For Loop", test_while_for);
    ADD_TEST("Test Struct", test_struct);
    ADD_TEST("Test Type Struct", test_typed_struct);
    ADD_TEST("Test String Interpolation", test_string_interp);
    ADD_TEST("Test String Concat", test_string_concat);
    ADD_TEST("Test Scope", test_scope);
    ADD_TEST("Test Variable Access", test_var_access);
    ADD_TEST("Test Reverse Loop", test_literal_reverse);
    ADD_TEST("Test Arrays", test_arrays);
    ADD_TEST("Test Namespace", test_namespace);
    ADD_TEST("Test List Array", test_list_array);
    ADD_TEST("Test List Concatenation", test_list_concat);
    ADD_TEST("Test Typed List Concatenation", test_typed_list_concat);
    ADD_TEST("Test Elementwise Array Math", test_elementwise_math);
    ADD_TEST("Test Array Math While Growing", test_array_math_while_growing);
    ADD_TEST("Test List Slicing", test_list_slices);
    ADD_TEST("Test Func. Iter. Passing", test_func_iterator_passing);
    ADD_TEST("Test For Loop Break", test_for_break);
    ADD_TEST("Test For Var Loop Break", test_for_var_break);
    ADD_TEST("Test For Loop Continue", test_for_continue);
    ADD_TEST("Test For File IO (str)", test_file_str_io);
    ADD_TEST("Test For File IO (bin)", test_file_bin_io);
    ADD_TEST("Test for len(array)", test_len);
    ADD_TEST("Test for contains(array)", test_contains);
    ADD_TEST("Test for Enums", test_enums);
    ADD_TEST("Test for Module Path & Import", test_module_path_and_import);
    ADD_TEST("Test for Maps", test_maps);
    ADD_TEST("Test to_num", test_to_num);
    ADD_TEST("Test to_str", test_to_str);
    ADD_TEST("Test bool", test_bool);
    ADD_TEST("Test forever", test_forever);
    ADD_TEST("Test bytes (print)", test_bytes_print);
    ADD_TEST("Test bytes (hex)", test_bytes_hex_print);
    ADD_TEST("Test bytes (for)", test_byte_iterator);
    ADD_TEST("Test bytes (slice)", test_byte_slice_iterator);
    ADD_TEST("Test bytes (slice-assignment)", test_byte_slice_assignment);
    ADD_TEST("Test Array (slice-assignment)", test_array_slice_assignment);
    ADD_TEST("Test Array Str (slice-assignment)", test_arr_str_slice_assignment);
    ADD_TEST("Test List (list(10))", test_list_reserve);
    ADD_TEST("Test List (add())", test_list_add);
    ADD_TEST("Test List (remove())", test_list_remove);
    ADD_TEST("Test Map Iterator", test_map_iterator);
    ADD_TEST("Test Map Passing", test_map_passing);
    ADD_TEST("Test Map (remove())", test_map_remove);
    ADD_TEST("Test Vector (add())", test_vector_ops_add);
    ADD_TEST("Test Vector (mul())", test_vector_ops_mul);
    ADD_TEST("Test Vector(str) (add())", test_vector_str_add);
    ADD_TEST("Test Vector(byte) (add())", test_bytes_vector_add);
    ADD_TEST("Test Where str", test_where_str);
    ADD_TEST("Test Where list", test_where_list);
    ADD_TEST("Test Split str", test_split_str);
    ADD_TEST("Test print (list)", test_print_array);
    ADD_TEST("Test print (map)", test_print_map);
    ADD_TEST("Test range", test_range);
    ADD_TEST("Test range reverse", test_range_rev);
    ADD_TEST("Test range decimal", test_range_dec);
    ADD_TEST("Test for-list", test_for_list);
    ADD_TEST("Test for-list str", test_for_list_str);
    ADD_TEST("Test Math min", test_min);
    ADD_TEST("Test Math max", test_max);
    ADD_TEST("Test Math dist", test_dist);
    ADD_TEST("Test Math mix", test_mix);
    ADD_TEST("Test Min-Max Array", test_list_min_max);
    ADD_TEST("Test Strongly Types Arrays", test_strong_types_list);
    ADD_TEST("Test Loop Scoping", test_loop_scoping);
    ADD_TEST("Test Strong Types ints", test_strong_types_i);
    ADD_TEST("Test String Types Promotion byte -> num", test_type_promototion_bool);
    ADD_TEST("Test Vector(byte) (add())", test_vector_byte_add);
    ADD_TEST("Test Threading...", test_thread);
    ADD_TEST("Test Bus...", test_bus);
    ADD_TEST("Test Forever Stack Leak", test_forever_stack_leak);
    ADD_TEST("Test Nested Scope Conditional Return", test_nested_scope_conditional_return);
    ADD_TEST("Test Nested For Loop", test_nested_for_loop);
    ADD_TEST("Test Type Chaining", test_type_chaining);
    ADD_TEST("Test Conditional Scoping (func)", test_conditional_scoped_var_fn);
    ADD_TEST("Test Conditional Scoping (forever)", test_conditional_scoped_var_forever);
    ADD_TEST("Test Conditional Scoping (for)", test_conditional_scoped_var_for);
    ADD_TEST("Test String Interpolation * Long Print", test_print_interp_len);
    ADD_TEST("Test Enum String Representation", test_enum_string_repl);
    ADD_TEST("Test Enum Iteration", test_enum_iter);
    ADD_TEST("Test Type Inference (type())", test_type_infer);
    ADD_TEST("Test Object Orientation", test_oo);
    ADD_TEST("Test Out of Scope Error", test_out_of_scope_error);
    ADD_TEST("Test Unannotated Declaration Error", test_unannotated_declaration_error);
    ADD_TEST("Test Same Scope Redeclaration Error", test_same_scope_redecl_error);
    ADD_TEST("Test Unclosed Function Error", test_unclosed_function_error);
    ADD_TEST("Test Arena Scope Error", test_arena_scope_error);
    ADD_TEST("Test Arena Execution", test_arena_execution);
    ADD_TEST("Test All Strict Types", test_all_strict_types);
    ADD_TEST("Test Num Type Removed Error", test_num_type_removed_error);
    ADD_TEST("Test Bracketed Range Array", test_bracketed_range_array);
    ADD_TEST("Test CFN Dynamic Resolution", test_cfn_dynamic_resolution);
    ADD_TEST("Test Region Block Execution", test_region_block_execution);
    ADD_TEST("Test Anonymous Region Execution", test_anonymous_region_execution);
    ADD_TEST("Test Nested Region Execution", test_nested_region_execution);
    ADD_TEST("Test Region Scope Error", test_region_scope_error);
    ADD_TEST("Test Region Inside Function", test_region_inside_function);
    ADD_TEST("Test Named Region Decl and Clear", test_named_region_declaration_and_clear);
    ADD_TEST("Test Named Region Array Alloc", test_named_region_array_allocation);
    ADD_TEST("Test Named Region Access After Clear Error", test_named_region_access_after_clear_error);
    ADD_TEST("Test Named Region Across Functions", test_named_region_across_functions);
    ADD_TEST("Test Struct Method Statement", test_struct_method_statement);
    ADD_TEST("Test Filter i32", test_filter_i32);
    ADD_TEST("Test For-List i32", test_for_list_i32);
    ADD_TEST("Test Filter Struct Array", test_filter_struct_array);
    ADD_TEST("Test For-List Struct Array", test_for_list_struct_array);
    ADD_TEST("Test Filter f64", test_filter_f64);
    ADD_TEST("Test Param-Filter Both Orders", test_param_filter_both_orders);
    ADD_TEST("Test Standalone Bundle CFN", test_standalone_bundle_cfn);
    ADD_TEST("Test Array Maths", test_array_element_maths);
    ADD_TEST("Test Array Logical", test_array_element_boolean);
    ADD_TEST("Test Array Branch", test_array_element_branch);
    ADD_TEST("Test Array Any/All", test_array_element_branch_if_any_all);
    ADD_TEST("Test String Loop", test_string_loop);
    ADD_TEST("Test Loop Over Wrong Type", test_loop_over_wrong_type);
    ADD_TEST("Test Compound Assignment", test_compound_assignment);
    ADD_TEST("Test Compound Assignment Targets", test_compound_assignment_targets);
    ADD_TEST("Test Compound Assignment Errors", test_compound_assignment_errors);
    ADD_TEST("Test Minus Minus Expression", test_minus_minus_expression);
    ADD_TEST("Test Block Comments", test_block_comments);
    ADD_TEST("Test Copy", test_copy);
    ADD_TEST("Test Copy Is Deep", test_copy_is_deep);
    ADD_TEST("Test Short Circuit", test_short_circuit);
    ADD_TEST("Test Add And Remove Typed", test_add_remove_typed);
    ADD_TEST("Test Add And Remove Errors", test_add_remove_errors);
    ADD_TEST("Test Write Past End", test_write_past_end);
    ADD_TEST("Test Argument Count", test_argument_count);
}
#endif //MYLO_TEST_GENERATE_LIST_H

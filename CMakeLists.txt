cmake_minimum_required(VERSION 3.20)
project(vela VERSION 0.22.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(VELA_SANITIZE "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)

if(MSVC)
    set(VELA_WARNINGS /W4 /WX /permissive- /GR-)
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set(VELA_WARNINGS -Wall -Wextra -Wpedantic -Wconversion -Wshadow=local -Werror -fno-rtti)
else()
    # Clang has no -Wshadow=local; keep -Wshadow but allow constructor
    # parameters to shadow the member they initialise (as GCC's =local does).
    set(VELA_WARNINGS -Wall -Wextra -Wpedantic -Wconversion -Wshadow
        -Wno-shadow-field-in-constructor -Werror -fno-rtti)
endif()

function(vela_configure_target target)
    target_include_directories(${target} PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_options(${target} PRIVATE ${VELA_WARNINGS})
    if(VELA_SANITIZE AND NOT MSVC)
        target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
        target_link_options(${target} PRIVATE -fsanitize=address,undefined)
    endif()
endfunction()

add_library(vela_common STATIC
    src/common/source.cpp
    src/common/diagnostic.cpp
    src/common/diagnostic_renderer.cpp
)
vela_configure_target(vela_common)

add_library(vela_format STATIC
    src/format/archive.cpp
    src/format/bytecode_codec.cpp
    src/format/manifest.cpp
)
vela_configure_target(vela_format)
target_link_libraries(vela_format PUBLIC vela_common)

add_library(vela_front STATIC
    src/front/ast_json.cpp
    src/front/token.cpp
    src/front/lexer.cpp
    src/front/parser.cpp
    src/front/sema.cpp
)
vela_configure_target(vela_front)
target_link_libraries(vela_front PUBLIC vela_common)

add_library(vela_middle STATIC
    src/middle/bytecode_compiler.cpp
    src/middle/packages.cpp
    src/middle/pipeline.cpp
    src/middle/project.cpp
)
vela_configure_target(vela_middle)
target_compile_definitions(vela_middle PRIVATE
    VELA_STDLIB_DIR="${CMAKE_CURRENT_SOURCE_DIR}/stdlib")
target_link_libraries(vela_middle PUBLIC vela_front vela_format)

add_library(vela_vm STATIC
    src/vm/heap.cpp
    src/vm/vm.cpp
)
vela_configure_target(vela_vm)
target_link_libraries(vela_vm PUBLIC vela_common)

add_executable(vela src/cli/main.cpp src/cli/repl.cpp)
vela_configure_target(vela)
target_link_libraries(vela PRIVATE vela_middle vela_vm)

enable_testing()

add_executable(vela_tests
    tests/test_main.cpp
    tests/common_tests.cpp
    tests/lexer_tests.cpp
    tests/parser_tests.cpp
    tests/sema_tests.cpp
    tests/vm_tests.cpp
    tests/gc_tests.cpp
    tests/class_tests.cpp
    tests/interface_tests.cpp
    tests/inheritance_tests.cpp
    tests/panic_tests.cpp
    tests/enum_match_tests.cpp
    tests/record_tests.cpp
    tests/visibility_tests.cpp
    tests/null_safety_tests.cpp
    tests/interface_inheritance_tests.cpp
    tests/packages_tests.cpp
    tests/format_tests.cpp
    tests/packaging_tests.cpp
    tests/sealed_pattern_tests.cpp
    tests/default_methods_tests.cpp
    tests/top_level_visibility_tests.cpp
    tests/pattern_guards_tests.cpp
    tests/result_tests.cpp
    tests/closure_tests.cpp
    tests/test_blocks_tests.cpp
    tests/stdlib_tests.cpp
    tests/ast_json_tests.cpp
    tests/generics_tests.cpp
    tests/type_tests_tests.cpp
)
vela_configure_target(vela_tests)
target_link_libraries(vela_tests PRIVATE vela_middle vela_vm)

add_test(NAME vela_tests COMMAND vela_tests)

if(UNIX)
    add_test(NAME vela_smoke COMMAND sh ${CMAKE_CURRENT_SOURCE_DIR}/scripts/smoke.sh)
    set_tests_properties(vela_smoke PROPERTIES ENVIRONMENT "VELA=$<TARGET_FILE:vela>")
endif()

# this is the build file for project wasmicc
# it is generated from xmake.lua by scripts/gen_cmakelists.mjs (xmake project -k cmakelists,
# then toolchain-specific lines removed). xmake is the primary build; regenerate after editing xmake.lua.

# project
cmake_minimum_required(VERSION 3.15.0)
cmake_policy(SET CMP0091 NEW)
project(wasmicc VERSION 0.1.0 LANGUAGES C)
set(CURRENT_COMPILER_ID ${CMAKE_C_COMPILER_ID})
set(CURRENT_COMPILER_FRONTEND_VARIANT ${CMAKE_C_COMPILER_FRONTEND_VARIANT})
if(NOT CURRENT_COMPILER_FRONTEND_VARIANT)
    if(MSVC)
        set(CURRENT_COMPILER_FRONTEND_VARIANT "MSVC")
    else()
        set(CURRENT_COMPILER_FRONTEND_VARIANT "GNU")
    endif()
endif()
if(DEFINED CMAKE_C_COMPILER_LINKER_FRONTEND_VARIANT)
    set(CURRENT_LINKER_FRONTEND_VARIANT ${CMAKE_C_COMPILER_LINKER_FRONTEND_VARIANT})
endif()
if(NOT CURRENT_LINKER_FRONTEND_VARIANT)
    set(CURRENT_LINKER_FRONTEND_VARIANT ${CURRENT_COMPILER_FRONTEND_VARIANT})
endif()

# target
add_executable(wasmicc "")
set_target_properties(wasmicc PROPERTIES OUTPUT_NAME "wasmicc")
set_target_properties(wasmicc PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
add_dependencies(wasmicc wasmicc_core wasmicc_c)
target_include_directories(wasmicc PRIVATE
    subprojects/c
    core
)
target_compile_definitions(wasmicc PRIVATE
    WASMICC_WITH_CPP=0
)
target_compile_options(wasmicc PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CXX>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CUDA>:-DNDEBUG>
)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc PRIVATE -W4)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID MATCHES "Clang$|^IntelLLVM$")
    target_compile_options(wasmicc PRIVATE -Wall)
    target_compile_options(wasmicc PRIVATE -Wextra)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID STREQUAL "GNU")
    target_compile_options(wasmicc PRIVATE -Wall)
    target_compile_options(wasmicc PRIVATE -Wextra)
endif()
set_target_properties(wasmicc PROPERTIES C_EXTENSIONS OFF)
target_compile_features(wasmicc PRIVATE c_std_99)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc PRIVATE $<$<CONFIG:Release>:-O2>)
else()
    target_compile_options(wasmicc PRIVATE -O3)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
else()
    target_compile_options(wasmicc PRIVATE -fvisibility=hidden)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set_property(TARGET wasmicc PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
target_link_libraries(wasmicc PRIVATE
    wasmicc_c
    wasmicc_core
)
# private sourcefiles from sourcebatch c.build for target wasmicc
target_sources(wasmicc PRIVATE 
    cli/main.c
)

# target
add_executable(wasmicc++ "")
set_target_properties(wasmicc++ PROPERTIES OUTPUT_NAME "wasmicc++")
set_target_properties(wasmicc++ PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
add_dependencies(wasmicc++ wasmicc_core wasmicc_cpp wasmicc_c)
target_include_directories(wasmicc++ PRIVATE
    subprojects/c
    subprojects/cpp
    core
)
target_compile_definitions(wasmicc++ PRIVATE
    WASMICC_WITH_CPP=1
)
target_compile_options(wasmicc++ PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CXX>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CUDA>:-DNDEBUG>
)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc++ PRIVATE -W4)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID MATCHES "Clang$|^IntelLLVM$")
    target_compile_options(wasmicc++ PRIVATE -Wall)
    target_compile_options(wasmicc++ PRIVATE -Wextra)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID STREQUAL "GNU")
    target_compile_options(wasmicc++ PRIVATE -Wall)
    target_compile_options(wasmicc++ PRIVATE -Wextra)
endif()
set_target_properties(wasmicc++ PROPERTIES C_EXTENSIONS OFF)
target_compile_features(wasmicc++ PRIVATE c_std_99)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc++ PRIVATE $<$<CONFIG:Release>:-O2>)
else()
    target_compile_options(wasmicc++ PRIVATE -O3)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
else()
    target_compile_options(wasmicc++ PRIVATE -fvisibility=hidden)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set_property(TARGET wasmicc++ PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
target_link_libraries(wasmicc++ PRIVATE
    wasmicc_c
    wasmicc_cpp
    wasmicc_core
)
# private sourcefiles from sourcebatch c.build for target wasmicc++
target_sources(wasmicc++ PRIVATE 
    cli/main.c
)

# target
add_library(wasmicc_c STATIC "")
set_target_properties(wasmicc_c PROPERTIES OUTPUT_NAME "wasmicc_c")
set_target_properties(wasmicc_c PROPERTIES ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
add_dependencies(wasmicc_c wasmicc_core)
target_include_directories(wasmicc_c PRIVATE
    subprojects/c
    core
)
target_include_directories(wasmicc_c INTERFACE
    subprojects/c
)
target_compile_options(wasmicc_c PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CXX>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CUDA>:-DNDEBUG>
)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc_c PRIVATE -W4)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID MATCHES "Clang$|^IntelLLVM$")
    target_compile_options(wasmicc_c PRIVATE -Wall)
    target_compile_options(wasmicc_c PRIVATE -Wextra)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID STREQUAL "GNU")
    target_compile_options(wasmicc_c PRIVATE -Wall)
    target_compile_options(wasmicc_c PRIVATE -Wextra)
endif()
set_target_properties(wasmicc_c PROPERTIES C_EXTENSIONS OFF)
target_compile_features(wasmicc_c PRIVATE c_std_99)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc_c PRIVATE $<$<CONFIG:Release>:-O2>)
else()
    target_compile_options(wasmicc_c PRIVATE -O3)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
else()
    target_compile_options(wasmicc_c PRIVATE -fvisibility=hidden)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set_property(TARGET wasmicc_c PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
target_link_libraries(wasmicc_c PRIVATE
    wasmicc_core
)
# private sourcefiles from sourcebatch c.build for target wasmicc_c
target_sources(wasmicc_c PRIVATE 
    subprojects/c/c_frontend.c
    subprojects/c/c_lex_tables.c
    subprojects/c/c_lower.c
    subprojects/c/c_parser.c
    subprojects/c/c_type.c
)

# target
add_executable(wasmicc_c_tests "")
set_target_properties(wasmicc_c_tests PROPERTIES OUTPUT_NAME "wasmicc_c_tests")
set_target_properties(wasmicc_c_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
add_dependencies(wasmicc_c_tests wasmicc_core wasmicc_c)
target_include_directories(wasmicc_c_tests PRIVATE
    subprojects/c
    core
)
target_compile_definitions(wasmicc_c_tests PRIVATE
    WASMICC_WITH_CPP=0
)
target_compile_options(wasmicc_c_tests PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CXX>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CUDA>:-DNDEBUG>
)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc_c_tests PRIVATE -W4)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID MATCHES "Clang$|^IntelLLVM$")
    target_compile_options(wasmicc_c_tests PRIVATE -Wall)
    target_compile_options(wasmicc_c_tests PRIVATE -Wextra)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID STREQUAL "GNU")
    target_compile_options(wasmicc_c_tests PRIVATE -Wall)
    target_compile_options(wasmicc_c_tests PRIVATE -Wextra)
endif()
set_target_properties(wasmicc_c_tests PROPERTIES C_EXTENSIONS OFF)
target_compile_features(wasmicc_c_tests PRIVATE c_std_99)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc_c_tests PRIVATE $<$<CONFIG:Release>:-O2>)
else()
    target_compile_options(wasmicc_c_tests PRIVATE -O3)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
else()
    target_compile_options(wasmicc_c_tests PRIVATE -fvisibility=hidden)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set_property(TARGET wasmicc_c_tests PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
target_link_libraries(wasmicc_c_tests PRIVATE
    wasmicc_c
    wasmicc_core
)
# private sourcefiles from sourcebatch c.build for target wasmicc_c_tests
target_sources(wasmicc_c_tests PRIVATE 
    tests/test_c_frontend.c
)

# target
add_library(wasmicc_core STATIC "")
set_target_properties(wasmicc_core PROPERTIES OUTPUT_NAME "wasmicc_core")
set_target_properties(wasmicc_core PROPERTIES ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
target_include_directories(wasmicc_core PRIVATE
    core
)
target_include_directories(wasmicc_core INTERFACE
    core
)
target_compile_definitions(wasmicc_core PRIVATE
    WASMICC_WITH_CPP=0
)
target_compile_options(wasmicc_core PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CXX>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CUDA>:-DNDEBUG>
)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc_core PRIVATE -W4)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID MATCHES "Clang$|^IntelLLVM$")
    target_compile_options(wasmicc_core PRIVATE -Wall)
    target_compile_options(wasmicc_core PRIVATE -Wextra)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID STREQUAL "GNU")
    target_compile_options(wasmicc_core PRIVATE -Wall)
    target_compile_options(wasmicc_core PRIVATE -Wextra)
endif()
set_target_properties(wasmicc_core PROPERTIES C_EXTENSIONS OFF)
target_compile_features(wasmicc_core PRIVATE c_std_99)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc_core PRIVATE $<$<CONFIG:Release>:-O2>)
else()
    target_compile_options(wasmicc_core PRIVATE -O3)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
else()
    target_compile_options(wasmicc_core PRIVATE -fvisibility=hidden)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set_property(TARGET wasmicc_core PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
# private sourcefiles from sourcebatch c.build for target wasmicc_core
target_sources(wasmicc_core PRIVATE 
    core/source/arena.c
    core/source/diag.c
    core/source/embedded_headers.c
    core/source/source.c
    core/pp/lexer.c
    core/pp/pp.c
    core/ir/ir.c
    core/wasm_emit/wasm_emit.c
    core/wasm_link/wasm_link.c
    core/wasm_link/wasm_obj.c
    core/driver/driver.c
)

# target
add_library(wasmicc_cpp STATIC "")
set_target_properties(wasmicc_cpp PROPERTIES OUTPUT_NAME "wasmicc_cpp")
set_target_properties(wasmicc_cpp PROPERTIES ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
add_dependencies(wasmicc_cpp wasmicc_core)
target_include_directories(wasmicc_cpp PRIVATE
    subprojects/cpp
    core
)
target_include_directories(wasmicc_cpp INTERFACE
    subprojects/cpp
)
target_compile_options(wasmicc_cpp PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CXX>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CUDA>:-DNDEBUG>
)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc_cpp PRIVATE -W4)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID MATCHES "Clang$|^IntelLLVM$")
    target_compile_options(wasmicc_cpp PRIVATE -Wall)
    target_compile_options(wasmicc_cpp PRIVATE -Wextra)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID STREQUAL "GNU")
    target_compile_options(wasmicc_cpp PRIVATE -Wall)
    target_compile_options(wasmicc_cpp PRIVATE -Wextra)
endif()
set_target_properties(wasmicc_cpp PROPERTIES C_EXTENSIONS OFF)
target_compile_features(wasmicc_cpp PRIVATE c_std_99)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc_cpp PRIVATE $<$<CONFIG:Release>:-O2>)
else()
    target_compile_options(wasmicc_cpp PRIVATE -O3)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
else()
    target_compile_options(wasmicc_cpp PRIVATE -fvisibility=hidden)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set_property(TARGET wasmicc_cpp PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
target_link_libraries(wasmicc_cpp PRIVATE
    wasmicc_core
)
# private sourcefiles from sourcebatch c.build for target wasmicc_cpp
target_sources(wasmicc_cpp PRIVATE 
    subprojects/cpp/cpp_frontend.c
    subprojects/cpp/cpp_headers.c
    subprojects/cpp/cpp_lex_tables.c
    subprojects/cpp/cpp_lower.c
    subprojects/cpp/cpp_parser.c
    subprojects/cpp/cpp_type.c
)

# target
add_executable(wasmicc_fuzz "")
set_target_properties(wasmicc_fuzz PROPERTIES OUTPUT_NAME "wasmicc_fuzz")
set_target_properties(wasmicc_fuzz PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
add_dependencies(wasmicc_fuzz wasmicc_core wasmicc_c)
target_include_directories(wasmicc_fuzz PRIVATE
    subprojects/c
    core
)
target_compile_definitions(wasmicc_fuzz PRIVATE
    WASMICC_WITH_CPP=0
)
target_compile_options(wasmicc_fuzz PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CXX>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CUDA>:-DNDEBUG>
)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc_fuzz PRIVATE -W4)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID MATCHES "Clang$|^IntelLLVM$")
    target_compile_options(wasmicc_fuzz PRIVATE -Wall)
    target_compile_options(wasmicc_fuzz PRIVATE -Wextra)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID STREQUAL "GNU")
    target_compile_options(wasmicc_fuzz PRIVATE -Wall)
    target_compile_options(wasmicc_fuzz PRIVATE -Wextra)
endif()
set_target_properties(wasmicc_fuzz PROPERTIES C_EXTENSIONS OFF)
target_compile_features(wasmicc_fuzz PRIVATE c_std_99)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc_fuzz PRIVATE $<$<CONFIG:Release>:-O2>)
else()
    target_compile_options(wasmicc_fuzz PRIVATE -O3)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
else()
    target_compile_options(wasmicc_fuzz PRIVATE -fvisibility=hidden)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set_property(TARGET wasmicc_fuzz PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
target_link_libraries(wasmicc_fuzz PRIVATE
    wasmicc_c
    wasmicc_core
)
# private sourcefiles from sourcebatch c.build for target wasmicc_fuzz
target_sources(wasmicc_fuzz PRIVATE 
    tests/test_fuzz.c
)

# target
add_executable(wasmicc_pp_tests "")
set_target_properties(wasmicc_pp_tests PROPERTIES OUTPUT_NAME "wasmicc_pp_tests")
set_target_properties(wasmicc_pp_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
add_dependencies(wasmicc_pp_tests wasmicc_core wasmicc_c)
target_include_directories(wasmicc_pp_tests PRIVATE
    subprojects/c
    core
)
target_compile_definitions(wasmicc_pp_tests PRIVATE
    WASMICC_WITH_CPP=0
)
target_compile_options(wasmicc_pp_tests PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CXX>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CUDA>:-DNDEBUG>
)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc_pp_tests PRIVATE -W4)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID MATCHES "Clang$|^IntelLLVM$")
    target_compile_options(wasmicc_pp_tests PRIVATE -Wall)
    target_compile_options(wasmicc_pp_tests PRIVATE -Wextra)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID STREQUAL "GNU")
    target_compile_options(wasmicc_pp_tests PRIVATE -Wall)
    target_compile_options(wasmicc_pp_tests PRIVATE -Wextra)
endif()
set_target_properties(wasmicc_pp_tests PROPERTIES C_EXTENSIONS OFF)
target_compile_features(wasmicc_pp_tests PRIVATE c_std_99)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc_pp_tests PRIVATE $<$<CONFIG:Release>:-O2>)
else()
    target_compile_options(wasmicc_pp_tests PRIVATE -O3)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
else()
    target_compile_options(wasmicc_pp_tests PRIVATE -fvisibility=hidden)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set_property(TARGET wasmicc_pp_tests PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
target_link_libraries(wasmicc_pp_tests PRIVATE
    wasmicc_c
    wasmicc_core
)
# private sourcefiles from sourcebatch c.build for target wasmicc_pp_tests
target_sources(wasmicc_pp_tests PRIVATE 
    tests/test_core_pp.c
)

# target
add_executable(wasmicc_tests "")
set_target_properties(wasmicc_tests PROPERTIES OUTPUT_NAME "wasmicc_tests")
set_target_properties(wasmicc_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
add_dependencies(wasmicc_tests wasmicc_core wasmicc_c)
target_include_directories(wasmicc_tests PRIVATE
    subprojects/c
    core
)
target_compile_definitions(wasmicc_tests PRIVATE
    WASMICC_WITH_CPP=0
)
target_compile_options(wasmicc_tests PRIVATE
    $<$<COMPILE_LANGUAGE:C>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CXX>:-DNDEBUG>
    $<$<COMPILE_LANGUAGE:CUDA>:-DNDEBUG>
)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc_tests PRIVATE -W4)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID MATCHES "Clang$|^IntelLLVM$")
    target_compile_options(wasmicc_tests PRIVATE -Wall)
    target_compile_options(wasmicc_tests PRIVATE -Wextra)
elseif(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "GNU" AND CURRENT_COMPILER_ID STREQUAL "GNU")
    target_compile_options(wasmicc_tests PRIVATE -Wall)
    target_compile_options(wasmicc_tests PRIVATE -Wextra)
endif()
set_target_properties(wasmicc_tests PROPERTIES C_EXTENSIONS OFF)
target_compile_features(wasmicc_tests PRIVATE c_std_99)
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    target_compile_options(wasmicc_tests PRIVATE $<$<CONFIG:Release>:-O2>)
else()
    target_compile_options(wasmicc_tests PRIVATE -O3)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
else()
    target_compile_options(wasmicc_tests PRIVATE -fvisibility=hidden)
endif()
if(CURRENT_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set_property(TARGET wasmicc_tests PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
target_link_libraries(wasmicc_tests PRIVATE
    wasmicc_c
    wasmicc_core
)
# private sourcefiles from sourcebatch c.build for target wasmicc_tests
target_sources(wasmicc_tests PRIVATE 
    tests/test_core_source.c
)


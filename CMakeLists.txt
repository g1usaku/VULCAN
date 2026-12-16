cmake_minimum_required(VERSION 3.20)

project(vulcan-cpp
    VERSION 0.1.0
    DESCRIPTION "LLM-powered Python/Ruby/x86-64 Assembly to C++20 transpiler with compiler-feedback repair"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)  # for clangd

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(VULCAN_BUILD_TESTS "Build the unit tests" ON)
option(VULCAN_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(VULCAN_STATIC_RUNTIME "MinGW: link libstdc++/libgcc statically for a self-contained .exe" ON)

# ---------------------------------------------------------------------------
# Core library (everything except the CLI entry point)
# ---------------------------------------------------------------------------
add_library(vulcan_core STATIC
    src/types.cpp
    src/language_detector.cpp
    src/asm_lexer.cpp
    src/asm_analyzer.cpp
    src/source_hints.cpp
    src/json.cpp
    src/prompt_builder.cpp
    src/language_profiles.cpp
    src/profile_python.cpp
    src/profile_ruby.cpp
    src/profile_assembly.cpp
    src/http_transport.cpp
    src/llm_client.cpp
    src/process.cpp
    src/compiler_verifier.cpp
    src/diff_verifier.cpp
    src/test_cases.cpp
    src/pipeline.cpp
    src/summary.cpp
    src/file_io.cpp
    src/cli_options.cpp
    src/batch_scan.cpp
    src/batch_runner.cpp
    src/report_writer.cpp
)
target_include_directories(vulcan_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(vulcan_core PUBLIC cxx_std_20)

find_package(Threads REQUIRED)
target_link_libraries(vulcan_core PUBLIC Threads::Threads)

if(WIN32)
    # Native Windows: WinHTTP + CreateProcessW, no third-party dependencies.
    target_sources(vulcan_core PRIVATE
        src/http_transport_winhttp.cpp
        src/process_win32.cpp)
    target_link_libraries(vulcan_core PRIVATE winhttp)
    target_compile_definitions(vulcan_core PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0601)
else()
    # Linux / macOS: libcurl (system package) + fork/execv.
    find_package(CURL REQUIRED)
    target_sources(vulcan_core PRIVATE
        src/http_transport_curl.cpp
        src/process_posix.cpp)
    target_link_libraries(vulcan_core PRIVATE CURL::libcurl)
endif()

# ---------------------------------------------------------------------------
# Warnings
# ---------------------------------------------------------------------------
add_library(vulcan_warnings INTERFACE)
if(MSVC)
    target_compile_options(vulcan_warnings INTERFACE /W4 /permissive- /utf-8 /EHsc)
    if(VULCAN_WARNINGS_AS_ERRORS)
        target_compile_options(vulcan_warnings INTERFACE /WX)
    endif()
else()
    target_compile_options(vulcan_warnings INTERFACE -Wall -Wextra -Wpedantic -Wshadow -Wnon-virtual-dtor)
    if(VULCAN_WARNINGS_AS_ERRORS)
        target_compile_options(vulcan_warnings INTERFACE -Werror)
    endif()
endif()
target_link_libraries(vulcan_core PRIVATE vulcan_warnings)

# ---------------------------------------------------------------------------
# CLI executable
# ---------------------------------------------------------------------------
add_executable(vulcan src/main.cpp)
target_link_libraries(vulcan PRIVATE vulcan_core vulcan_warnings)

if(MINGW AND VULCAN_STATIC_RUNTIME)
    target_link_options(vulcan PRIVATE -static-libgcc -static-libstdc++ -static)
endif()

install(TARGETS vulcan RUNTIME DESTINATION bin)

# ---------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------
if(VULCAN_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

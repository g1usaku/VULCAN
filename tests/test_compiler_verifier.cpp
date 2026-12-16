#include "test_framework.hpp"
#include "vulcan/compiler_verifier.hpp"

#include <algorithm>
#include <filesystem>

using namespace vulcan;

TEST_CASE("classify_compiler recognises supported compilers only") {
    CHECK(classify_compiler("/usr/bin/g++") == CompilerKind::Gcc);
    CHECK(classify_compiler("/usr/bin/g++-13") == CompilerKind::Gcc);
    CHECK(classify_compiler("x86_64-w64-mingw32-g++") == CompilerKind::Gcc);
    CHECK(classify_compiler("/usr/bin/clang++-18") == CompilerKind::Clang);
    CHECK(classify_compiler("C:/VS/bin/cl.exe") == CompilerKind::Msvc);
    CHECK(!classify_compiler("/bin/sh").has_value());
    CHECK(!classify_compiler("python3").has_value());
}

TEST_CASE("build_arguments produces a C++20 compile-only argument vector") {
    const auto gcc = CompilerVerifier::build_arguments({CompilerKind::Gcc, "/usr/bin/g++"}, "in.cpp", "out.o");
    CHECK(gcc.front() == std::filesystem::path("/usr/bin/g++").string());
    CHECK(std::find(gcc.begin(), gcc.end(), "-std=c++20") != gcc.end());
    CHECK(std::find(gcc.begin(), gcc.end(), "-c") != gcc.end());

    const auto msvc = CompilerVerifier::build_arguments({CompilerKind::Msvc, "cl.exe"}, "in.cpp", "out.obj");
    CHECK(std::find(msvc.begin(), msvc.end(), "/std:c++20") != msvc.end());
    CHECK(std::find(msvc.begin(), msvc.end(), "/Foout.obj") != msvc.end());
}

TEST_CASE("TempDirectory is unique and removed on destruction") {
    std::filesystem::path first;
    {
        TempDirectory a;
        TempDirectory b;
        REQUIRE(a.valid());
        REQUIRE(b.valid());
        CHECK(a.path() != b.path());
        CHECK(std::filesystem::is_directory(a.path()));
        first = a.path();
    }
    CHECK(!std::filesystem::exists(first));
}

TEST_CASE("CompilerVerifier accepts valid code and reports errors for invalid code") {
    const auto compiler = detect_compiler();
    if (!compiler) {
        std::cout << "  (skipped: no C++ compiler on PATH)\n";
        return;
    }
    const CompilerVerifier verifier(*compiler);

    const auto good = verifier.verify("#include <vector>\nint main() { std::vector<int> v{1, 2}; return "
                                      "static_cast<int>(v.size()) - 2; }\n");
    CHECK(good.success);
    CHECK(good.exit_code == 0);

    const auto bad = verifier.verify("int main() { return undeclared_symbol; }\n");
    CHECK(!bad.success);
    CHECK(bad.exit_code != 0);
    CHECK(bad.diagnostics.find("undeclared_symbol") != std::string::npos);
    CHECK(bad.diagnostics.find("vulcan-") == std::string::npos);  // temp path scrubbed
}

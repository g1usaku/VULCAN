#include "test_framework.hpp"
#include "vulcan/compiler_verifier.hpp"
#include "vulcan/test_cases.hpp"

#include <filesystem>
#include <fstream>

using namespace vulcan;

namespace {

void write(const std::filesystem::path& path, std::string_view text) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
}

}  // namespace

TEST_CASE("parse_test_cases_json accepts arrays, objects and string shorthands") {
    const auto r = parse_test_cases_json(R"({"test_cases": [
        {"name": "sum", "stdin": "1 2\n", "args": ["-v"], "expected_stdout": "3\n", "expected_exit_code": 0},
        "just stdin\n",
        {"input": "", "exit_code": 2}
    ]})");
    REQUIRE(r.ok());
    REQUIRE(r.cases.size() == 3);
    CHECK(r.cases[0].name == "sum");
    CHECK(r.cases[0].stdin_data == "1 2\n");
    CHECK(r.cases[0].args == std::vector<std::string>{"-v"});
    CHECK(r.cases[0].expected_stdout == std::optional<std::string>("3\n"));
    CHECK(r.cases[0].expected_exit_code == std::optional<int>(0));
    CHECK(r.cases[0].trusted_expectation);
    CHECK(r.cases[1].stdin_data == "just stdin\n");
    CHECK(!r.cases[1].expected_stdout.has_value());
    CHECK(r.cases[2].expected_exit_code == std::optional<int>(2));

    CHECK(parse_test_cases_json("[\"a\"]").cases.size() == 1);
}

TEST_CASE("parse_test_cases_json rejects malformed cases") {
    CHECK(!parse_test_cases_json("not json").ok());
    CHECK(!parse_test_cases_json("{\"x\": []}").ok());
    CHECK(!parse_test_cases_json("[]").ok());
    CHECK(!parse_test_cases_json("[{\"args\": \"a b\"}]").ok());
    CHECK(!parse_test_cases_json("[{\"args\": [1]}]").ok());
    CHECK(!parse_test_cases_json("[{\"exit_code\": 1.5}]").ok());
    CHECK(!parse_test_cases_json("[{\"exit_code\": 300}]").ok());
    CHECK(!parse_test_cases_json("[42]").ok());
    std::string many = "[";
    for (std::size_t i = 0; i <= kMaxTestCases; ++i) many += i ? ",\"\"" : "\"\"";
    many += "]";
    CHECK(!parse_test_cases_json(many).ok());
}

TEST_CASE("parse_generated_test_cases marks LLM expectations untrusted and caps the count") {
    std::string reply = "```json\n{\"test_cases\": [";
    for (int i = 0; i < 12; ++i) {
        if (i) reply += ",";
        reply += "{\"name\": \"c" + std::to_string(i) + "\", \"stdin\": \"" + std::to_string(i) +
                 "\\n\", \"expected_stdout\": \"x\\n\"}";
    }
    reply += "]}\n```";
    const auto r = parse_generated_test_cases(reply);
    REQUIRE(r.ok());
    CHECK(r.cases.size() == kMaxGeneratedTestCases);
    CHECK(!r.cases[0].trusted_expectation);
    CHECK(r.cases[3].stdin_data == "3\n");
    CHECK(!parse_generated_test_cases("I cannot do that").ok());
}

TEST_CASE("load_test_cases reads inline JSON, JSON files and payload directories") {
    CHECK(load_test_cases(R"([{"stdin": "5\n"}])").cases.size() == 1);

    const TempDirectory temp;
    REQUIRE(temp.valid());
    const auto json_file = temp.path() / "cases.json";
    write(json_file, R"({"tests": [{"name": "a", "stdin": "1\n"}, {"name": "b", "stdin": "2\n"}]})");
    const auto from_file = load_test_cases(json_file.string());
    REQUIRE(from_file.ok());
    CHECK(from_file.cases.size() == 2);

    const auto dir = temp.path() / "cases";
    std::filesystem::create_directory(dir);
    write(dir / "02_negative.in", "-3\n");
    write(dir / "02_negative.out", "-2\n");
    write(dir / "02_negative.exit", "1\n");
    write(dir / "01_args.args", "first arg\r\nsecond\n");
    write(dir / "README.txt", "ignored");
    const auto from_dir = load_test_cases(dir.string());
    REQUIRE(from_dir.ok());
    REQUIRE(from_dir.cases.size() == 2);
    CHECK(from_dir.cases[0].name == "01_args");
    CHECK(from_dir.cases[0].args == (std::vector<std::string>{"first arg", "second"}));
    CHECK(from_dir.cases[0].stdin_data.empty());
    CHECK(from_dir.cases[1].name == "02_negative");
    CHECK(from_dir.cases[1].stdin_data == "-3\n");
    CHECK(from_dir.cases[1].expected_stdout == std::optional<std::string>("-2\n"));
    CHECK(from_dir.cases[1].expected_exit_code == std::optional<int>(1));

    write(dir / "03_bad.in", "");
    write(dir / "03_bad.exit", "abc");
    CHECK(!load_test_cases(dir.string()).ok());
}

TEST_CASE("load_test_cases rejects missing paths, empty directories and symlinks") {
    CHECK(!load_test_cases("/definitely/not/here.json").ok());
    const TempDirectory temp;
    REQUIRE(temp.valid());
    CHECK(!load_test_cases(temp.path().string()).ok());
#ifndef _WIN32
    const auto target = temp.path() / "real.json";
    write(target, "[\"x\"]");
    const auto link = temp.path() / "link.json";
    std::error_code ec;
    std::filesystem::create_symlink(target, link, ec);
    if (!ec) CHECK(!load_test_cases(link.string()).ok());
#endif
}

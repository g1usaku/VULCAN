#include "vulcan/test_cases.hpp"

#include "vulcan/json.hpp"
#include "vulcan/prompt_builder.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

namespace vulcan {
namespace {

const json::Value* find_any(const json::Value& object, std::initializer_list<std::string_view> keys) {
    for (const std::string_view key : keys) {
        if (const json::Value* value = object.find(key)) return value;
    }
    return nullptr;
}

/// Returns an error message, or empty on success.
std::string parse_case(const json::Value& value, bool trusted, std::size_t index, BehaviorTestCase& out) {
    const std::string where = "test case " + std::to_string(index + 1);
    out.trusted_expectation = trusted;
    if (value.is_string()) {
        out.stdin_data = value.as_string();
        return {};
    }
    if (!value.is_object()) return where + " must be a string or an object";

    if (const auto* name = value.find("name")) {
        if (!name->is_string()) return where + ": \"name\" must be a string";
        out.name = name->as_string();
    }
    if (const auto* input = find_any(value, {"stdin", "input"})) {
        if (!input->is_string()) return where + ": \"stdin\" must be a string";
        out.stdin_data = input->as_string();
    }
    if (const auto* args = value.find("args")) {
        if (!args->is_array()) return where + ": \"args\" must be an array of strings";
        for (const auto& arg : args->items()) {
            if (!arg.is_string()) return where + ": \"args\" must be an array of strings";
            out.args.push_back(arg.as_string());
        }
    }
    if (const auto* expected = find_any(value, {"expected_stdout", "expected_output"})) {
        if (!expected->is_null()) {
            if (!expected->is_string()) return where + ": \"expected_stdout\" must be a string";
            out.expected_stdout = expected->as_string();
        }
    }
    if (const auto* code = find_any(value, {"expected_exit_code", "exit_code"})) {
        if (!code->is_null()) {
            const double number = code->as_number();
            if (code->kind() != json::Value::Kind::Number || std::floor(number) != number || number < 0 ||
                number > 255) {
                return where + ": \"expected_exit_code\" must be an integer between 0 and 255";
            }
            out.expected_exit_code = static_cast<int>(number);
        }
    }
    return {};
}

/// Reads a regular, non-symlink file under the size limit. Returns an error, or empty.
std::string read_small_file(const std::filesystem::path& path, std::string& content) {
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    if (ec || !std::filesystem::is_regular_file(status)) return "not a regular file: " + path.string();
    const auto size = std::filesystem::file_size(path, ec);
    if (ec || size > kMaxTestFileBytes) return "test file missing or larger than 1 MiB: " + path.string();
    std::ifstream in(path, std::ios::binary);
    if (!in) return "cannot open " + path.string();
    std::ostringstream buffer;
    buffer << in.rdbuf();
    content = buffer.str();
    return {};
}

TestCaseLoadResult load_directory(const std::filesystem::path& dir) {
    TestCaseLoadResult result;
    struct Files {
        std::filesystem::path in, args, out, exit;
    };
    std::map<std::string, Files> by_stem;  // sorted for deterministic order
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        const std::filesystem::path& path = entry.path();
        const std::string ext = path.extension().string();
        Files& files = by_stem[path.stem().string()];
        if (ext == ".in") files.in = path;
        else if (ext == ".args") files.args = path;
        else if (ext == ".out") files.out = path;
        else if (ext == ".exit") files.exit = path;
    }
    if (ec) {
        result.error = "cannot list test directory: " + dir.string();
        return result;
    }
    for (const auto& [stem, files] : by_stem) {
        if (files.in.empty() && files.args.empty()) continue;  // .out/.exit alone define no input
        if (result.cases.size() >= kMaxTestCases) {
            result.error = "too many test cases (limit " + std::to_string(kMaxTestCases) + ")";
            return result;
        }
        BehaviorTestCase test;
        test.name = stem;
        std::string text;
        if (!files.in.empty()) {
            if (result.error = read_small_file(files.in, test.stdin_data); !result.error.empty()) return result;
        }
        if (!files.args.empty()) {
            if (result.error = read_small_file(files.args, text); !result.error.empty()) return result;
            std::istringstream lines(text);
            for (std::string line; std::getline(lines, line);) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (!line.empty()) test.args.push_back(line);
            }
        }
        if (!files.out.empty()) {
            if (result.error = read_small_file(files.out, text); !result.error.empty()) return result;
            test.expected_stdout = text;
        }
        if (!files.exit.empty()) {
            if (result.error = read_small_file(files.exit, text); !result.error.empty()) return result;
            const auto first = text.find_first_not_of(" \t\r\n");
            const auto last = text.find_last_not_of(" \t\r\n");
            int code = -1;
            const char* begin = first == std::string::npos ? text.data() : text.data() + first;
            const char* end = first == std::string::npos ? text.data() : text.data() + last + 1;
            const auto [ptr, err] = std::from_chars(begin, end, code);
            if (err != std::errc{} || ptr != end || code < 0 || code > 255) {
                result.error = "invalid exit code in " + files.exit.string();
                return result;
            }
            test.expected_exit_code = code;
        }
        result.cases.push_back(std::move(test));
    }
    if (result.cases.empty()) result.error = "no *.in or *.args files in test directory: " + dir.string();
    return result;
}

}  // namespace

TestCaseLoadResult parse_test_cases_json(std::string_view json_text, bool trusted) {
    TestCaseLoadResult result;
    const auto document = json::parse(json_text);
    if (!document) {
        result.error = "test cases are not valid JSON";
        return result;
    }
    const json::Value* list = &*document;
    if (document->is_object()) {
        list = find_any(*document, {"test_cases", "tests"});
        if (list == nullptr) {
            result.error = "JSON object has no \"test_cases\" array";
            return result;
        }
    }
    if (!list->is_array()) {
        result.error = "test cases must be a JSON array";
        return result;
    }
    if (list->items().size() > kMaxTestCases) {
        result.error = "too many test cases (limit " + std::to_string(kMaxTestCases) + ")";
        return result;
    }
    for (std::size_t i = 0; i < list->items().size(); ++i) {
        BehaviorTestCase test;
        if (result.error = parse_case(list->items()[i], trusted, i, test); !result.error.empty()) {
            result.cases.clear();
            return result;
        }
        result.cases.push_back(std::move(test));
    }
    if (result.cases.empty()) result.error = "no test cases defined";
    return result;
}

TestCaseLoadResult load_test_cases(std::string_view spec) {
    const auto first = spec.find_first_not_of(" \t\r\n");
    if (first != std::string_view::npos && (spec[first] == '[' || spec[first] == '{')) {
        return parse_test_cases_json(spec);
    }
    TestCaseLoadResult result;
    const std::filesystem::path path{std::string(spec)};
    std::error_code ec;
    const auto status = std::filesystem::symlink_status(path, ec);
    if (ec || !std::filesystem::exists(status)) {
        result.error = "test inputs not found: " + path.string();
        return result;
    }
    if (std::filesystem::is_directory(status)) return load_directory(path);
    std::string content;
    if (result.error = read_small_file(path, content); !result.error.empty()) return result;
    result = parse_test_cases_json(content);
    if (!result.ok()) result.error = path.string() + ": " + result.error;
    return result;
}

TestCaseLoadResult parse_generated_test_cases(std::string_view llm_reply) {
    TestCaseLoadResult result = parse_test_cases_json(extract_json_block(llm_reply), /*trusted=*/false);
    if (!result.ok()) {
        result.error = "LLM test-case reply: " + result.error;
        return result;
    }
    if (result.cases.size() > kMaxGeneratedTestCases) result.cases.resize(kMaxGeneratedTestCases);
    return result;
}

}  // namespace vulcan

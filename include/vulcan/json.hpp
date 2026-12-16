#pragma once
// Minimal, dependency-free JSON support: escaping for request bodies and a
// small recursive-descent reader for API responses.

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vulcan::json {

/// Escapes text for inclusion inside a JSON string literal (without quotes).
[[nodiscard]] std::string escape(std::string_view text);

/// Returns `"<escaped text>"`.
[[nodiscard]] std::string quote(std::string_view text);

/// A parsed JSON value. Objects keep insertion order (keys[i] -> items[i]).
class Value {
public:
    enum class Kind { Null, Boolean, Number, String, Array, Object };

    Value() = default;

    [[nodiscard]] Kind kind() const noexcept { return kind_; }
    [[nodiscard]] bool is_null() const noexcept { return kind_ == Kind::Null; }
    [[nodiscard]] bool is_string() const noexcept { return kind_ == Kind::String; }
    [[nodiscard]] bool is_array() const noexcept { return kind_ == Kind::Array; }
    [[nodiscard]] bool is_object() const noexcept { return kind_ == Kind::Object; }

    [[nodiscard]] bool as_bool() const noexcept { return boolean_; }
    [[nodiscard]] double as_number() const noexcept { return number_; }
    [[nodiscard]] const std::string& as_string() const noexcept { return string_; }

    /// Array elements, or object values (parallel to keys()).
    [[nodiscard]] const std::vector<Value>& items() const noexcept { return items_; }
    [[nodiscard]] const std::vector<std::string>& keys() const noexcept { return keys_; }

    /// Object member lookup; nullptr when absent or not an object.
    [[nodiscard]] const Value* find(std::string_view key) const noexcept;

    /// Array element lookup; nullptr when out of range or not an array.
    [[nodiscard]] const Value* at(std::size_t index) const noexcept;

    static Value make_null() { return Value{}; }
    static Value make_bool(bool b);
    static Value make_number(double n);
    static Value make_string(std::string s);
    static Value make_array(std::vector<Value> items);
    static Value make_object(std::vector<std::string> keys, std::vector<Value> items);

private:
    Kind kind_ = Kind::Null;
    bool boolean_ = false;
    double number_ = 0.0;
    std::string string_;
    std::vector<std::string> keys_;
    std::vector<Value> items_;
};

/// Parses a complete JSON document. Returns std::nullopt on any syntax error,
/// trailing garbage, or nesting deeper than an internal safety limit.
[[nodiscard]] std::optional<Value> parse(std::string_view text);

}  // namespace vulcan::json

#include "vulcan/json.hpp"

#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace vulcan::json {

std::string escape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 16);
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out += ch;  // UTF-8 bytes pass through unchanged
                }
        }
    }
    return out;
}

std::string quote(std::string_view text) { return "\"" + escape(text) + "\""; }

const Value* Value::find(std::string_view key) const noexcept {
    if (kind_ != Kind::Object) return nullptr;
    for (std::size_t i = 0; i < keys_.size(); ++i) {
        if (keys_[i] == key) return &items_[i];
    }
    return nullptr;
}

const Value* Value::at(std::size_t index) const noexcept {
    if (kind_ != Kind::Array || index >= items_.size()) return nullptr;
    return &items_[index];
}

Value Value::make_bool(bool b) {
    Value v;
    v.kind_ = Kind::Boolean;
    v.boolean_ = b;
    return v;
}

Value Value::make_number(double n) {
    Value v;
    v.kind_ = Kind::Number;
    v.number_ = n;
    return v;
}

Value Value::make_string(std::string s) {
    Value v;
    v.kind_ = Kind::String;
    v.string_ = std::move(s);
    return v;
}

Value Value::make_array(std::vector<Value> items) {
    Value v;
    v.kind_ = Kind::Array;
    v.items_ = std::move(items);
    return v;
}

Value Value::make_object(std::vector<std::string> keys, std::vector<Value> items) {
    Value v;
    v.kind_ = Kind::Object;
    v.keys_ = std::move(keys);
    v.items_ = std::move(items);
    return v;
}

namespace {

constexpr int kMaxDepth = 128;

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    std::optional<Value> parse_document() {
        auto value = parse_value(0);
        if (!value) return std::nullopt;
        skip_ws();
        if (pos_ != text_.size()) return std::nullopt;
        return value;
    }

private:
    std::string_view text_;
    std::size_t pos_ = 0;

    void skip_ws() {
        while (pos_ < text_.size() &&
               (text_[pos_] == ' ' || text_[pos_] == '\t' || text_[pos_] == '\n' || text_[pos_] == '\r')) {
            ++pos_;
        }
    }

    bool consume(char expected) {
        skip_ws();
        if (pos_ < text_.size() && text_[pos_] == expected) {
            ++pos_;
            return true;
        }
        return false;
    }

    bool consume_literal(std::string_view literal) {
        if (text_.substr(pos_, literal.size()) == literal) {
            pos_ += literal.size();
            return true;
        }
        return false;
    }

    std::optional<Value> parse_value(int depth) {
        if (depth > kMaxDepth) return std::nullopt;
        skip_ws();
        if (pos_ >= text_.size()) return std::nullopt;
        switch (text_[pos_]) {
            case '{': return parse_object(depth);
            case '[': return parse_array(depth);
            case '"': {
                auto s = parse_string();
                if (!s) return std::nullopt;
                return Value::make_string(std::move(*s));
            }
            case 't': return consume_literal("true") ? std::optional{Value::make_bool(true)} : std::nullopt;
            case 'f': return consume_literal("false") ? std::optional{Value::make_bool(false)} : std::nullopt;
            case 'n': return consume_literal("null") ? std::optional{Value::make_null()} : std::nullopt;
            default: return parse_number();
        }
    }

    std::optional<Value> parse_object(int depth) {
        ++pos_;  // '{'
        std::vector<std::string> keys;
        std::vector<Value> items;
        if (consume('}')) return Value::make_object(std::move(keys), std::move(items));
        while (true) {
            skip_ws();
            if (pos_ >= text_.size() || text_[pos_] != '"') return std::nullopt;
            auto key = parse_string();
            if (!key || !consume(':')) return std::nullopt;
            auto value = parse_value(depth + 1);
            if (!value) return std::nullopt;
            keys.push_back(std::move(*key));
            items.push_back(std::move(*value));
            if (consume(',')) continue;
            if (consume('}')) break;
            return std::nullopt;
        }
        return Value::make_object(std::move(keys), std::move(items));
    }

    std::optional<Value> parse_array(int depth) {
        ++pos_;  // '['
        std::vector<Value> items;
        if (consume(']')) return Value::make_array(std::move(items));
        while (true) {
            auto value = parse_value(depth + 1);
            if (!value) return std::nullopt;
            items.push_back(std::move(*value));
            if (consume(',')) continue;
            if (consume(']')) break;
            return std::nullopt;
        }
        return Value::make_array(std::move(items));
    }

    std::optional<Value> parse_number() {
        const std::size_t start = pos_;
        if (pos_ < text_.size() && text_[pos_] == '-') ++pos_;
        bool digits = false;
        while (pos_ < text_.size()) {
            const char c = text_[pos_];
            if ((c >= '0' && c <= '9')) {
                digits = true;
                ++pos_;
            } else if (c == '.' || c == 'e' || c == 'E' || c == '+' || c == '-') {
                ++pos_;
            } else {
                break;
            }
        }
        if (!digits) return std::nullopt;
        const std::string token(text_.substr(start, pos_ - start));
        char* end = nullptr;
        const double value = std::strtod(token.c_str(), &end);
        if (end != token.c_str() + token.size()) return std::nullopt;
        return Value::make_number(value);
    }

    static void append_utf8(std::string& out, std::uint32_t cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }

    std::optional<std::uint32_t> parse_hex4() {
        if (pos_ + 4 > text_.size()) return std::nullopt;
        std::uint32_t value = 0;
        const auto* first = text_.data() + pos_;
        const auto [ptr, ec] = std::from_chars(first, first + 4, value, 16);
        if (ec != std::errc{} || ptr != first + 4) return std::nullopt;
        pos_ += 4;
        return value;
    }

    std::optional<std::string> parse_string() {
        ++pos_;  // opening quote
        std::string out;
        while (pos_ < text_.size()) {
            const char c = text_[pos_++];
            if (c == '"') return out;
            if (static_cast<unsigned char>(c) < 0x20) return std::nullopt;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (pos_ >= text_.size()) return std::nullopt;
            const char e = text_[pos_++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    auto cp = parse_hex4();
                    if (!cp) return std::nullopt;
                    std::uint32_t code = *cp;
                    if (code >= 0xD800 && code <= 0xDBFF) {  // high surrogate: expect a low one
                        if (!consume_literal("\\u")) return std::nullopt;
                        auto low = parse_hex4();
                        if (!low || *low < 0xDC00 || *low > 0xDFFF) return std::nullopt;
                        code = 0x10000 + ((code - 0xD800) << 10) + (*low - 0xDC00);
                    } else if (code >= 0xDC00 && code <= 0xDFFF) {
                        return std::nullopt;  // lone low surrogate
                    }
                    append_utf8(out, code);
                    break;
                }
                default: return std::nullopt;
            }
        }
        return std::nullopt;  // unterminated
    }
};

}  // namespace

std::optional<Value> parse(std::string_view text) { return Parser(text).parse_document(); }

}  // namespace vulcan::json

#include "vulcan/source_hints.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <initializer_list>
#include <string>

namespace vulcan {
namespace {

constexpr std::size_t kConstructCount = static_cast<std::size_t>(Construct::NilHandling) + 1;

class Found {
public:
    void add(Construct c) { flags_[static_cast<std::size_t>(c)] = true; }
    [[nodiscard]] std::vector<Construct> list() const {
        std::vector<Construct> out;
        for (std::size_t i = 0; i < kConstructCount; ++i) {
            if (flags_[i]) out.push_back(static_cast<Construct>(i));
        }
        return out;
    }

private:
    std::array<bool, kConstructCount> flags_{};
};

std::string_view trim(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r");
    if (first == std::string_view::npos) return {};
    const auto last = text.find_last_not_of(" \t\r");
    return text.substr(first, last - first + 1);
}

bool has(std::string_view text, std::string_view needle) { return text.find(needle) != std::string_view::npos; }

bool has_any(std::string_view text, std::initializer_list<std::string_view> needles) {
    return std::any_of(needles.begin(), needles.end(), [text](std::string_view n) { return has(text, n); });
}

bool starts_any(std::string_view text, std::initializer_list<std::string_view> prefixes) {
    return std::any_of(prefixes.begin(), prefixes.end(), [text](std::string_view p) { return text.starts_with(p); });
}

bool is_ident(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

/// Whole-word search: `word` not preceded or followed by an identifier character.
bool has_word(std::string_view text, std::string_view word) {
    for (auto pos = text.find(word); pos != std::string_view::npos; pos = text.find(word, pos + 1)) {
        const bool left = pos == 0 || !is_ident(text[pos - 1]);
        const auto end = pos + word.size();
        const bool right = end >= text.size() || !is_ident(text[end]);
        if (left && right) return true;
    }
    return false;
}

enum class Dialect { Python, Ruby };

/// Replaces string-literal contents with spaces (quotes kept) and drops `#`
/// comments, so operators inside strings ("a // b") are not mistaken for code.
/// Interpolated code (Ruby `#{...}`, Python f-string `{...}`) is kept, wrapped
/// in parentheses so it does not look like a dict / block literal.
std::string code_only(std::string_view line, Dialect dialect) {
    std::string out;
    out.reserve(line.size());
    char quote = 0;
    bool fstring = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quote != 0) {
            const bool ruby_interp = dialect == Dialect::Ruby && quote == '"' && c == '#' && i + 1 < line.size() &&
                                     line[i + 1] == '{';
            const bool py_interp = fstring && c == '{' && (i + 1 >= line.size() || line[i + 1] != '{');
            if (ruby_interp || py_interp) {
                std::size_t j = i + (ruby_interp ? 2 : 1);
                int depth = 1;
                out += '(';
                for (; j < line.size(); ++j) {
                    if (line[j] == '{') ++depth;
                    if (line[j] == '}' && --depth == 0) break;
                    out += line[j];
                }
                out += ')';
                i = j;
            } else if (c == '\\' && i + 1 < line.size()) {
                out += "  ";
                ++i;
            } else if (c == quote) {
                quote = 0;
                out += c;
            } else {
                out += ' ';
            }
            continue;
        }
        if (c == '#') break;
        if (c == '"' || c == '\'') {
            quote = c;
            fstring = dialect == Dialect::Python && i > 0 && (line[i - 1] == 'f' || line[i - 1] == 'F') &&
                      (i == 1 || !is_ident(line[i - 2]) || line[i - 2] == 'r' || line[i - 2] == 'R');
        }
        out += c;
    }
    return out;
}

/// True when some `[...]` on the line contains `sep` (e.g. ':' for slices, ".." for ranges).
bool bracket_contains(std::string_view code, std::string_view sep) {
    for (auto open = code.find('['); open != std::string_view::npos; open = code.find('[', open + 1)) {
        const auto close = code.find(']', open);
        if (close == std::string_view::npos) return false;
        if (has(code.substr(open + 1, close - open - 1), sep)) return true;
    }
    return false;
}

/// Brace literal kinds on a line: `{k: v}` (dict) vs `{a, b}` (set).
void scan_braces(std::string_view code, bool& dict, bool& set) {
    for (auto open = code.find('{'); open != std::string_view::npos; open = code.find('{', open + 1)) {
        const auto close = code.find('}', open);
        if (close == std::string_view::npos) return;
        const std::string_view inner = trim(code.substr(open + 1, close - open - 1));
        if (inner.empty() || has(inner, ":")) dict = true;
        else set = true;
    }
}

/// Ruby symbol literal `:name` (not `::`, not a ternary `a ? b : c`, not `key: value`).
bool has_ruby_symbol(std::string_view code) {
    for (auto pos = code.find(':'); pos != std::string_view::npos; pos = code.find(':', pos + 1)) {
        if (pos + 1 >= code.size()) break;
        const char next = code[pos + 1];
        const char prev = pos == 0 ? ' ' : code[pos - 1];
        if (next == ':' || prev == ':') continue;
        if ((std::isalpha(static_cast<unsigned char>(next)) != 0 || next == '_') &&
            (prev == ' ' || prev == '(' || prev == '[' || prev == ',' || prev == '&' || prev == '{')) {
            return true;
        }
    }
    return false;
}

template <typename Fn>
void for_each_line(std::string_view source, Fn&& fn) {
    std::size_t pos = 0;
    while (pos <= source.size()) {
        const auto nl = source.find('\n', pos);
        const auto raw = source.substr(pos, nl == std::string_view::npos ? std::string_view::npos : nl - pos);
        pos = (nl == std::string_view::npos) ? source.size() + 1 : nl + 1;
        fn(trim(raw));
    }
}

std::size_t count(std::string_view text, std::string_view needle) {
    std::size_t n = 0;
    for (auto p = text.find(needle); p != std::string_view::npos; p = text.find(needle, p + needle.size())) ++n;
    return n;
}

}  // namespace

std::vector<Construct> scan_python_constructs(std::string_view source) {
    Found found;
    bool in_docstring = false;
    for_each_line(source, [&](std::string_view raw) {
        const std::size_t triples = count(raw, "\"\"\"") + count(raw, "'''");
        if (in_docstring) {
            if (triples % 2 == 1) in_docstring = false;
            return;
        }
        if (triples % 2 == 1) in_docstring = true;
        const std::string code_str = code_only(raw, Dialect::Python);
        const std::string_view code = trim(code_str);
        if (trim(code).empty()) return;

        if (has(code, "//")) found.add(Construct::FloorDivision);
        if (has_any(code, {" % ", "%="})) found.add(Construct::Modulo);
        if (has(code, "[-")) found.add(Construct::NegativeIndexing);
        if (bracket_contains(code, ":")) found.add(Construct::Slicing);
        if (has(code, " for ") && has(code, " in ") && !code.starts_with("for ") && !code.starts_with("async for ")) {
            found.add(Construct::Comprehension);
        }
        if (has_word(code, "yield")) found.add(Construct::Generator);
        bool dict = false;
        bool set = false;
        scan_braces(code, dict, set);
        if (dict || has_any(code, {"dict(", "dict[", "Dict[", ".items()", ".get(", ".keys()", ".values()",
                                   "defaultdict", "Counter("})) {
            found.add(Construct::Dictionary);
        }
        if (set || has_any(code, {"set(", "set[", "Set[", "frozenset(", ".add("})) found.add(Construct::Set);
        if (has_any(code, {".split(", ".join(", ".strip(", ".lower(", ".upper(", ".replace(", ".startswith(",
                           ".endswith(", ".format(", ".find(", "str("}) ||
            has_any(raw, {"f\"", "f'"})) {
            found.add(Construct::StringOps);
        }
        if (has_any(code, {"sorted(", ".sort("})) found.add(Construct::Sorting);
        if (starts_any(code, {"try:", "except", "raise ", "finally:"})) found.add(Construct::Exceptions);
        if (code.starts_with("class ")) found.add(Construct::Classes);
        if (has_any(code, {"**", "pow(", "factorial("})) found.add(Construct::LargeIntegers);
        if (has_word(code, "lambda")) found.add(Construct::Lambdas);
        if (has_any(code, {"enumerate(", "zip("})) found.add(Construct::EachIterator);
        if (has_any(code, {"map(", "filter("})) found.add(Construct::MapSelect);
        if (has_any(code, {"sum(", "reduce("})) found.add(Construct::InjectReduce);
        if (has(code, "range(")) found.add(Construct::Ranges);
        if (has_any(code, {"@property", ".setter"})) found.add(Construct::Accessors);
        if (has_word(code, "None") || has(code, "Optional[")) found.add(Construct::NilHandling);
    });
    return found.list();
}

std::vector<Construct> scan_ruby_constructs(std::string_view source) {
    Found found;
    bool in_block_comment = false;
    for_each_line(source, [&](std::string_view raw) {
        if (raw.starts_with("=begin")) in_block_comment = true;
        if (in_block_comment) {
            if (raw.starts_with("=end")) in_block_comment = false;
            return;
        }
        const std::string code_str = code_only(raw, Dialect::Ruby);
        const std::string_view code = trim(code_str);
        if (trim(code).empty()) return;

        if (has_any(code, {" / ", "/=", ".div(", ".fdiv("})) found.add(Construct::FloorDivision);
        if (has_any(code, {" % ", "%=", ".modulo(", ".divmod("})) found.add(Construct::Modulo);
        if (has(code, "[-")) found.add(Construct::NegativeIndexing);
        if (bracket_contains(code, "..") || has_any(code, {".slice(", ".take(", ".drop(", ".first(", ".last("})) {
            found.add(Construct::Slicing);
        }
        if (has_word(code, "yield") || has(code, "block_given?") || has(code, "Enumerator")) {
            found.add(Construct::Generator);
        }
        if (has_any(code, {"=>", "Hash.new", ".each_pair", ".keys", ".values", ".fetch(", ".key?(", "{}"})) {
            found.add(Construct::Dictionary);
        }
        if (has_any(code, {"Set.new", ".to_set", "Set["}) || has(raw, "require 'set'") || has(raw, "require \"set\"")) {
            found.add(Construct::Set);
        }
        if (has(raw, "#{") || has_any(code, {".split", ".join", ".strip", ".upcase", ".downcase", ".gsub", ".sub(",
                                              ".ljust", ".rjust", ".center", "format(", "sprintf", ".to_s"})) {
            found.add(Construct::StringOps);
        }
        if (has_any(code, {".sort", ".min_by", ".max_by"})) found.add(Construct::Sorting);
        if (has_word(code, "raise") || has_word(code, "rescue") || has_word(code, "ensure") || code == "begin") {
            found.add(Construct::Exceptions);
        }
        if (code.starts_with("class ")) found.add(Construct::Classes);
        if (has_any(code, {"**", ".pow("})) found.add(Construct::LargeIntegers);
        if (has_word(code, "lambda") || has(code, "->") || has_word(code, "proc") || has(code, "Proc.new")) {
            found.add(Construct::Lambdas);
        }
        if (has(code, " do |") || code.ends_with(" do") || has_any(code, {"{ |", "{|"})) found.add(Construct::Blocks);
        if (has_any(code, {".each", ".times", ".upto", ".downto", ".step", "loop do"})) {
            found.add(Construct::EachIterator);
        }
        if (has_any(code, {".map", ".collect", ".select", ".filter", ".reject", ".find", ".detect", ".partition",
                           ".group_by", ".flat_map"})) {
            found.add(Construct::MapSelect);
        }
        if (has_any(code, {".inject", ".reduce", ".sum", ".each_with_object"})) found.add(Construct::InjectReduce);
        if (has_ruby_symbol(code)) found.add(Construct::Symbols);
        if (has(code, "..")) found.add(Construct::Ranges);
        if (has_any(code, {"attr_reader", "attr_accessor", "attr_writer"})) found.add(Construct::Accessors);
        if (starts_any(code, {"module ", "include ", "extend ", "prepend "})) found.add(Construct::Mixins);
        if (has_word(code, "nil") || has_any(code, {"&.", ".nil?", "||="})) found.add(Construct::NilHandling);
    });
    return found.list();
}

std::vector<Construct> scan_constructs(SourceLanguage language, std::string_view source) {
    switch (language) {
        case SourceLanguage::Python: return scan_python_constructs(source);
        case SourceLanguage::Ruby: return scan_ruby_constructs(source);
        case SourceLanguage::Assembly:
        case SourceLanguage::Auto: break;
    }
    return {};
}

}  // namespace vulcan

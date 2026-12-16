// Ruby -> C++20 translation profile.
#include "vulcan/language_profiles.hpp"

namespace vulcan {
namespace {

// Note: keep every raw string literal well below MSVC's 16 KB literal limit.
constexpr std::string_view kGuidance = R"(Ruby -> C++20 profile:

Types
- Infer one concrete static type per variable, parameter, instance variable and return value from literals and usage. `Integer` -> `std::int64_t` (comment where Bignum growth is possible); `Float` -> `double`; `String` -> `std::string` (`std::string_view` for read-only parameters); `true`/`false` -> `bool`; `nil` -> `std::optional<T>`.
- Symbols: a closed set of symbols used as tags or states (`:deposit`, `:withdraw`) -> an `enum class` with a `to_string` / `operator<<` that prints the symbol name; symbols used as open-ended names or hash keys -> `std::string` / `std::string_view` constants. `sym.to_s` must print the bare name, `sym.inspect` prints `:name`.
- `Struct.new(:a, :b)` and hashes with a fixed set of symbol keys (`{ name: "x", qty: 2 }`) -> a named struct with typed fields. Methods returning heterogeneous arrays (`[total, names]`) -> a named struct.
- Values that genuinely change type -> `std::variant`; never `std::any`.

Collections
- `Array` -> `std::vector<T>`; `Hash` -> `std::unordered_map<K, V>`; `Set` -> `std::unordered_set<T>` (`std::set` when iterated in sorted order).
- Ruby hashes preserve insertion order: whenever a hash is iterated (`each`, `map`, `keys`, `values`, `to_a`) or printed, keep key order explicitly (a `std::vector<K>` beside the map, or `std::vector<std::pair<K, V>>`). `Hash.new(0)` / `Hash.new { |h, k| h[k] = [] }` -> value-initialised `operator[]` access plus key-order tracking; `fetch(k)` raises KeyError -> `.at(k)`; `fetch(k, default)` / `h[k]` returning nil -> `find` with a default or `std::optional`; `key?` -> `contains`.
- Ranges: `(a..b)` includes `b`, `(a...b)` excludes it -> counted `for` loops or `std::views::iota(a, b + 1)`; `step`, `upto`, `downto`, `times` -> counted loops.

Blocks and iterators
- Blocks, procs and lambdas -> C++ lambdas with explicit captures; `yield` inside a method -> a template or `std::function` parameter invoked by the method; `block_given?` -> an overload or optional callback; `enum_for` / external enumerators -> return a `std::vector` of the yielded values.
- `each` -> range-based `for`; `each_with_index` -> indexed loop; `each_with_object(acc)` -> loop mutating a local accumulator; `each_pair` -> loop over the key order.
- `map`/`collect` -> `std::ranges::transform` or a loop building a new vector (with `reserve`); `select`/`filter` and `reject` -> `std::ranges::copy_if` / `std::erase_if` on a copy; `find`/`detect` -> `std::ranges::find_if` returning `std::optional`; `any?`/`all?`/`none?`/`count` -> the matching `<algorithm>`; `partition`, `group_by` (ordered by first occurrence), `tally`, `uniq` (keeps first occurrence order), `zip`, `flat_map` -> explicit loops that preserve Ruby's ordering.
- `inject`/`reduce`: with a seed -> `std::accumulate(begin, end, seed, op)`; WITHOUT a seed the first element is the seed and an empty collection returns `nil` -> check `.empty()` and use `std::optional`. `inject(:+)`/`inject(:*)` -> `std::plus<>` / `std::multiplies<>`; `sum` -> `std::accumulate` with 0 (empty sum is 0). `min`/`max` on an empty array return nil.
- `sort` (uses `<=>`), `sort_by` (stable in practice for output: use `std::stable_sort`), `min_by`/`max_by` (first match wins on ties), `reverse` -> `<algorithm>` equivalents; multi-key `sort_by { [-v, k] }` -> a comparator over `std::tuple`.
- `&:method` (symbol to proc) -> a lambda calling that method (`&:even?` -> `[](std::int64_t n) { return n % 2 == 0; }`; `&:upcase` -> uppercase copy).

Numeric and string semantics
- Integer `/` and `%` floor toward negative infinity (`-7 / 2 == -4`, `-7 % 2 == 1`, `7 % -2 == -1`) whereas C++ truncates: use floor_div / floor_mod helpers when operands may be negative. Integer / Float mixes give Float. `Integer#pow`/`**` -> integer loops.
- `puts` prints each argument (and each element of an array argument, flattened) on its own line and adds a newline unless the string already ends with one; `puts nil` / `puts []` print an empty line; `print` adds nothing; `p x` prints `x.inspect` and a newline. `inspect` forms: strings in double quotes `"a"`, arrays `[1, "a", :b]`, hashes `{"k"=>1}` (Ruby < 3.4) / `{"k" => 1}` (3.4+, match the version implied by the program), `nil`.
- String interpolation `"#{expr}"` -> stream insertion or `std::to_string`; `ljust`/`rjust`/`center` -> `<iomanip>` (`std::setw` with `std::left`/`std::right`) or explicit padding; `format`/`sprintf` -> `<iomanip>` with identical output; `upcase`/`downcase`/`capitalize`, `split` (no argument: whitespace runs, drops empties), `join`, `gsub`/`sub`, `strip`, `chars`, `reverse` must match Ruby byte for byte.
- Truthiness: only `nil` and `false` are falsy; `0`, `""` and `[]` are truthy. `x || default` -> `value_or`; `&.` -> `if (x)` / `std::optional::transform`-style checks (`transform` is C++23, write the check explicitly).

Program structure
- Classes -> classes with constructors from `initialize` (default arguments map to C++ default arguments); instance variables -> private members; `attr_reader` -> const getter, `attr_writer`/`attr_accessor` -> getter + setter; `to_s` -> `operator<<`; `<=>` with `include Comparable` -> `operator<=>` (and `operator==`); method chaining that returns `self` -> return `*this` by reference.
- Modules used as namespaces -> `namespace`; mixins -> composition, CRTP or free function templates; `module_function` -> free functions; constants -> `constexpr` / `const`.
- `raise` / `rescue` / `ensure` -> throw / catch / RAII guards; `ArgumentError` -> `std::invalid_argument`, `KeyError`/`IndexError` -> `std::out_of_range`, `RuntimeError` -> `std::runtime_error`; `e.message` -> `e.what()`.
- Top-level script statements become the body of `main()`; `exit(n)` -> `return n;`.)";

constexpr std::string_view kExampleSource = R"(Order = Struct.new(:customer, :qty, :price)

def summarize(orders)
  totals = Hash.new(0)
  orders.each { |o| totals[o.customer] += o.qty * o.price }
  big = totals.select { |_, v| v > 100 }.keys
  [totals.values.inject(0) { |acc, v| acc + v }, big.map(&:upcase)]
end)";

constexpr std::string_view kExampleCpp = R"(#include <algorithm>
#include <cctype>
#include <cstdint>
#include <numeric>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct Order {  // Struct.new(:customer, :qty, :price)
    std::string customer;
    std::int64_t qty = 0;
    std::int64_t price = 0;
};

struct Summary {  // [total, big.map(&:upcase)]
    std::int64_t total = 0;
    std::vector<std::string> big_customers;
};

[[nodiscard]] Summary summarize(const std::vector<Order>& orders) {
    std::unordered_map<std::string, std::int64_t> totals;  // Hash.new(0)
    std::vector<std::string> key_order;                     // Hash iterates in insertion order
    for (const Order& o : orders) {                         // orders.each { |o| ... }
        if (!totals.contains(o.customer)) key_order.push_back(o.customer);
        totals[o.customer] += o.qty * o.price;
    }
    Summary s;
    s.total = std::accumulate(key_order.begin(), key_order.end(), std::int64_t{0},  // inject(0)
                              [&](std::int64_t acc, const std::string& k) { return acc + totals.at(k); });
    for (const std::string& k : key_order) {  // select { |_, v| v > 100 }.keys
        if (totals.at(k) <= 100) continue;
        std::string upper = k;  // map(&:upcase)
        std::ranges::transform(upper, upper.begin(),
                               [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        s.big_customers.push_back(std::move(upper));
    }
    return s;
})";

}  // namespace

LanguageProfile ruby_profile() noexcept {
    return {"Ruby -> C++20 profile", kGuidance, {}, {kExampleSource, kExampleCpp}};
}

std::string_view ruby_construct_note(Construct construct) noexcept {
    switch (construct) {
        case Construct::FloorDivision:
            return "Integer `/` floors toward negative infinity: use a floor_div helper whenever an operand can be negative.";
        case Construct::Modulo:
            return "Integer `%` takes the sign of the divisor (`-7 % 2 == 1`): use a floor_mod helper for possibly negative operands.";
        case Construct::NegativeIndexing:
            return "`arr[-1]` is the last element and out-of-range reads return nil: bounds-check and use `std::optional` where nil can escape.";
        case Construct::Slicing:
            return "`arr[a..b]`, `first(n)`, `last(n)`, `take`/`drop` clamp to the array size and never fail.";
        case Construct::Generator:
            return "`yield`/`block_given?`/`enum_for` -> a callback parameter, or return the yielded values as a `std::vector`.";
        case Construct::Dictionary:
            return "Hashes keep insertion order: track key order next to the `std::unordered_map`; `Hash.new(default)` -> value-initialised access; `fetch` raises KeyError.";
        case Construct::Set:
            return "`Set` -> `std::unordered_set`, but preserve Ruby's insertion order when the set is printed or iterated.";
        case Construct::StringOps:
            return "Interpolation, `ljust`/`rjust`, `join` and `inspect` must produce byte-identical text.";
        case Construct::Sorting:
            return "`sort`/`sort_by`/`min_by`/`max_by` -> `<algorithm>` with `std::stable_sort`; multi-key `sort_by { [a, b] }` -> tuple comparison.";
        case Construct::Exceptions:
            return "`raise`/`rescue`/`ensure` -> exceptions derived from `std::exception` and RAII; `e.message` -> `what()`.";
        case Construct::Classes:
            return "`initialize` -> constructor, instance variables -> private members, `to_s` -> `operator<<`, `<=>` -> `operator<=>`.";
        case Construct::LargeIntegers:
            return "`**` can exceed 64 bits (Ruby promotes to Bignum): use integer loops and note possible overflow.";
        case Construct::Lambdas:
            return "`lambda`/`proc`/`->` -> C++ lambdas with explicit captures.";
        case Construct::Blocks:
            return "Blocks -> lambdas or inline loop bodies; `break`/`next` inside blocks -> `break`/`continue` in the loop.";
        case Construct::EachIterator:
            return "`each`/`each_with_index`/`times`/`upto`/`step` -> range-based or counted `for` loops.";
        case Construct::MapSelect:
            return "`map`/`select`/`reject`/`find`/`group_by` -> `<algorithm>`/`<ranges>` or loops that preserve element order; `find` returns nil when nothing matches.";
        case Construct::InjectReduce:
            return "`inject`/`reduce` without a seed returns nil on empty input and uses the first element as the seed; with a seed -> `std::accumulate`; `sum` of empty is 0.";
        case Construct::Symbols:
            return "Symbols used as tags -> `enum class` with a name printer; symbol hash keys -> struct fields or string keys; `&:name` -> a lambda.";
        case Construct::Ranges:
            return "`a..b` includes `b`, `a...b` excludes it.";
        case Construct::Accessors:
            return "`attr_reader` -> const getter, `attr_writer`/`attr_accessor` -> getter + setter.";
        case Construct::Mixins:
            return "Modules -> namespaces; mixins (`include Comparable`, `Enumerable`) -> operators, templates or composition.";
        case Construct::NilHandling:
            return "`nil` -> `std::optional`; only nil and false are falsy (0 and \"\" are truthy); `&.` and `||` defaults need explicit checks.";
        case Construct::Comprehension:
            break;
    }
    return {};
}

}  // namespace vulcan

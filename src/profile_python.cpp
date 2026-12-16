// Python -> C++20 translation profile.
#include "vulcan/language_profiles.hpp"

namespace vulcan {
namespace {

// Note: keep every raw string literal well below MSVC's 16 KB literal limit.
constexpr std::string_view kGuidance = R"(Python -> C++20 profile:

Static type inference
- Infer exactly one concrete static type for every variable, parameter, attribute and return value from literals, operations, call sites and annotations. Honour type hints (`list[int]`, `dict[str, float]`, `Optional[T]`, `tuple[int, str]`) when present.
- Scalars: `int` -> `std::int64_t` (add a comment if values can exceed 64 bits, e.g. `**`, factorials, Fibonacci); `float` -> `double`; `bool` -> `bool`; `str` -> `std::string` (take `std::string_view` for read-only parameters); `bytes` -> `std::vector<std::uint8_t>`; `None` -> `std::optional<T>` / `std::nullopt`.
- Use `std::variant` only for values that genuinely hold several types; never `std::any` or `void*`. Mixed-type return tuples become a named struct.
- Pass containers and strings by `const&`, return by value; give helper functions `[[nodiscard]]`; mark functions that cannot throw `noexcept`.

Collections
- `list` -> `std::vector<T>`; `tuple` -> `std::pair` / `std::tuple` or a small named struct; `set`/`frozenset` -> `std::unordered_set<T>` (`std::set<T>` when the program iterates it in sorted order); `dict` -> `std::unordered_map<K, V>`.
- Python dicts preserve insertion order. Whenever a dict is iterated or printed, keep the insertion order explicitly (a `std::vector<K>` of keys next to the map, or a `std::vector<std::pair<K, V>>` for small dicts). Never let `std::unordered_map` iteration order leak into output.
- `d[k]` on a missing key raises KeyError -> `.at(k)`; `d.get(k, default)` -> `find` with a default; `d.setdefault(k, [])` -> `try_emplace`; `k in d` -> `contains(k)` (C++20); `collections.Counter` / `defaultdict` -> a map with value-initialised defaults plus key order; `deque` -> `std::deque`; `heapq` -> `std::priority_queue` with `std::greater` for a min-heap.
- Comprehensions and generator expressions -> a loop with `reserve`, or `std::views::filter` / `std::views::transform` collected into a container; `sum`/`min`/`max`/`any`/`all`/`len` -> `std::accumulate` / `std::ranges::min_element` / `max_element` / `any_of` / `all_of` / `.size()`.
- Set algebra `&`, `|`, `-` -> build the result with loops or `std::set_intersection` etc. on sorted data; membership `in` -> `contains`.

Edge cases that must be preserved exactly
- Empty inputs: `max([])` / `min([])` raise ValueError, `sum([])` is 0, `"".split()` is `[]`, `[][0]` raises IndexError, `max(xs, default=d)` returns d. Check `.empty()` before `front()`, `back()`, `*max_element`, division by `len`, or indexing, and throw `std::invalid_argument` / `std::out_of_range` exactly where Python would raise.
- Integer division and modulo floor toward negative infinity (`-7 // 2 == -4`, `-7 % 2 == 1`, `7 % -2 == -1`) whereas C++ `/` and `%` truncate toward zero. Use `floor_div` / `floor_mod` helpers whenever an operand can be negative. `/` is always true division -> `double`. Integer `**` -> an integer power loop (not `std::pow`). `round()` rounds half to even.
- Negative indexing: `xs[-1]` is the last element -> `xs[xs.size() - 1]` after an emptiness check; computed indices need a `py_index(i, size)` helper that adds `size` to negatives and bounds-checks.
- Slicing never fails: `xs[a:b]`, `xs[a:]`, `xs[:b]`, `xs[::k]`, `xs[::-1]`, `s[-3:]` clamp out-of-range bounds and may be empty. Implement with a clamped `slice(xs, start, stop, step)` helper or iterator ranges; `[::-1]` -> reverse iterators.
- Strings: `split()` with no argument splits on runs of whitespace and drops empty fields, `split(",")` keeps empty fields; `strip`, `join`, `replace` (all occurrences), `startswith`, `endswith`, `find` (-1 when missing), `count`, `upper`/`lower`/`capitalize`/`title`, `in` substring test, `*` repetition. Indexing assumes ASCII text unless the program clearly handles Unicode.
- Output: `print(a, b)` separates with one space and ends with a newline (`sep=`, `end=` change that); containers print in repr form: `[1, 2]`, `['a', 'b']` (single-quoted strings), `(1, 2)`, `{'k': 1}`, `{1, 2}`, `True`/`False`/`None`. Floats print in shortest round-trip form (`0.1`, `2.5`, `3.0`, `1e-05`); f-string specs (`:>8`, `:<10`, `:6.2f`, `:,`, `:x`) map to `<iomanip>` manipulators with byte-identical output.
- Truthiness: empty containers/strings, `0`, `0.0` and `None` are false -> explicit `.empty()`, `== 0`, `.has_value()` tests.
- Sorting: `sorted` / `list.sort` are stable -> `std::stable_sort` / `std::ranges::stable_sort`; `key=` -> a projection or comparator on the key; `reverse=True` keeps equal elements in original order (compare with `>` on the key, do not sort then reverse).

Program structure
- Classes -> classes/structs with constructors; `@dataclass` -> an aggregate struct (with defaulted `operator==` if compared); `@property` -> const getter; `__str__`/`__repr__` -> `operator<<`; `__eq__`/`__lt__` -> `operator==` / `operator<=>`; inheritance -> `virtual` functions with `override` and a virtual destructor.
- Exceptions -> types derived from `std::exception` (usually `std::runtime_error`); `try/except E` -> `catch (const E&)`; `finally` and `with` -> RAII scope objects.
- Generators (`yield`) -> a function returning `std::vector` when the sequence is finite and small, otherwise a small iterator class; closures -> lambdas with explicit captures.
- Module-level statements and the `if __name__ == "__main__":` block become `main()`; `sys.exit(n)` -> `return n;` from `main`.)";

constexpr std::string_view kExampleSource = R"(def bucket_report(values):
    if not values:
        return []
    buckets = {}
    for v in values:
        key = v // 10
        buckets[key] = buckets.get(key, 0) + 1
    return [f"{k}:{n}" for k, n in buckets.items()] + [str(values[-1])])";

constexpr std::string_view kExampleCpp = R"(#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

[[nodiscard]] constexpr std::int64_t floor_div(std::int64_t a, std::int64_t b) noexcept {
    const std::int64_t q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;  // Python `//` floors
}

[[nodiscard]] std::vector<std::string> bucket_report(const std::vector<std::int64_t>& values) {
    if (values.empty()) return {};  // `if not values`
    std::unordered_map<std::int64_t, std::int64_t> buckets;
    std::vector<std::int64_t> key_order;  // dict iteration follows insertion order
    for (const std::int64_t v : values) {
        const std::int64_t key = floor_div(v, 10);
        if (!buckets.contains(key)) key_order.push_back(key);
        ++buckets[key];
    }
    std::vector<std::string> report;
    report.reserve(key_order.size() + 1);
    for (const std::int64_t k : key_order) report.push_back(std::to_string(k) + ":" + std::to_string(buckets.at(k)));
    report.push_back(std::to_string(values.back()));  // values[-1]
    return report;
})";

}  // namespace

LanguageProfile python_profile() noexcept {
    return {"Python -> C++20 profile", kGuidance, {}, {kExampleSource, kExampleCpp}};
}

std::string_view python_construct_note(Construct construct) noexcept {
    switch (construct) {
        case Construct::FloorDivision:
            return "`//` floors toward negative infinity: use a floor_div helper whenever an operand can be negative.";
        case Construct::Modulo:
            return "`%` takes the sign of the divisor (`-7 % 2 == 1`): use a floor_mod helper for possibly negative operands; `\"%s\" % x` formatting is string formatting, not modulo.";
        case Construct::NegativeIndexing:
            return "Negative indices count from the end: check emptiness, then index with `size() - k`.";
        case Construct::Slicing:
            return "Slices clamp out-of-range bounds and support steps (`[::-1]`, `[::2]`): use a clamped slice helper or reverse iterators.";
        case Construct::Comprehension:
            return "Comprehensions -> loops with `reserve` (or ranges views collected into a container), preserving element order.";
        case Construct::Generator:
            return "Generators (`yield`) -> return a `std::vector` of the produced values (or an iterator class if unbounded); an empty generator yields an empty sequence.";
        case Construct::Dictionary:
            return "dicts keep insertion order: track key order next to the `std::unordered_map` wherever the dict is iterated or printed; missing keys raise KeyError (`.at`).";
        case Construct::Set:
            return "sets -> `std::unordered_set`; sort before printing or iterating when output depends on order; set algebra (`&`, `|`, `-`) needs explicit loops or sorted-range algorithms.";
        case Construct::StringOps:
            return "String methods and f-string format specs must produce byte-identical text (`split()` vs `split(\",\")`, `:>8`, `:.2f`).";
        case Construct::Sorting:
            return "`sorted`/`sort` are stable, including with `reverse=True`: use `std::stable_sort` with a key comparator.";
        case Construct::Exceptions:
            return "Map Python exceptions to `std::exception` subclasses and keep the same raise points, including errors on empty inputs.";
        case Construct::Classes:
            return "Classes -> classes/structs with constructors, `operator<<` for `__str__`/`__repr__`, and `operator<=>` for ordering dunders.";
        case Construct::LargeIntegers:
            return "`**` and other growth can overflow 64 bits: use integer loops for powers and note (or guard) possible overflow instead of using `std::pow`.";
        case Construct::Lambdas:
            return "Lambdas -> C++ lambdas with explicit captures; `key=lambda` -> a projection in the comparator.";
        case Construct::EachIterator:
            return "`enumerate`/`zip` -> index-based loops (zip stops at the shorter sequence).";
        case Construct::MapSelect:
            return "`map`/`filter` -> `std::views::transform` / `std::views::filter` or plain loops collected into a vector.";
        case Construct::InjectReduce:
            return "`sum`/`reduce` -> `std::accumulate` with an explicitly typed initial value (`std::int64_t{0}` or `0.0`); `sum([])` is 0.";
        case Construct::Ranges:
            return "`range(a, b, step)` excludes `b`, may be empty, and supports negative steps.";
        case Construct::Accessors:
            return "`@property` -> const getter (and setter for `.setter`).";
        case Construct::NilHandling:
            return "`None`/`Optional` -> `std::optional`; printing None prints `None`.";
        case Construct::Blocks:
        case Construct::Symbols:
        case Construct::Mixins:
            break;
    }
    return {};
}

}  // namespace vulcan

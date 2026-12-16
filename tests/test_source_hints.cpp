#include "test_framework.hpp"
#include "vulcan/source_hints.hpp"

#include <algorithm>

using namespace vulcan;

namespace {

bool has(const std::vector<Construct>& list, Construct c) {
    return std::find(list.begin(), list.end(), c) != list.end();
}

}  // namespace

TEST_CASE("python scan finds edge-case constructs") {
    constexpr const char* src = R"(from typing import Optional
class Box:
    @property
    def size(self):
        return 1

def f(xs: list[int]) -> Optional[int]:
    if not xs:
        return None
    seen = {x for x in xs}
    table = {"a": 1}
    try:
        print(xs[-1], xs[1:3], xs[::-1], -7 // 2, -7 % 2, 2 ** 70)
    except IndexError:
        raise
    for i, x in enumerate(sorted(xs, key=lambda v: -v)):
        yield sum(xs) + i
    return " ".join(str(x) for x in range(3))
)";
    const auto found = scan_python_constructs(src);
    for (const Construct c : {Construct::FloorDivision, Construct::Modulo, Construct::NegativeIndexing,
                              Construct::Slicing, Construct::Comprehension, Construct::Generator,
                              Construct::Dictionary, Construct::Set, Construct::StringOps, Construct::Sorting,
                              Construct::Exceptions, Construct::Classes, Construct::LargeIntegers,
                              Construct::Lambdas, Construct::EachIterator, Construct::InjectReduce,
                              Construct::Ranges, Construct::Accessors, Construct::NilHandling}) {
        CHECK(has(found, c));
    }
    CHECK(!has(found, Construct::Blocks));
    CHECK(std::is_sorted(found.begin(), found.end()));
}

TEST_CASE("python scan ignores strings, comments and docstrings") {
    constexpr const char* src = "\"\"\"Docs mention a // b and xs[-1].\n"
                                "More docs: lambda, yield.\n\"\"\"\n"
                                "url = \"http://example.com\"  # also // here\n"
                                "print(url)\n";
    const auto found = scan_python_constructs(src);
    CHECK(!has(found, Construct::FloorDivision));
    CHECK(!has(found, Construct::NegativeIndexing));
    CHECK(!has(found, Construct::Lambdas));
    CHECK(!has(found, Construct::Generator));
}

TEST_CASE("python scan sees code inside f-string braces") {
    const auto found = scan_python_constructs("print(f\"{total // count:>5}\")\n");
    CHECK(has(found, Construct::FloorDivision));
    CHECK(has(found, Construct::StringOps));
    CHECK(!has(found, Construct::Dictionary));  // the format spec colon is not a dict literal
}

TEST_CASE("ruby scan finds blocks, iterators, hashes and symbols") {
    constexpr const char* src = R"(require 'set'
module Shapes
  class Square
    include Comparable
    attr_reader :side
    def initialize(side) = @side = side
  end
end
totals = Hash.new(0)
[1, 2, 3].each_with_index do |n, i|
  totals[:even] += n if n.even?
end
doubled = (1..5).map { |n| n * 2 }.select(&:even?)
sum = doubled.inject(0) { |acc, n| acc + n }
puts "#{sum / 2} #{doubled[-1]} #{doubled[1..2]}"
name = nil
puts name&.upcase
begin
  raise ArgumentError, "bad"
rescue ArgumentError => e
  puts e.message
end
)";
    const auto found = scan_ruby_constructs(src);
    for (const Construct c : {Construct::Blocks, Construct::EachIterator, Construct::MapSelect,
                              Construct::InjectReduce, Construct::Symbols, Construct::Dictionary,
                              Construct::Set, Construct::Ranges, Construct::Classes, Construct::Accessors,
                              Construct::Mixins, Construct::NilHandling, Construct::Exceptions,
                              Construct::StringOps, Construct::FloorDivision, Construct::NegativeIndexing,
                              Construct::Slicing}) {
        CHECK(has(found, c));
    }
    CHECK(!has(found, Construct::Comprehension));
}

TEST_CASE("ruby scan does not treat ternaries or scope operators as symbols") {
    const auto found = scan_ruby_constructs("x = a ? b : c\ny = Math::PI\n");
    CHECK(!has(found, Construct::Symbols));
}

TEST_CASE("scan_constructs dispatches by language") {
    CHECK(!scan_constructs(SourceLanguage::Python, "x = 7 // 2\n").empty());
    CHECK(!scan_constructs(SourceLanguage::Ruby, "[1].each { |x| puts x }\n").empty());
    CHECK(scan_constructs(SourceLanguage::Assembly, "x = 7 // 2\n").empty());
    CHECK(scan_constructs(SourceLanguage::Auto, "x = 7 // 2\n").empty());
}

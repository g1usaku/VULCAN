#!/usr/bin/env python3
"""Inventory and analytics report for the Python -> C++20 profile.

Exercises: classes/dataclasses, static type inference, list/dict/set mapping,
comprehensions, generators, stable sorting, string operations and the edge
cases C++ gets wrong by default (floor division and modulo with negative
operands, negative indexing, slicing, empty inputs, None).
"""

from dataclasses import dataclass
from typing import Optional


@dataclass
class Item:
    name: str
    price: float
    quantity: int

    def total(self) -> float:
        return self.price * self.quantity


def fizzbuzz(n: int) -> str:
    if n % 15 == 0:
        return "FizzBuzz"
    if n % 3 == 0:
        return "Fizz"
    if n % 5 == 0:
        return "Buzz"
    return str(n)


def word_frequencies(text: str) -> dict[str, int]:
    counts: dict[str, int] = {}
    for word in text.lower().split():
        counts[word] = counts.get(word, 0) + 1
    return counts


def safe_max(values: list[int]) -> Optional[int]:
    if not values:
        return None
    return max(values)


def running_totals(values: list[int]):
    total = 0
    for v in values:
        total += v
        yield total


def bucketize(values: list[int], width: int) -> dict[int, list[int]]:
    buckets: dict[int, list[int]] = {}
    for v in values:
        buckets.setdefault(v // width, []).append(v)
    return buckets


def main() -> None:
    inventory = [
        Item("widget", 2.50, 10),
        Item("gadget", 12.00, 3),
        Item("doohickey", 0.75, 40),
        Item("gizmo", 25.00, 1),
    ]
    for item in sorted(inventory, key=lambda i: i.total(), reverse=True):
        print(f"{item.name:<10} {item.quantity:>3} x {item.price:6.2f} = {item.total():8.2f}")
    print(f"Grand total: {sum(i.total() for i in inventory):.2f}")

    print(" ".join(fizzbuzz(n) for n in range(1, 16)))

    freq = word_frequencies("the quick brown fox jumps over the lazy dog the end")
    for word, count in freq.items():
        if count > 1:
            print(f"{word}: {count}")

    squares = [n * n for n in range(10) if n % 2 == 0]
    print(squares)

    # Integer division and modulo floor toward negative infinity.
    pairs = [(7, 2), (-7, 2), (7, -2), (-7, -2)]
    print([(a // b, a % b) for a, b in pairs])
    print(bucketize([-15, -3, 0, 4, 9, 12, 27], 10))

    # Negative indexing and slicing (out-of-range slices clamp, never fail).
    data = [3, 1, 4, 1, 5, 9, 2, 6]
    print(data[-1], data[-3], data[1:4], data[::-1], data[::3], data[5:100], data[-100:2])
    text = "Hello, World"
    print(text[::-1], text[-5:], text[:5].upper(), text.lower().count("l"))

    # Empty inputs.
    empty: list[int] = []
    print(safe_max(empty), safe_max(data), sum(empty), "".split(), len(" a  b ".split()))
    print(list(running_totals(empty)), list(running_totals(data[:4])))

    # Sets: membership, union/intersection, sorted output.
    seen = set(data)
    primes = {2, 3, 5, 7}
    print(sorted(seen & primes), sorted(seen - primes), 4 in seen, 8 in seen)

    # Stable sort by a key: ties keep their original order.
    words = ["pear", "fig", "apple", "kiwi", "plum", "date"]
    print(sorted(words, key=len))
    print(", ".join(w.capitalize() for w in words if "p" in w))


if __name__ == "__main__":
    main()

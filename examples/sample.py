#!/usr/bin/env python3
"""Inventory report: exercises classes, lists, dicts, comprehensions and f-strings."""

from dataclasses import dataclass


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


def main() -> None:
    inventory = [
        Item("widget", 2.50, 10),
        Item("gadget", 12.00, 3),
        Item("doohickey", 0.75, 40),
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


if __name__ == "__main__":
    main()

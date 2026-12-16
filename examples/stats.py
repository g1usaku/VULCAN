#!/usr/bin/env python3
"""Reads whitespace-separated integers from stdin and prints simple statistics.

A small stdin-driven program for Stage 3 behavioural verification: the empty
input, negative numbers (floor division / modulo) and the exit status are the
places a naive C++ translation diverges from Python.
"""

import sys


def main() -> int:
    numbers = [int(token) for token in sys.stdin.read().split()]
    if not numbers:
        print("no numbers")
        return 1
    total = sum(numbers)
    print(f"count: {len(numbers)}")
    print(f"sum: {total}")
    print(f"floor mean: {total // len(numbers)}")
    print(f"remainder: {total % len(numbers)}")
    print(f"min: {min(numbers)} max: {max(numbers)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())

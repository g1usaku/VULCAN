# VULCAN examples

Four runnable programs to try the transpiler on. Each one prints a small,
deterministic report so you can compare the original output with the output of
the generated C++20. They are written to stress the Stage 2 language profiles:

| File | Language | What it exercises | Run the original |
|------|----------|-------------------|------------------|
| `sample.py` | Python 3.9+ | dataclasses, type inference, list/dict/set, comprehensions, generators, stable sorting, f-string formats, floor division and modulo with negatives, negative indexing, slicing, empty inputs, `None` | `python examples/sample.py` |
| `sample.rb` | Ruby 2.7+ | classes, `Struct`, `Comparable`, modules, blocks, `each`/`map`/`select`/`reject`/`inject`/`reduce`/`each_with_object`/`group_by`/`sort_by`, hashes with string and symbol keys, symbols, ranges, `yield`, exceptions, nil handling, floor division | `ruby examples/sample.rb` |
| `sample.asm` | x86-64 NASM, Linux, System V | functions with rdi/rsi parameters, signed compares, loops, bit counting, `rol`/`xor` checksum, byte loads, an array of 16-byte structs, decimal and hex printing via `syscall`, empty input | `nasm -f elf64 examples/sample.asm -o s.o && ld s.o -o s && ./s` (Linux or WSL) |
| `sample_arm64.s` | AArch64 GNU as, Linux, AAPCS64 | post-indexed loads, `cbz`, `csel`, `udiv`/`msub`, `ror`/`eor`, `clz`/`rbit`, struct offsets, `madd`, macros, `svc #0` syscalls | `aarch64-linux-gnu-as examples/sample_arm64.s -o a.o && aarch64-linux-gnu-ld a.o -o a && qemu-aarch64 ./a` (or run `./a` natively on ARM64 Linux) |

VULCAN detects the architecture of assembly inputs automatically (x86-64,
AArch64 or ARM32) and adapts the prompt. Use `--arch arm64` (or
`--lang arm64`) to force it.

Expected output:

```text
# sample.py
gadget       3 x  12.00 =    36.00
doohickey   40 x   0.75 =    30.00
widget      10 x   2.50 =    25.00
gizmo        1 x  25.00 =    25.00
Grand total: 116.00
1 2 Fizz 4 Buzz Fizz 7 8 Fizz Buzz 11 Fizz 13 14 FizzBuzz
the: 3
[0, 4, 16, 36, 64]
[(3, 1), (-4, 1), (-4, -1), (3, -1)]
{-2: [-15], -1: [-3], 0: [0, 4, 9], 1: [12], 2: [27]}
6 9 [1, 4, 1] [6, 2, 9, 5, 1, 4, 1, 3] [3, 1, 2] [9, 2, 6] [3, 1]
dlroW ,olleH World HELLO 3
None 9 0 [] 2
[] [3, 4, 8, 9]
[2, 3, 5] [1, 4, 6, 9] True False
['fig', 'pear', 'kiwi', 'plum', 'date', 'apple']
Pear, Apple, Plum

# sample.rb
error: amount must be positive
== Alice (alice) ==
deposit   50
deposit   25
rejected  500
withdraw  30
Balance: 145
== Bob (bob) ==
deposit   10
Balance: 10
== Carol (carol) ==
withdraw  15
Balance: 25
Richest: Alice
By balance: Bob < Carol < Alice
Even squares: 4, 16, 36, 64, 100
Sum: 220
Product of 1..6: 720
Reduce with seed: 85
Empty sum: 0, empty max: nil
a=12 b=15 c=6
true
none
0
mod 1: [1, 4, 7, 10]
mod 2: [2, 5, 8, 11]
mod 0: [3, 6, 9, 12]
a:3, b:2, c:1
3,1 -4,1 -4,-1 3,-1
["d", "a", "c", "b"]
4
["d", "c", "b", "d"]
d
["a", "c", "a"]
["d", "a"]
["d", "a", "c", "a", "b", "d"]
0-1-2
0d 2c 4b
Nickname: none (nil)

# sample.asm
sum: 97
max: 42
evens: 3
bits: 141
checksum: 0xc930231f
records: 2340
empty sum: 0

# sample_arm64.s
sum: 147
max: 42
gcd: 12
checksum: 3375375135
records: 1500
bit stats: 1080
empty sum: 0
```

## Windows PowerShell walkthrough

1. Open **Developer PowerShell for VS 2022** so `cl.exe`, `cmake` and `git` are on `PATH`
   (install steps are in the [main README](../README.md#build-on-windows-powershell)).

2. Build VULCAN:

   ```powershell
   cd VULCAN
   cmake -S . -B build -G "Visual Studio 17 2022" -A x64
   cmake --build build --config Release
   ctest --test-dir build -C Release --output-on-failure
   ```

3. Configure the LLM for this session:

   ```powershell
   $env:VULCAN_API_KEY = "<your key>"
   # Optional; these are the defaults:
   $env:VULCAN_API_URL = "https://api.anthropic.com/v1/messages"
   $env:VULCAN_MODEL   = "claude-sonnet-5-5"
   ```

4. Translate each sample (language is auto-detected from the extension):

   ```powershell
   $vulcan = ".\build\Release\vulcan.exe"
   & $vulcan --input examples\sample.py  --output out\sample_py.cpp  --verbose
   & $vulcan --input examples\sample.rb  --output out\sample_rb.cpp  --verbose
   & $vulcan --input examples\sample.asm --output out\sample_asm.cpp --verbose --max-retries 5
   & $vulcan --input examples\sample_arm64.s --output out\sample_arm64.cpp --verbose --max-retries 5
   ```

   Create the `out` folder first with `New-Item -ItemType Directory out -Force`.

5. Build and run the generated C++20:

   ```powershell
   cd out
   foreach ($name in "sample_py", "sample_rb", "sample_asm", "sample_arm64") {
       cl /nologo /std:c++20 /EHsc /W4 "$name.cpp" | Out-Null
       Write-Host "== $name =="
       & ".\$name.exe"
   }
   ```

   The output should match the expected output above.

With a MinGW build, use `.\build\vulcan.exe` and compile results with
`g++ -std=c++20 sample_py.cpp -o sample_py.exe`.

## Behavioural verification (Stage 3)

`stats.py` reads integers from stdin, so it is the easiest way to see
differential testing at work. Two equivalent test-input formats ship with it:

| Path | Format |
|------|--------|
| `stats_tests.json` | JSON: `{"test_cases": [{"name", "stdin", "args", "expected_stdout", "expected_exit_code"}]}` (only `stdin` or `args` is needed; the reference interpreter supplies the expected output) |
| `tests/stats/` | Directory: `<name>.in` is the stdin payload, optional `<name>.args` (one argument per line), `<name>.out` (expected stdout) and `<name>.exit` (expected exit code) |

```powershell
.\build\Release\vulcan.exe --input examples\stats.py --output stats.cpp --test-inputs examples\stats_tests.json
.\build\Release\vulcan.exe --input examples\stats.py --output stats.cpp --test-inputs examples\tests\stats
```

Expected output of `python examples/stats.py` with `-7 2` on stdin:

```text
count: 2
sum: -5
floor mean: -3
remainder: 1
min: -7 max: 2
```

With empty stdin it prints `no numbers` and exits with status 1.

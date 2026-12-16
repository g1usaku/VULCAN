# VULCAN examples

Three runnable programs to try the transpiler on. Each one prints a small,
deterministic report so you can compare the original output with the output of
the generated C++20.

| File | Language | Run the original |
|------|----------|------------------|
| `sample.py` | Python 3.9+ | `python examples\sample.py` |
| `sample.rb` | Ruby 2.7+ | `ruby examples\sample.rb` |
| `sample.asm` | x86-64 NASM, Linux syscalls | `nasm -f elf64 examples/sample.asm -o s.o && ld s.o -o s && ./s` (Linux or WSL) |

Expected output:

```text
# sample.py
gadget       3 x  12.00 =    36.00
doohickey   40 x   0.75 =    30.00
widget      10 x   2.50 =    25.00
Grand total: 91.00
1 2 Fizz 4 Buzz Fizz 7 8 Fizz Buzz 11 Fizz 13 14 FizzBuzz
the: 3
[0, 4, 16, 36, 64]

# sample.rb
== Alice (alice) ==
deposit   50
deposit   25
rejected  500
withdraw  30
Balance: 145
== Bob (bob) ==
deposit   10
Balance: 10
Even squares: 4, 16, 36, 64, 100
Sum: 220

# sample.asm
sum: 147
max: 42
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
   ```

   Create the `out` folder first with `New-Item -ItemType Directory out -Force`.

5. Build and run the generated C++20:

   ```powershell
   cd out
   foreach ($name in "sample_py", "sample_rb", "sample_asm") {
       cl /nologo /std:c++20 /EHsc /W4 "$name.cpp" | Out-Null
       Write-Host "== $name =="
       & ".\$name.exe"
   }
   ```

   The output should match the expected output above.

With a MinGW build, use `.\build\vulcan.exe` and compile results with
`g++ -std=c++20 sample_py.cpp -o sample_py.exe`.

# VULCAN (`vulcan-cpp`)

VULCAN is a C++20 command-line transpiler and code lifter. It translates
**Python**, **Ruby** and **Assembly (x86-64, AArch64/ARM64 and ARM32)** into
clean, idiomatic, compilable **C++20**, and proves the output compiles:

1. **Detect** the source language (`--lang auto`) from the file extension and syntax heuristics.
2. **Pre-process** the input: for assembly, detect the architecture (x86-64 / AArch64 / ARM32), assembler syntax, target OS, calling convention, functions and external calls; for Python and Ruby, spot constructs that need care (floor division, negative indexing, slicing, blocks, `inject`, symbols, ...).
3. **Prompt** an LLM with a deep language profile (static typing, container mapping, edge cases, lifting rules), the architecture-specific specialisation, a worked example and the input-specific hints from step 2.
4. **Request** the translation over HTTPS, with exponential backoff, jitter and `Retry-After` support.
5. **Verify** by compiling the result with your real C++ compiler (`cl`, `g++` or `clang++`) in an isolated temp directory.
6. **Self-heal**: on failure, the compiler's diagnostics go back to the LLM in a repair prompt, up to `--max-retries` rounds (default 3).

Only code that compiles is written to `--output`.

```
source.py ──► detector ──► analyzer ──► profile prompt ──► LLM ──► compiler ──► out.cpp
                                                             ▲          │ errors
                                                             └─ repair ◄┘
```

## Requirements

| Platform | Compiler | HTTP | Extra packages |
|----------|----------|------|----------------|
| Windows 10/11 | MSVC 2022 (or MinGW-w64 GCC 11+) | WinHTTP (built in) | none |
| Linux | GCC 11+ or Clang 14+ | libcurl | `libcurl4-openssl-dev` (Debian/Ubuntu) or `libcurl-devel` (Fedora) |
| macOS | Apple Clang 15+ | libcurl (system) | none |

CMake 3.20 or newer on every platform. The same compiler is used at runtime to
verify generated code, so it must be on `PATH` when you run `vulcan`.

## Build on Windows (PowerShell)

### Option A: Visual Studio 2022 / Build Tools (recommended)

Install once:

```powershell
winget install --id Kitware.CMake -e
winget install --id Microsoft.VisualStudio.2022.BuildTools -e --override "--quiet --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
winget install --id Git.Git -e
```

Then open **Developer PowerShell for VS 2022** (Start menu), so `cl.exe` is on `PATH`:

```powershell
git clone https://github.com/g1usaku/VULCAN.git
cd VULCAN
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

The executable is `build\Release\vulcan.exe`.

> Running from a plain PowerShell instead? Load the MSVC environment first:
> `& "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64`

### Option B: MinGW-w64 (MSYS2)

```powershell
winget install --id MSYS2.MSYS2 -e
C:\msys64\usr\bin\bash.exe -lc "pacman -S --noconfirm mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja"
$env:Path = "C:\msys64\ucrt64\bin;$env:Path"

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

The executable is `build\vulcan.exe` (statically linked against the GCC runtime by default).

## Build on Linux / macOS

```bash
sudo apt-get install -y build-essential cmake libcurl4-openssl-dev   # Debian/Ubuntu
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

## Configure the LLM

All configuration comes from environment variables. Nothing is hardcoded, and
the API key is never logged.

| Variable | Required | Description |
|----------|----------|-------------|
| `VULCAN_API_KEY` | yes | API key for the endpoint |
| `VULCAN_API_URL` | no | Defaults to `https://api.anthropic.com/v1/messages`. Any OpenAI-compatible `.../v1/chat/completions` URL works too. Must be `https://` (plain `http://` only for `localhost`) |
| `VULCAN_MODEL` | Anthropic: no, OpenAI: yes | Model name. Defaults to `claude-sonnet-5-5` for Anthropic |
| `VULCAN_API_FORMAT` | no | `anthropic` or `openai`; overrides the format inferred from the URL (useful behind gateways) |
| `VULCAN_CXX` | no | Compiler used for verification (`cl`, `g++`, `clang++` or a path to one). Default: first of `cl`, `clang++`, `g++` on Windows; `g++`, `clang++` elsewhere |

PowerShell (current session only):

```powershell
$env:VULCAN_API_KEY = "<your key>"
$env:VULCAN_API_URL = "https://api.anthropic.com/v1/messages"
$env:VULCAN_MODEL   = "claude-sonnet-5-5"
```

OpenAI-compatible endpoint:

```powershell
$env:VULCAN_API_URL = "https://api.openai.com/v1/chat/completions"
$env:VULCAN_MODEL   = "<model name>"
```

Local OpenAI-compatible server (for example Ollama or llama.cpp):

```powershell
$env:VULCAN_API_URL = "http://localhost:11434/v1/chat/completions"
$env:VULCAN_MODEL   = "<local model>"
$env:VULCAN_API_KEY = "local"
```

## Usage

```text
vulcan --input <path> [--output <path>] [--lang auto|python|ruby|asm] [--arch auto|x86-64|arm64|arm32]
       [--max-retries <n>] [--verbose]
```

| Option | Description |
|--------|-------------|
| `-i, --input <path>` | Source file to translate (required, regular file, max 1 MiB) |
| `-o, --output <path>` | Where to write the verified C++20 (default: stdout). Never overwrites the input |
| `-l, --lang <lang>` | `auto` (default), `python`, `ruby`, `asm`, or an architecture name (`x86-64`, `arm64`, `arm32`), which implies `asm` |
| `-a, --arch <arch>` | Assembly architecture: `auto` (default, detected from registers/mnemonics/directives), `x86-64`, `arm64` (AArch64), `arm32` (A32/Thumb) |
| `-r, --max-retries <n>` | Compiler-feedback repair rounds, 0 to 10 (default 3) |
| `-v, --verbose` | Progress on stderr |
| `-h, --help` / `--version` | Help / version |

Examples (PowerShell, MSVC build):

```powershell
.\build\Release\vulcan.exe --input examples\sample.py  --output sample_py.cpp  --verbose
.\build\Release\vulcan.exe --input examples\sample.rb  --output sample_rb.cpp  --lang ruby
.\build\Release\vulcan.exe --input examples\sample.asm --output sample_asm.cpp --max-retries 5
.\build\Release\vulcan.exe --input examples\sample_arm64.s --output sample_arm64.cpp --arch arm64

# Build and run a result
cl /nologo /std:c++20 /EHsc sample_py.cpp
.\sample_py.exe
```

Linux / macOS:

```bash
./build/vulcan -i examples/sample.py -o sample_py.cpp -v
g++ -std=c++20 sample_py.cpp -o sample_py && ./sample_py
```

Exit codes: `0` success, `2` translation still failed after all repairs (the
last diagnostics are printed), `64` bad arguments, `66` bad input file, `74`
output error, `78` missing configuration or compiler.

## Language profiles

| Source | Highlights of the profile |
|--------|---------------------------|
| Python | One static type per variable (honours type hints); `list`/`dict`/`set` -> `std::vector`/`std::unordered_map`/`std::unordered_set` with dict insertion order preserved; floor division and modulo with negative operands, negative indexing, clamped slicing, empty inputs (`max([])`, `"".split()`), `print`/repr and f-string formatting, stable sorting, generators, `None` -> `std::optional` |
| Ruby | Blocks and iterators (`each`, `map`, `select`, `reject`, `inject`/`reduce`, `each_with_object`, `group_by`, `sort_by`) -> `<algorithm>`/`<ranges>`/loops; hashes with ordered keys; symbols -> `enum class` or string constants; `Struct`, classes, `attr_*`, `Comparable`, modules; `puts`/`p`/interpolation semantics; nil and truthiness |
| Assembly | Lifting workflow: functions from labels and calls, parameters/returns from the calling convention, structured `if`/loops instead of `goto`, `[base + index*scale + disp]` -> arrays and struct fields, operand widths and signedness, bitwise ops with `<bit>`, syscalls/libc -> iostreams; concise comments mapping registers to variables. Specialisations for x86-64 (System V / Win64, Intel and AT&T), AArch64 (AAPCS64, pre/post-index addressing, `csel`, `madd`/`msub`, `cbz`/`tbz`) and ARM32 (AAPCS, conditional execution, barrel shifter, `ldm`/`stm`) |

Every profile ships with a worked example whose C++ compiles cleanly. The
detected metadata is sent with the source as a `<structural_hints>` block, so
the prompt adapts to each input automatically.

## Examples

| File | What it exercises |
|------|-------------------|
| [`examples/sample.py`](examples/sample.py) | dataclass, type inference, dict/set/list mapping, comprehensions, generators, stable sorting, floor division/modulo with negatives, negative indexing, slicing, empty inputs, `None` |
| [`examples/sample.rb`](examples/sample.rb) | classes, `Struct`, `Comparable`, modules, blocks, `each`/`map`/`select`/`inject`/`reduce`/`group_by`, hashes, symbols, ranges, `yield`, exceptions, nil handling |
| [`examples/sample.asm`](examples/sample.asm) | NASM x86-64 Linux: System V functions, signed compares, loops, bit counting, `rol`/`xor` checksum, array of structs, decimal/hex printing via `syscall` |
| [`examples/sample_arm64.s`](examples/sample_arm64.s) | AArch64 Linux: post-indexed loads, `cbz`/`csel`, `udiv`/`msub`, `ror`/`eor`, `clz`/`rbit`, struct offsets with `madd`, `svc` syscalls |

Expected outputs and run commands for every sample are in
[`examples/README.md`](examples/README.md).

## Project layout

```
include/vulcan/        public headers, one per module
  types.hpp              SourceLanguage, AsmArchitecture, SourceMetadata, TranspileRequest/Result, ...
  language_detector.hpp  extension + heuristic detection, analyze_source() pre-processing
  asm_lexer.hpp          comment-aware assembly line lexer and register tables
  asm_analyzer.hpp       x86-64 / AArch64 / ARM32 detection, syntax, OS, ABI, functions
  source_hints.hpp       Python / Ruby construct scanner (floor division, blocks, ...)
  language_profiles.hpp  deep per-language profiles, worked examples, hint rendering
  prompt_builder.hpp     system/user/repair prompts, code extraction
  json.hpp               minimal JSON escaping and parsing
  http_transport.hpp     IHttpTransport (WinHTTP / libcurl)
  llm_client.hpp         Anthropic + OpenAI-compatible client with retries
  process.hpp            shell-free process execution
  compiler_verifier.hpp  temp-dir compile verification
  pipeline.hpp           detection -> LLM -> compile -> repair loop
src/                   implementations (+ platform files *_winhttp, *_curl, *_win32, *_posix;
                       profile_python/ruby/assembly.cpp hold the profile texts)
src/main.cpp           CLI
tests/                 dependency-free unit tests (CTest)
examples/              sample inputs
```

## Security notes

- Compilers are started with an argument vector (`fork`/`execv` or `CreateProcessW`); no shell is ever involved, so file names and code cannot inject commands.
- Generated code is written to a freshly created, randomly named directory under the system temp dir and deleted afterwards. It is only compiled (`-c` / `/c`), never executed.
- Only HTTPS endpoints are accepted (HTTP only for `localhost`), redirects are not followed, and header values containing CR/LF are rejected.
- The API key is read from the environment only and never printed.

## License

See [LICENSE](LICENSE).

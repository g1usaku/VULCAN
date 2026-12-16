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
7. **Verify behaviour** (optional, Stage 3): link the C++ into a binary, run it and the original program (`python3`/`python` or `ruby`) on the same stdin payloads and arguments with strict timeouts, and compare normalised stdout and exit codes.
8. **Repair semantics**: when outputs differ, the failing input, the expected output and the actual C++ output go back to the LLM, up to `--behavior-retries` rounds (default 2).

Only code that compiles (and, with `--verify-behavior`, behaves like the original) is written to `--output`.

Stage 4 adds **local inference** (llama.cpp, Ollama, LM Studio, no API key
needed on `localhost`) and a **batch mode** that migrates a whole directory
tree in parallel and writes a JSON or Markdown report.

```
source.py ──► detector ──► analyzer ──► profile prompt ──► LLM ──► compiler ──► diff tests ──► out.cpp
                                                             ▲          │ errors      │ mismatches
                                                             ├─ repair ◄┘             │
                                                             └─ semantic repair ◄─────┘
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
| `VULCAN_API_KEY` | cloud: yes, local: no | API key for the endpoint. Optional for local servers (`--provider local`, or a `localhost` / `127.0.0.1` / `[::1]` URL); when unset no auth header is sent |
| `VULCAN_API_URL` | no | Defaults to `https://api.anthropic.com/v1/messages` (or, with `--provider openai`, `https://api.openai.com/v1/chat/completions`; with `--provider local`, Ollama's `http://localhost:11434/v1/chat/completions`). Any OpenAI-compatible `.../v1/chat/completions` URL works too. Must be `https://` (plain `http://` only for `localhost`) |
| `VULCAN_MODEL` | Anthropic: no, OpenAI / local: yes | Model name. Defaults to `claude-sonnet-5-5` for Anthropic |
| `VULCAN_API_FORMAT` | no | `anthropic` or `openai`; overrides the format inferred from the URL (useful behind gateways) |
| `VULCAN_CXX` | no | Compiler used for verification (`cl`, `g++`, `clang++` or a path to one). Default: first of `cl`, `clang++`, `g++` on Windows; `g++`, `clang++` elsewhere |
| `VULCAN_PYTHON` | no | Reference Python for `--verify-behavior` (name or path). Default: `python`, then `python3` on Windows; `python3`, then `python` elsewhere |
| `VULCAN_RUBY` | no | Reference Ruby for `--verify-behavior` (name or path). Default: `ruby` |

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

### Providers and local inference servers (Stage 4)

`--provider` picks the backend; `auto` (the default) infers it from
`VULCAN_API_URL`, and any loopback URL counts as a local server.

| `--provider` | Default URL | Wire format | API key |
|--------------|-------------|-------------|---------|
| `auto` | `https://api.anthropic.com/v1/messages` | inferred from the URL | required unless the URL is `localhost` / `127.0.0.1` / `[::1]` |
| `anthropic` | `https://api.anthropic.com/v1/messages` | Anthropic Messages | required |
| `openai` | `https://api.openai.com/v1/chat/completions` | OpenAI Chat Completions | required |
| `local` (aliases `ollama`, `llama.cpp`, `lmstudio`) | `http://localhost:11434/v1/chat/completions` | OpenAI-compatible (Anthropic if the URL ends in `/v1/messages`) | optional |

Usual local endpoints: Ollama `http://localhost:11434/v1/chat/completions`,
llama.cpp `llama-server` `http://localhost:8080/v1/chat/completions`,
LM Studio `http://localhost:1234/v1/chat/completions`.

`--timeout <seconds>` (1 to 3600, default 120) bounds each LLM request; large
local models on a CPU may need several minutes. If nothing listens on a local
URL, VULCAN stops immediately with a hint instead of retrying, and a local
request that times out is not retried either (cloud endpoints keep the usual
backoff on network errors).

Ollama (PowerShell):

```powershell
ollama pull qwen2.5-coder:7b
ollama serve                                   # in another window, if the Ollama app is not running

Remove-Item Env:VULCAN_API_KEY -ErrorAction SilentlyContinue   # not needed locally
$env:VULCAN_MODEL = "qwen2.5-coder:7b"
.\build\Release\vulcan.exe --provider local --timeout 600 --input examples\sample.py --output sample_py.cpp
```

llama.cpp (PowerShell):

```powershell
.\llama-server.exe -m .\models\qwen2.5-coder-7b-instruct-q4_k_m.gguf --port 8080 -c 16384   # another window

$env:VULCAN_API_URL = "http://127.0.0.1:8080/v1/chat/completions"
$env:VULCAN_MODEL   = "qwen2.5-coder"          # llama-server accepts any name
.\build\Release\vulcan.exe --input examples\stats.py --output stats.cpp --auto-tests --timeout 900
```

LM Studio: start the local server in the app, then set
`$env:VULCAN_API_URL = "http://localhost:1234/v1/chat/completions"` and
`$env:VULCAN_MODEL` to the identifier of the loaded model.

## Usage

```text
vulcan --input <path> [--output <path>] [--lang auto|python|ruby|asm] [--arch auto|x86-64|arm64|arm32]
       [--max-retries <n>] [--verify-behavior] [--test-inputs <json_or_dir>] [--auto-tests]
       [--behavior-retries <n>] [--test-timeout <s>] [--verbose]
vulcan --input-dir <dir> --output-dir <dir> [--exclude <glob_or_dir>]... [--jobs <n>] [...same options]
both:  [--provider auto|anthropic|openai|local] [--timeout <s>] [--report <path.json|path.md>]
```

| Option | Description |
|--------|-------------|
| `-i, --input <path>` | Source file to translate (required, regular file, max 1 MiB) |
| `-o, --output <path>` | Where to write the verified C++20 (default: stdout). Never overwrites the input |
| `-l, --lang <lang>` | `auto` (default), `python`, `ruby`, `asm`, or an architecture name (`x86-64`, `arm64`, `arm32`), which implies `asm` |
| `-a, --arch <arch>` | Assembly architecture: `auto` (default, detected from registers/mnemonics/directives), `x86-64`, `arm64` (AArch64), `arm32` (A32/Thumb) |
| `-r, --max-retries <n>` | Compiler-feedback repair rounds, 0 to 10 (default 3) |
| `--verify-behavior` | Differentially test the compiled C++ against the original program. On by default with `--test-inputs` or `--auto-tests`; on its own it auto-generates tests |
| `--no-verify-behavior` | Turn behavioural verification off even if test inputs are given |
| `-t, --test-inputs <json_or_dir>` | Test cases: a JSON file, inline JSON, or a directory of `<name>.in` (+ optional `.args`, `.out`, `.exit`) files. See [Behavioural verification](#behavioural-verification-stage-3) |
| `--auto-tests` | Ask the LLM for 3 to 5 deterministic test cases (normal, empty, boundary and negative inputs) |
| `--behavior-retries <n>` | Behavioural repair rounds, 0 to 10 (default 2) |
| `--test-timeout <s>` | Per-run timeout for the original program and the C++ binary, 1 to 300 seconds (default 10) |
| `-I, --input-dir <dir>` | Batch mode: translate every supported source below `<dir>` (see [Batch directory migration](#batch-directory-migration-stage-4)) |
| `-O, --output-dir <dir>` | Batch mode: mirror the folder structure here (created if missing) |
| `-x, --exclude <pattern>` | Batch mode: skip a directory/file name or glob; repeatable |
| `--no-default-excludes` | Batch mode: also scan `.git`, `venv`, `__pycache__`, ... |
| `-j, --jobs <n>` | Batch mode: files translated in parallel, 1 to 64 (default 1) |
| `--report <path>` | Write a `.json` or `.md` report (single file or batch) |
| `-p, --provider <name>` | `auto` (default), `anthropic`, `openai`, `local` |
| `--timeout <s>` | Per-request LLM timeout, 1 to 3600 seconds (default 120) |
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

Behavioural verification (PowerShell):

```powershell
# Let the LLM propose 3-5 test inputs, then compare python vs. the C++ binary
.\build\Release\vulcan.exe --input examples\stats.py --output stats.cpp --auto-tests

# Use your own test inputs: a JSON file ...
.\build\Release\vulcan.exe --input examples\stats.py --output stats.cpp --test-inputs examples\stats_tests.json

# ... a directory of <name>.in / <name>.out / <name>.args / <name>.exit files ...
.\build\Release\vulcan.exe --input examples\stats.py --output stats.cpp --test-inputs examples\tests\stats

# ... or inline JSON (PowerShell 7.3+; Windows PowerShell 5.1 strips the inner quotes, so use a file there)
.\build\Release\vulcan.exe --input examples\stats.py --output stats.cpp `
    --test-inputs '[{"name": "negatives", "stdin": "-7 2\n"}, {"name": "empty", "stdin": ""}]'

# Ruby with auto-generated tests, more repair rounds and a tighter timeout
.\build\Release\vulcan.exe --input examples\sample.rb --output sample_rb.cpp --verify-behavior `
    --behavior-retries 3 --test-timeout 5

# Use a specific interpreter as the reference
$env:VULCAN_PYTHON = "C:\Python312\python.exe"
.\build\Release\vulcan.exe --input examples\stats.py --output stats.cpp --verify-behavior

# Exit code 3 means the C++ still behaves differently from the original
if ($LASTEXITCODE -eq 3) { Write-Host "behavioural mismatch, see the summary table" }
```

Linux / macOS:

```bash
./build/vulcan -i examples/sample.py -o sample_py.cpp -v
g++ -std=c++20 sample_py.cpp -o sample_py && ./sample_py
./build/vulcan -i examples/stats.py -o stats.cpp --test-inputs examples/stats_tests.json
```

Exit codes: `0` success, `2` translation still failed after all repairs (the
last diagnostics are printed), `3` the C++ compiles but still behaves
differently from the original after all behavioural repairs, `64` bad
arguments, `66` bad input file or test inputs, `74` output error, `78` missing
configuration or compiler. In batch mode `2` means at least one file failed,
and `3` that every failure was a behavioural mismatch.

## Batch directory migration (Stage 4)

`--input-dir` walks a directory tree, picks up `.py`/`.pyw`, `.rb`,
`.asm`/`.nasm` and `.s`/`.S` files, and writes one verified `.cpp` per source
under `--output-dir`, mirroring the folder structure
(`legacy/pkg/stats.py` -> `cpp/pkg/stats.cpp`). Every file goes through the
full pipeline: compiler verification and repair, plus behavioural testing with
`--verify-behavior` / `--auto-tests`.

- **Excludes.** `.git`, `.hg`, `.svn`, `__pycache__`, `node_modules`, `.venv`,
  `venv`, `.tox`, `.mypy_cache` and `.pytest_cache` are always skipped (unless
  `--no-default-excludes`). `--exclude` adds more: a pattern without `/`
  matches any directory or file name (`build`, `venv*`, `*_test.py`), a pattern
  with `/` matches the path relative to the input directory (`vendor/**`,
  `src/gen/*.py`). `*` and `?` stay inside one name, `**` crosses directories.
- **Safety.** Symbolic links are never followed, an output directory inside the
  input directory is skipped, files over 1 MiB are reported as input errors,
  and nothing is written for a file that fails. When two sources would map to
  the same name (`algo.py` and `algo.rb`), both keep their extension
  (`algo.py.cpp`, `algo.rb.cpp`).
- **Parallelism.** `--jobs <n>` runs up to `n` files at once. Each worker has
  its own LLM connection and its own temp directories, and console output is
  serialised, so lines never interleave. Keep `--jobs` low for a single local
  GPU or a rate-limited API key.
- **Reports.** The terminal shows one line per finished file and a final table
  (source, language, output, attempts, compile, behaviour, time, status) with
  the diagnostics of failed files. `--report report.json` or `--report
  report.md` writes the same data to a file; it also works with `--input`.

PowerShell:

```powershell
# Migrate a whole project with a local Ollama model, 2 files at a time
$env:VULCAN_MODEL = "qwen2.5-coder:7b"
.\build\Release\vulcan.exe --provider local --timeout 600 `
    --input-dir C:\src\legacy-tools --output-dir C:\src\legacy-tools-cpp `
    --exclude build --exclude "tests/**" --exclude "*_test.py" `
    --jobs 2 --report C:\src\legacy-tools-cpp\report.md

# Same with Claude, behavioural tests for every file and a JSON report for CI
$env:VULCAN_API_KEY = "<your key>"
Remove-Item Env:VULCAN_API_URL, Env:VULCAN_MODEL -ErrorAction SilentlyContinue
.\build\Release\vulcan.exe --input-dir .\examples --output-dir .\out --exclude tests `
    --auto-tests --jobs 4 --report .\out\report.json
if ($LASTEXITCODE -ne 0) {
    (Get-Content .\out\report.json | ConvertFrom-Json).files |
        Where-Object status -ne "translated" | Select-Object source, status, error
}
```

Linux / macOS:

```bash
VULCAN_API_URL=http://localhost:8080/v1/chat/completions VULCAN_MODEL=qwen2.5-coder \
  ./build/vulcan -I legacy -O cpp -x build -x 'venv*' -j 2 --report cpp/report.json
```

JSON report schema (`--report *.json`):

```json
{
  "tool": "vulcan",
  "input_dir": "legacy", "output_dir": "cpp",
  "backend": "Local server (OpenAI-compatible) at http://localhost:11434/v1/chat/completions, model qwen2.5-coder:7b, timeout 600s, no API key",
  "jobs": 2, "elapsed_seconds": 63.4,
  "totals": {"files": 3, "translated": 2, "failed": 1, "behavior_mismatch": 0},
  "files": [
    {"source": "pkg/stats.py", "output": "cpp/pkg/stats.cpp", "language": "python", "architecture": null,
     "status": "translated", "attempts": 2, "compile_status": "passed",
     "behavior_status": "passed", "tests_run": 4, "tests_passed": 4,
     "elapsed_seconds": 4.1, "error": null, "diagnostics": null}
  ],
  "skipped": []
}
```

`status` is one of `translated`, `translate_failed`, `behavior_mismatch`,
`input_error`, `output_error`, `internal_error`; `compile_status` is `passed`,
`failed` or `not_run`; `behavior_status` is `passed`, `mismatch`, `not_run`,
`skipped_runtime_missing`, `build_failed` or `error`. `output` is `null`
unless the file was translated; `diagnostics` holds the last compiler output
or the behavioural mismatch details (truncated to 4000 characters).

## Behavioural verification (Stage 3)

With `--verify-behavior` (implied by `--test-inputs` and `--auto-tests`), every
candidate that compiles is also *run*:

1. The C++ is compiled and linked into a binary in a fresh temp directory.
2. For each test case, the original program runs under its reference runtime
   (`python3`/`python` with `-X utf8`, or `ruby`) and the binary runs with the
   same stdin payload and arguments, each with `--test-timeout` and without a shell.
3. stdout is normalised (CRLF -> LF, trailing spaces and trailing blank lines
   dropped) and compared together with the exit code. stderr is captured for
   the report but never compared.
4. Mismatches (or a C++ timeout) are sent back to the LLM with the input, the
   expected output and the actual output, up to `--behavior-retries` rounds.

Test inputs, as JSON (an array, or an object with a `test_cases` array):

```json
{"test_cases": [
  {"name": "negatives", "stdin": "-7 2\n"},
  {"name": "flags", "args": ["--verbose", "two words"]},
  {"name": "empty", "stdin": "", "expected_stdout": "no numbers\n", "expected_exit_code": 1}
]}
```

or as a directory: `<name>.in` (stdin), optional `<name>.args` (one argument
per line), `<name>.out` (expected stdout) and `<name>.exit` (expected exit code).

The reference runtime is the oracle. When it is not installed, the run is
reported as `skipped (runtime missing)` and the translation still succeeds.
Assembly has no reference runtime: it is verified only when every test case
carries an `expected_stdout` from your test inputs (LLM-predicted outputs are
never trusted as an oracle); otherwise it is skipped the same way.

A summary table is printed to stderr:

```text
VULCAN summary
+-------------+-----------------------------------+
| Stage       | Result                            |
+-------------+-----------------------------------+
| Language    | Python                            |
| Compilation | PASS  2 compile(s) with g++       |
| Behaviour   | PASS  5/5 test case(s) vs python3 |
| Repairs     | 0 compiler, 1 behavioural         |
| Result      | OK                                |
+-------------+-----------------------------------+

Behavioural test cases (oracle: python3)
+---+--------------+---------+----------------+--------+--------+
| # | Test case    | Stdin   | Exit ref / C++ | Result | Detail |
+---+--------------+---------+----------------+--------+--------+
| 1 | normal       | 3 4 5\n | 0 / 0          | PASS   |        |
| 2 | empty input  | (empty) | 1 / 1          | PASS   |        |
...
```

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
  llm_client.hpp         Anthropic / OpenAI / local-server client with retries, --provider, --timeout
  process.hpp            shell-free process execution (stdin payload files, separate stderr, timeouts)
  compiler_verifier.hpp  temp-dir compile verification, executable builds
  diff_verifier.hpp      Stage 3 differential testing against python/ruby
  test_cases.hpp         --test-inputs loading and LLM test-case parsing
  summary.hpp            CLI summary tables
  pipeline.hpp           detection -> LLM -> compile -> repair -> diff test -> semantic repair
  file_io.hpp            validated source reading (1 MiB limit) and output writing
  batch_runner.hpp       Stage 4 directory scan, excludes, path mirroring, --jobs worker pool
  report_writer.hpp      Stage 4 batch table, JSON and Markdown reports
  cli_options.hpp        CLI parsing, validation and --help
src/                   implementations (+ platform files *_winhttp, *_curl, *_win32, *_posix;
                       profile_python/ruby/assembly.cpp hold the profile texts)
src/main.cpp           CLI
tests/                 dependency-free unit tests (CTest)
examples/              sample inputs
```

## Security notes

- Compilers are started with an argument vector (`fork`/`execv` or `CreateProcessW`); no shell is ever involved, so file names and code cannot inject commands.
- Generated code is written to a freshly created, randomly named directory under the system temp dir and deleted afterwards. Without `--verify-behavior` it is only compiled (`-c` / `/c`), never executed.
- `--verify-behavior` **executes** both your original program and the LLM-generated binary on your machine, with your user's permissions (each run in its own working directory inside the temp dir, killed after `--test-timeout`). Only use it on code you trust, ideally inside a container or VM.
- Only HTTPS endpoints are accepted (HTTP only for `localhost`), redirects are not followed, and header values containing CR/LF are rejected. The API key may be omitted only for loopback (local) servers.
- Batch mode never follows symbolic links, so a link inside the input tree cannot pull in (or overwrite) files elsewhere.
- The API key is read from the environment only and never printed.

## License

See [LICENSE](LICENSE).

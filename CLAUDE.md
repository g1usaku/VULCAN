# CLAUDE.md — VULCAN (`vulcan-cpp`)

VULCAN is a modular C++20 command-line transpiler and code lifter. It translates
Python, Ruby and Assembly (x86-64, AArch64, ARM32) into clean, idiomatic,
compilable C++20 by
asking an LLM for a translation, compiling the result with a real C++ compiler,
and feeding compiler diagnostics back to the LLM in a self-healing repair loop.

## Build, test, run

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release   # Linux/macOS need libcurl dev headers
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/vulcan --input examples/sample.py --output out.cpp
./build/vulcan --input examples/sample_arm64.s --arch arm64 --output out.cpp
```

Windows (Developer PowerShell for VS 2022): see `README.md`. Windows builds use
WinHTTP, POSIX builds use libcurl. No other third-party dependencies.

## Repository layout

| Path | Purpose |
|------|---------|
| `include/vulcan/*.hpp` | Public headers, one per module |
| `src/*.cpp` | Module implementations; platform code lives in `*_curl.cpp`, `*_winhttp.cpp`, `*_posix.cpp`, `*_win32.cpp` |
| `src/main.cpp` | CLI entry point only (argument parsing, file I/O, exit codes) |
| `tests/` | Dependency-free unit tests run by CTest (`vulcan_tests`) |
| `examples/` | Sample inputs (`sample.py`, `sample.rb`, `sample.asm`, `sample_arm64.s`); expected outputs in `examples/README.md` |

Module pipeline: `language_detector` (+ `analyze_source` pre-processing via
`asm_analyzer`/`asm_lexer` and `source_hints`) → `prompt_builder` (texts from
`language_profiles`, split into `profile_python.cpp`, `profile_ruby.cpp`,
`profile_assembly.cpp`) → `llm_client` (over `http_transport`) →
`compiler_verifier` (over `process`) → `pipeline` repair loop. `json` is the
minimal in-house JSON reader/escaper.

Stage 2 data flow: `TranspileRequest::metadata` carries caller overrides (e.g.
`--arch arm64`); the pipeline fills the rest via `analyze_source()` and passes
the resulting `SourceMetadata` into every transpile and repair prompt, where
it selects the architecture specialisation and renders a `<structural_hints>`
block. `TranspileResult::metadata` reports what was used.

## Language profiles

- Profile texts live in `src/profile_*.cpp` as raw string literals; keep each
  literal well under 16 KB (MSVC limit) and split it if it grows.
- Every profile has a worked example; its C++ must compile cleanly with
  `-std=c++20 -Wall -Wextra` (check by hand when you edit one).
- Adding a `Construct`: extend the enum and `to_id` in `types`, detect it in
  `source_hints`, add notes in `python_construct_note`/`ruby_construct_note`
  (switches are exhaustive, so `-Wswitch` flags omissions), add tests.
- Adding an architecture: extend `AsmArchitecture`, the scoring tables in
  `asm_analyzer`/`asm_lexer`, `default_calling_convention`, a specialisation
  and example in `profile_assembly.cpp`, `parse_asm_architecture`, tests.

## Architecture rules (mandatory)

- **Strictly modular, multi-file C++20.** Every module gets its own header in
  `include/vulcan/` and implementation in `src/`. No monolithic files; if a
  `.cpp` grows past ~400 lines, split it.
- **Interfaces at the seams.** The pipeline depends on `ILlmClient` and
  `ICodeVerifier`; transport depends on `IHttpTransport`. Tests use fakes, never
  the network.
- **Zero hardcoded secrets.** All API configuration comes from environment
  variables only: `VULCAN_API_KEY`, `VULCAN_API_URL`, `VULCAN_MODEL`
  (optional: `VULCAN_API_FORMAT=anthropic|openai`, `VULCAN_CXX`). Never log the
  API key; never commit `.env` files or keys in examples/tests.
- **No shell, ever, for external processes.** Compilers are launched with an
  argument vector (`fork`/`execv` on POSIX, `CreateProcessW` with escaped
  arguments on Windows). Never use `system()`, `popen()`, `/bin/sh -c` or
  `cmd /c`.
- **Validate paths and inputs.** CLI input must be an existing regular file
  under the size limit; output must not overwrite the input; temp files go in a
  freshly created unique directory under the system temp dir and are removed by
  RAII. Reject CR/LF in HTTP header values; only `https` URLs (plain `http`
  allowed for `localhost`/`127.0.0.1` only).
- **Modern C++ style.** RAII for every resource, no raw `new`/`delete`, STL
  containers, `std::string_view`/`std::span` for non-owning views,
  `[[nodiscard]]` on fallible results, `enum class`, no exceptions across module
  boundaries for expected failures (return result structs).
- Keep it portable across MSVC, MinGW, GCC and Clang. Guard platform code with
  `#ifdef _WIN32` only inside the platform-specific `.cpp` files.

## Tool and plugin usage policy

Use these automatically when relevant:

- **Context7** — look up current docs before writing code against C++20
  library features, CMake, libcurl or WinHTTP. Do not rely on memory for API
  details.
- **Superpowers** — plan multi-step work (`writing-plans`), write tests first
  (`test-driven-development`), debug systematically, and run
  `verification-before-completion` (build + `ctest`) before every commit or PR.
- **Security Guidance** — keep its hooks on. Pay special attention to command
  injection when invoking compilers, path traversal on `--input`/`--output`,
  temp-file handling, and secrets in logs.
- **claude-md-management** — update this file whenever architecture, commands or
  policies change (`revise-claude-md` at the end of a session that changed them).
- **commit-commands** — one clean, atomic commit per module or concern;
  conventional-style subjects (`feat(llm_client): ...`, `build: ...`).
- **GitHub** (`gh api`) — work on feature branches, open PRs for review; never
  push directly to `main`.
- **Omniout** — follow its patterns for LLM calls: timeouts, exponential
  backoff with jitter, honour `Retry-After`, retry only on transient errors
  (429, 408, 409, 5xx, 529, network failures), fail fast on 4xx auth/validation
  errors.

Ignore these plugins for this repository (not relevant here):
`claude-for-msft-365-install`, `telegram`, `frontend-design`, `Superdesign`,
`Firecrawl`, `Google Workspace`, `Supabase`.

Recommended but optional: the **`clangd-lsp`** plugin (Anthropic Directory) for
C++ code intelligence. `CMAKE_EXPORT_COMPILE_COMMANDS` is on, so clangd picks up
`build/compile_commands.json`.

## Definition of done for a change

1. `cmake --build build` succeeds with no new warnings on GCC/Clang (and MSVC
   when touching platform code).
2. `ctest --test-dir build --output-on-failure` passes.
3. New behaviour has a test in `tests/`.
4. This file is updated if rules, layout or commands changed.

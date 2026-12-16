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
./build/vulcan --input examples/stats.py --test-inputs examples/stats_tests.json --output out.cpp
./build/vulcan --input examples/stats.py --auto-tests --output out.cpp
./build/vulcan --provider local --input examples/sample.py            # Ollama on localhost, no key
./build/vulcan --input-dir examples --output-dir out --exclude tests --jobs 4 --report out/report.md
```

Windows (Developer PowerShell for VS 2022): see `README.md`. Windows builds use
WinHTTP, POSIX builds use libcurl. No other third-party dependencies.

## Repository layout

| Path | Purpose |
|------|---------|
| `include/vulcan/*.hpp` | Public headers, one per module |
| `src/*.cpp` | Module implementations; platform code lives in `*_curl.cpp`, `*_winhttp.cpp`, `*_posix.cpp`, `*_win32.cpp` |
| `src/main.cpp` | CLI entry point only (single-file vs batch dispatch, file I/O, exit codes); parsing lives in `cli_options` |
| `tests/` | Dependency-free unit tests run by CTest (`vulcan_tests`) |
| `examples/` | Sample inputs (`sample.py`, `sample.rb`, `sample.asm`, `sample_arm64.s`, stdin-driven `stats.py`) and Stage 3 test inputs (`stats_tests.json`, `tests/stats/`); expected outputs in `examples/README.md` |

Module pipeline: `language_detector` (+ `analyze_source` pre-processing via
`asm_analyzer`/`asm_lexer` and `source_hints`) → `prompt_builder` (texts from
`language_profiles`, split into `profile_python.cpp`, `profile_ruby.cpp`,
`profile_assembly.cpp`) → `llm_client` (over `http_transport`) →
`compiler_verifier` (over `process`) → `pipeline` repair loop → (Stage 3)
`diff_verifier` differential tests → behavioural repair loop. `test_cases`
loads `--test-inputs` and parses LLM-generated cases; `summary` renders the CLI
tables. `json` is the minimal in-house JSON reader/escaper. Stage 4 adds
`cli_options` (parsing/validation/--help), `file_io` (validated source
read, output write), `batch_runner` (`batch_scan.cpp`: scan/excludes/mirroring;
`batch_runner.cpp`: worker pool) and `report_writer` (batch table, JSON, Markdown).

Stage 2 data flow: `TranspileRequest::metadata` carries caller overrides (e.g.
`--arch arm64`); the pipeline fills the rest via `analyze_source()` and passes
the resulting `SourceMetadata` into every transpile and repair prompt, where
it selects the architecture specialisation and renders a `<structural_hints>`
block. `TranspileResult::metadata` reports what was used.

Stage 3 data flow: with `TranspileRequest::verify_behavior`, a `Pipeline`
built with an `IBehaviorVerifier` runs `test_cases` (or, with
`auto_generate_tests`, cases from `build_test_generation_prompt`) after each
successful compile. `DiffVerifier` links the candidate (`build_executable`),
runs it and the reference interpreter (`python3`/`python -X utf8`, `ruby`) via
`run_process(ProcessSpec)` with stdin payload files and per-run timeouts, and
compares normalised stdout + exit code. `Mismatch` → `build_behavior_repair_prompt`
(up to `max_behavior_retries`, each with a fresh compile-repair budget);
`BuildFailed` (link error) → compiler repair prompt; `SkippedRuntimeMissing`,
`NotRun`, `Error` → success with the skip recorded. The reference runtime is the
only oracle; `BehaviorTestCase::expected_stdout` is used only when there is no
runtime and every case has a *trusted* (user-supplied) expectation — LLM-generated
expectations are never trusted. Results land in `TranspileResult::behavior`
plus `diff_passed`/`test_cases_run`/`mismatch_details`. CLI exit code 3 = behaviour mismatch.

Stage 4 data flow: `load_llm_config(lookup, LlmOverrides{provider, timeout})`
resolves `LlmConfig::provider` (never `Auto`) and `local_endpoint`
(`is_loopback_url`); the key is optional only for local servers, and auth
headers are omitted when it is empty. `HttpResponse::error_kind`
(Connect/Timeout/Other) lets the client fail fast with a hint when a local
server is down or slower than `--timeout`. Batch mode: `scan_directory()` ->
`BatchRunner::run()` with a `TranspilerFactory` called once per worker (each
worker owns its `HttpLlmClient`; `CompilerVerifier`/`DiffVerifier` are shared
const) -> `BatchReport` -> `render_batch_table` / `write_report`. Batch exit
code: 2 if any file failed, 3 if every failure was a behaviour mismatch.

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
  (optional: `VULCAN_API_FORMAT=anthropic|openai`, `VULCAN_CXX`,
  `VULCAN_PYTHON`, `VULCAN_RUBY`). `VULCAN_API_KEY` may be empty only for
  loopback / `--provider local` endpoints. Never log the
  API key (`describe_endpoint` is the only loggable view of `LlmConfig`);
  never commit `.env` files or keys in examples/tests.
- **No shell, ever, for external processes.** Compilers, reference
  interpreters and generated binaries are launched with an
  argument vector (`fork`/`execv` on POSIX, `CreateProcessW` with escaped
  arguments on Windows). Never use `system()`, `popen()`, `/bin/sh -c` or
  `cmd /c`. Feed stdin through `ProcessSpec::stdin_path` (a file in the temp
  dir), never through a pipe-writing helper or a shell redirect.
- **Executing code is opt-in.** Only `--verify-behavior` (or flags implying it)
  runs the original program or generated binaries; each run gets a timeout and
  its own working directory in a RAII temp dir. Keep it that way.
- **Validate paths and inputs.** CLI input must be an existing regular file
  under the size limit; output must not overwrite the input; temp files go in a
  freshly created unique directory under the system temp dir and are removed by
  RAII. Reject CR/LF in HTTP header values; only `https` URLs (plain `http`
  allowed for `localhost`/`127.0.0.1` only).
- **Concurrency (batch `--jobs`).** Workers share nothing mutable: one
  `ILlmClient` per worker via the factory, one result slot per file, console
  callbacks serialised by the runner. POSIX `run_process` creates
  close-on-exec pipes and forks under one mutex so siblings never inherit each
  other's pipes; keep that when touching `process_posix.cpp` (Windows relies on
  `PROC_THREAD_ATTRIBUTE_HANDLE_LIST`). Batch scans never follow symlinks.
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

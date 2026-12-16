add_executable(vulcan_tests
    test_main.cpp
    test_types.cpp
    test_language_detector.cpp
    test_asm_analyzer.cpp
    test_source_hints.cpp
    test_json.cpp
    test_language_profiles.cpp
    test_prompt_builder.cpp
    test_http_transport.cpp
    test_llm_client.cpp
    test_llm_local.cpp
    test_process.cpp
    test_compiler_verifier.cpp
    test_diff_verifier.cpp
    test_test_cases.cpp
    test_pipeline.cpp
    test_summary.cpp
    test_batch_runner.cpp
    test_report_writer.cpp
    test_examples.cpp
)
target_link_libraries(vulcan_tests PRIVATE vulcan_core vulcan_warnings)
target_compile_definitions(vulcan_tests PRIVATE VULCAN_EXAMPLES_DIR="${PROJECT_SOURCE_DIR}/examples")
add_test(NAME vulcan_tests COMMAND vulcan_tests)

# CLI smoke tests (no network, no API key needed).
add_test(NAME cli_help COMMAND vulcan --help)
add_test(NAME cli_missing_input COMMAND vulcan --lang python)
set_tests_properties(cli_missing_input PROPERTIES WILL_FAIL TRUE)
add_test(NAME cli_bad_lang COMMAND vulcan --input x.py --lang cobol)
set_tests_properties(cli_bad_lang PROPERTIES WILL_FAIL TRUE)
add_test(NAME cli_help_mentions_arch COMMAND vulcan --help)
set_tests_properties(cli_help_mentions_arch PROPERTIES PASS_REGULAR_EXPRESSION "--arch auto\\|x86-64\\|arm64\\|arm32")
add_test(NAME cli_bad_arch COMMAND vulcan --input x.s --arch mips)
set_tests_properties(cli_bad_arch PROPERTIES PASS_REGULAR_EXPRESSION "unknown architecture")
add_test(NAME cli_arch_needs_asm COMMAND vulcan --input x.py --lang python --arch arm64)
set_tests_properties(cli_arch_needs_asm PROPERTIES PASS_REGULAR_EXPRESSION "only applies to assembly")

# Stage 3 CLI smoke tests (validation happens before any network call).
add_test(NAME cli_help_mentions_verify_behavior COMMAND vulcan --help)
set_tests_properties(cli_help_mentions_verify_behavior PROPERTIES PASS_REGULAR_EXPRESSION "--verify-behavior.*--auto-tests")
add_test(NAME cli_missing_test_inputs
         COMMAND vulcan --input ${PROJECT_SOURCE_DIR}/examples/sample.py --test-inputs ${PROJECT_SOURCE_DIR}/no-such-tests.json)
set_tests_properties(cli_missing_test_inputs PROPERTIES PASS_REGULAR_EXPRESSION "test inputs not found")
add_test(NAME cli_bad_inline_test_inputs
         COMMAND vulcan --input ${PROJECT_SOURCE_DIR}/examples/sample.py --test-inputs "[{\"args\": 1}]")
set_tests_properties(cli_bad_inline_test_inputs PROPERTIES PASS_REGULAR_EXPRESSION "must be an array of strings")
add_test(NAME cli_test_inputs_conflict COMMAND vulcan --input x.py --test-inputs t.json --auto-tests)
set_tests_properties(cli_test_inputs_conflict PROPERTIES PASS_REGULAR_EXPRESSION "either --test-inputs or --auto-tests")
add_test(NAME cli_bad_test_timeout COMMAND vulcan --input x.py --test-timeout 0)
set_tests_properties(cli_bad_test_timeout PROPERTIES PASS_REGULAR_EXPRESSION "--test-timeout must be")

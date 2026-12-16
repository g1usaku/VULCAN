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
    test_process.cpp
    test_compiler_verifier.cpp
    test_pipeline.cpp
)
target_link_libraries(vulcan_tests PRIVATE vulcan_core vulcan_warnings)
add_test(NAME vulcan_tests COMMAND vulcan_tests)

# CLI smoke tests (no network, no API key needed).
add_test(NAME cli_help COMMAND vulcan --help)
add_test(NAME cli_missing_input COMMAND vulcan --lang python)
set_tests_properties(cli_missing_input PROPERTIES WILL_FAIL TRUE)
add_test(NAME cli_bad_lang COMMAND vulcan --input x.py --lang cobol)
set_tests_properties(cli_bad_lang PROPERTIES WILL_FAIL TRUE)

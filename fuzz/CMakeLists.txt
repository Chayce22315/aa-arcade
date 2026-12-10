# libFuzzer harnesses (docs/BUILDING.md "Fuzzing"). They need clang; a fuzzing build is its own build
# directory, because spindle_core is instrumented for coverage and everything linking it gets ASan and UBSan.
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR MSVC)
  message(FATAL_ERROR "SPINDLE_BUILD_FUZZERS needs clang (libFuzzer); this compiler is ${CMAKE_CXX_COMPILER_ID}")
endif()

set(SPINDLE_FUZZ_SANITIZERS -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
target_compile_options(spindle_core PRIVATE -fsanitize=fuzzer-no-link ${SPINDLE_FUZZ_SANITIZERS})
target_link_options(spindle_core INTERFACE ${SPINDLE_FUZZ_SANITIZERS})

foreach(name fuzz_replay fuzz_level_pack fuzz_settings)
  add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE spindle_core)
  spindle_set_warnings(${name})
  target_compile_options(${name} PRIVATE -fsanitize=fuzzer ${SPINDLE_FUZZ_SANITIZERS})
  target_link_options(${name} PRIVATE -fsanitize=fuzzer)
endforeach()

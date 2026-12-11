#pragma once

#include <cstdio>
#include <cstdlib>

// A broken invariant has to crash: libFuzzer only keeps an input that kills the process.
#define SPINDLE_FUZZ_CHECK(cond)                                                                    \
    do {                                                                                            \
        if (!(cond)) {                                                                              \
            std::fprintf(stderr, "fuzz check failed: %s (%s:%d)\n", #cond, __FILE__, __LINE__);    \
            std::abort();                                                                           \
        }                                                                                           \
    } while (false)

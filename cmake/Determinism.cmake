# Floating-point settings that keep the simulation bit-identical on every platform (docs/DECISIONS.md
# "Deterministic math"): online play and the determinism gate need a phone and a PC to compute exactly
# the same numbers. Contraction must be off, or clang fuses a*b+c into one fused multiply-add on arm64
# (rounded once instead of twice); fast-math reorders and approximates. Neither is allowed anywhere.

set(_spindle_fp_forbidden "-ffast-math;-Ofast;-funsafe-math-optimizations;-ffinite-math-only;-fassociative-math;-freciprocal-math;/fp:fast")
foreach(_lang C CXX)
  foreach(_suffix "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
    set(_flags "${CMAKE_${_lang}_FLAGS${_suffix}}")
    foreach(_bad IN LISTS _spindle_fp_forbidden)
      string(FIND "${_flags}" "${_bad}" _at)
      if(NOT _at EQUAL -1)
        message(FATAL_ERROR "CMAKE_${_lang}_FLAGS${_suffix} contains '${_bad}'. spindle's simulation must give the same bits on "
                            "every platform (online play, replays, the determinism gate), so fast floating-point math is not allowed.")
      endif()
    endforeach()
  endforeach()
endforeach()

function(spindle_set_fp_determinism target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /fp:precise)
  else()
    target_compile_options(${target} PRIVATE -ffp-contract=off)
  endif()
endfunction()

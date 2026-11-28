# MERIDIAN: C++20 quant platform. Bootstrap B-00. Libraries live in libs/<lib>/ and appear as they are implemented.
include(${CMAKE_CURRENT_LIST_DIR}/cmake/meridian.cmake)

set(MERIDIAN_LIB_ORDER core journal numerics exchange feed gateway flow backtest eval ml mm exec alpha pricing risk
    portfolio)
foreach(lib IN LISTS MERIDIAN_LIB_ORDER)
  if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/libs/${lib}/CMakeLists.txt)
    add_subdirectory(libs/${lib})
  endif()
endforeach()

# Test-only helpers (soft.hpp, prop.hpp) and their self-test.
add_subdirectory(testing)

# `integration` pseudo-lib: a nameless INTERFACE target that links every library that exists.
foreach(lib IN LISTS MERIDIAN_LIB_ORDER)
  if(TARGET meridian_${lib})
    target_link_libraries(meridian_integration INTERFACE meridian_${lib})
  endif()
endforeach()

if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/apps/CMakeLists.txt)
  add_subdirectory(apps)
endif()
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/CMakeLists.txt)
  add_subdirectory(tests/integration)
endif()

# ctest mer.lint.includes: #include <meridian/X/...> inside libs/Y requires X in allowed(Y) + {Y}.
add_test(NAME mer.lint.includes
         COMMAND ${CMAKE_COMMAND} -DMERIDIAN_ROOT=${CMAKE_CURRENT_SOURCE_DIR}
                 -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/lint_includes.cmake)
set_tests_properties(mer.lint.includes PROPERTIES LABELS "unit")

meridian_check_deps()

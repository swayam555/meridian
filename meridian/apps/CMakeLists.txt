# WP-20: the showcase binary. The acts are a static library so that the I-9 determinism matrix can run them too.
add_library(meridian_demo_acts STATIC demo_acts.cpp demo_price.cpp demo_book.cpp demo_gateway.cpp demo_trading.cpp
            demo_alpha.cpp demo_risk.cpp
            demo_american.cpp)
target_include_directories(meridian_demo_acts PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(meridian_demo_acts PUBLIC meridian_integration)
qc_target_defaults(meridian_demo_acts)
meridian_target_defaults(meridian_demo_acts)

meridian_add_app(integration demo mer_demo.cpp LIBS meridian_demo_acts)

# CLI smoke: two short acts at quick size.
add_test(NAME mer.integration.cli_smoke_demo COMMAND mer_demo wire --quick --out mer_demo_smoke
         WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(mer.integration.cli_smoke_demo PROPERTIES LABELS "integration" PASS_REGULAR_EXPRESSION "\\[wire\\] ok")

# Baselines for mm and exec, which have no bench of their own (compared by tools/bench_all.sh).
meridian_add_bench(integration apps bench_mm_exec.cpp)

# Cross-library scenarios I-1 ... I-10 (TESTPLAN section 8). `integration` is the nameless pseudo-library that links
# every Meridian library.
set(_scenarios
    "journal_replay|integration\;diff"
    "sim_replay_consistency|integration"
    "pricing_surface_pipeline|integration"
    "risk_portfolio_pipeline|integration"
    "alpha_pipeline|integration"
    "crash_recovery|integration")
# These scenarios need the market-making library.
if(TARGET meridian_mm)
  list(APPEND _scenarios "gateway_mm_crowd|integration\;parallel" "itch_roundtrip_backtest|integration" "exec_vs_mm_same_market|integration")
endif()
foreach(pair IN LISTS _scenarios)
  string(REPLACE "|" ";" _parts "${pair}")
  list(GET _parts 0 _name)
  list(REMOVE_AT _parts 0)
  meridian_add_test(integration ${_name} test_${_name}.cpp "${_parts}")
endforeach()
# I-9 runs the demo acts, so it exists only when apps/ is built.
if(TARGET meridian_demo_acts)
  meridian_add_test(integration determinism_matrix test_determinism_matrix.cpp "integration;slow;parallel"
                    LIBS meridian_demo_acts)
endif()

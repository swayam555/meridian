# Self-test of the header-only helpers. Library name "testing" is not a Meridian library, so qc_add_test is used directly.
qc_add_test(mer.testing.selftest tests/test_selftest.cpp "unit;prop" meridian_testing)
meridian_target_defaults(mer_testing_selftest)

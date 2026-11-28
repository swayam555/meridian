# ml: standardizer, ridge, elastic net, RLS, logistic IRLS, histogram GBT, tiny MLP, FFD, triple barrier, metrics.
meridian_add_library(ml
  SOURCES src/standardize.cpp src/ridge.cpp src/elastic_net.cpp src/rls.cpp src/logistic.cpp src/gbt_bins.cpp
          src/gbt_tree.cpp src/gbt_fit.cpp src/mlp.cpp src/features.cpp src/labels.cpp src/metrics.cpp
  DEPS numerics eval)

meridian_add_test(ml ridge             tests/test_ridge.cpp             "unit")
meridian_add_test(ml elastic_net       tests/test_elastic_net.cpp       "unit")
meridian_add_test(ml rls               tests/test_rls.cpp               "unit")
meridian_add_test(ml logistic          tests/test_logistic.cpp          "unit")
meridian_add_test(ml gbt               tests/test_gbt.cpp               "stat")
meridian_add_test(ml gbt_parallel      tests/test_gbt_parallel.cpp      "unit;parallel")
meridian_add_test(ml mlp_gradcheck     tests/test_mlp_gradcheck.cpp     "unit")
meridian_add_test(ml mlp_fit           tests/test_mlp_fit.cpp           "stat")
meridian_add_test(ml ffd               tests/test_ffd.cpp               "unit")
meridian_add_test(ml labels            tests/test_labels.cpp            "unit")
meridian_add_test(ml metrics           tests/test_metrics.cpp           "unit")
meridian_add_test(ml purged_cv_noise_slow tests/test_purged_cv_noise_slow.cpp "slow")

meridian_add_app(ml ml apps/mer_ml.cpp)
meridian_add_bench(ml ml bench/bench_ml.cpp)

# Frigga performance benchmarks (FRIGGA_BUILD_BENCHMARKS=ON)
add_executable(FriggaBenchmarks
        AssetPipelineBenchmark.cpp)
target_compile_features(FriggaBenchmarks PRIVATE cxx_std_26)
target_link_libraries(FriggaBenchmarks PRIVATE Frigga::Frigga)

# User-facing build options. Keep every `option()` here so they are easy to find.

option(FRIGGA_BUILD_TESTS "Build Frigga unit tests" ON)
option(FRIGGA_BUILD_BENCHMARKS "Build Frigga performance benchmarks" OFF)
option(FRIGGA_ENABLE_SANITIZERS "Enable AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(FRIGGA_ENABLE_COVERAGE "Enable GCC/Clang coverage instrumentation" OFF)
option(FRIGGA_OPTIMIZE_RENDER_IN_DEBUG "Build the hot per-frame sources with -O2 in Debug" ON)
option(FRIGGA_PLATFORM_CONTRACT_ONLY "Validate platform conditionals without fetching dependencies" OFF)

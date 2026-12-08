# Compiler/toolchain settings that apply to Frigga *and* its FetchContent
# dependencies, so this must be included before FriggaDependencies.cmake.

if (NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Frigga requires a 64-bit build; CMAKE_SIZEOF_VOID_P is ${CMAKE_SIZEOF_VOID_P}.")
endif ()

set(CMAKE_CXX_STANDARD 26)

# ccache only when Frigga is the top-level project.
# Assimp already publishes GLOBAL RULE_LAUNCH_COMPILE/LINK when it finds ccache,
# and Freyr sets its own language launchers, so Frigga must not add another
# launcher on top of those (it double-wraps compiles: ccache ccache).
if (PROJECT_IS_TOP_LEVEL)
    find_program(FREYR_CCACHE_PROGRAM ccache)
    if (FREYR_CCACHE_PROGRAM)
        message(STATUS "Using ccache: ${FREYR_CCACHE_PROGRAM}")
        set(CMAKE_C_COMPILER_LAUNCHER "${FREYR_CCACHE_PROGRAM}")
        set(CMAKE_CXX_COMPILER_LAUNCHER "${FREYR_CCACHE_PROGRAM}")
    else ()
        message(STATUS "ccache not found; compiling without cache")
    endif ()
endif ()

# MinGW GCC 16+: C++26 constexpr exceptions emit strong std::logic_error /
# runtime_error copy ctors that collide with libstdc++.a (GCC PR 125151).
if (WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    add_compile_definitions(
            $<$<COMPILE_LANGUAGE:CXX>:__cpp_lib_constexpr_exceptions=0>)
    # MinGW GCC does not realign the stack for 32-byte AVX spills/locals (Win64 only guarantees
    # 16), yet still emits aligned vmovdqa/vmovaps on them (GCC PR 54412). With -mavx2 (Jolt)
    # that faults at random depending on frame alignment. Have the assembler emit the
    # unaligned forms instead; set before FetchContent so dependencies get it too.
    add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:-Wa,-muse-unaligned-vector-move>)
endif ()

if (FRIGGA_ENABLE_SANITIZERS)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif ()
if (FRIGGA_ENABLE_COVERAGE)
    add_compile_options(--coverage)
    add_link_options(--coverage)
endif ()

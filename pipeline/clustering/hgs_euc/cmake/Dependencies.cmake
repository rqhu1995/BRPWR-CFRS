# Dependencies.cmake - External dependencies configuration
# Include FetchContent for downloading dependencies
include(FetchContent)
set(FETCHCONTENT_BASE_DIR "${CMAKE_SOURCE_DIR}/.cache/fetchcontent")
file(MAKE_DIRECTORY "${FETCHCONTENT_BASE_DIR}")

# FetchContent *-subbuild dirs cache CMAKE_GENERATOR. Reusing the same
# FETCHCONTENT_BASE_DIR with a different generator (e.g. Ninja vs Unix Makefiles)
# fails the subproject configure with a generator mismatch.
file(GLOB _fetchcontent_subbuilds LIST_DIRECTORIES true "${FETCHCONTENT_BASE_DIR}/*-subbuild")
foreach(_fetchcontent_sb IN LISTS _fetchcontent_subbuilds)
    if(IS_DIRECTORY "${_fetchcontent_sb}")
        set(_fetchcontent_sub_cache "${_fetchcontent_sb}/CMakeCache.txt")
        if(EXISTS "${_fetchcontent_sub_cache}")
            file(STRINGS "${_fetchcontent_sub_cache}" _fetchcontent_sub_gen_line
                REGEX "^CMAKE_GENERATOR:INTERNAL=" LIMIT_COUNT 1)
            if(_fetchcontent_sub_gen_line MATCHES "^CMAKE_GENERATOR:INTERNAL=(.+)$")
                if(NOT CMAKE_MATCH_1 STREQUAL "${CMAKE_GENERATOR}")
                    message(STATUS "Removing FetchContent subbuild (generator ${CMAKE_MATCH_1} != ${CMAKE_GENERATOR}): ${_fetchcontent_sb}")
                    file(REMOVE_RECURSE "${_fetchcontent_sb}")
                endif()
            endif()
        endif()
    endif()
endforeach()

# Fetch and configure cxxopts
FetchContent_Declare(
    cxxopts
    GIT_REPOSITORY https://github.com/jarro2783/cxxopts.git
    GIT_TAG v3.3.1  # Latest stable version
)
FetchContent_MakeAvailable(cxxopts)

# Fetch and configure fmt library
FetchContent_Declare(
    fmt
    GIT_REPOSITORY https://github.com/fmtlib/fmt.git
    GIT_TAG 12.1.0  # Latest stable version
)
FetchContent_MakeAvailable(fmt)

# Fetch and configure Google Test
FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG v1.17.0  # Latest stable version
)
# Prevent GoogleTest from overriding our compiler/linker options
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

# HighFive (and HDF5) are fetched once at the paper3 top-level CMakeLists.txt
# and shared across hgs_euc + hgsadc_sbc subdirectories. See root CMakeLists.

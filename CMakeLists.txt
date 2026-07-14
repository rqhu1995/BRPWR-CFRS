cmake_minimum_required(VERSION 3.17)
project(paper3 LANGUAGES CXX)
enable_testing()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Global PIC: pybind11 shared modules (Tier B-1 hgsadc_sbc, Tier C-0 hgs_euc)
# pull in static deps (fmt, HighFive, HDF5). Without PIC, ld rejects the link
# with "R_X86_64_32 against .rodata.str1.1 ... recompile with -fPIC".
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# =============================================================================
# Shared HDF5 / HighFive dependency (used by both hgs_euc and hgsadc_sbc).
# =============================================================================
include(FetchContent)
set(FETCHCONTENT_BASE_DIR "${CMAKE_SOURCE_DIR}/.cache/fetchcontent")
file(MAKE_DIRECTORY "${FETCHCONTENT_BASE_DIR}")

find_package(HDF5 REQUIRED COMPONENTS C)

set(HIGHFIVE_USE_BOOST OFF CACHE BOOL "" FORCE)
set(HIGHFIVE_USE_EIGEN OFF CACHE BOOL "" FORCE)
set(HIGHFIVE_USE_XTENSOR OFF CACHE BOOL "" FORCE)
set(HIGHFIVE_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(HIGHFIVE_EXAMPLES OFF CACHE BOOL "" FORCE)
set(HIGHFIVE_BUILD_DOCS OFF CACHE BOOL "" FORCE)
# CMake 4 removed compatibility with cmake_minimum_required(VERSION < 3.5);
# HighFive v2.10 still declares 3.1. Raise the policy floor.
set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "" FORCE)
FetchContent_Declare(
    highfive
    GIT_REPOSITORY https://github.com/BlueBrain/HighFive.git
    GIT_TAG v2.10.1
)
FetchContent_MakeAvailable(highfive)

# pybind11 (Tier B-1: HGSADC-SBC Python bindings). Header-only.
set(PYBIND11_FINDPYTHON ON CACHE BOOL "" FORCE)
FetchContent_Declare(
    pybind11
    GIT_REPOSITORY https://github.com/pybind/pybind11.git
    GIT_TAG v2.13.6
)
FetchContent_MakeAvailable(pybind11)

add_subdirectory(pipeline/routing/hgsadc_sbc)
add_subdirectory(pipeline/routing/hgsadc_sbc/python_bindings)
add_subdirectory(pipeline/clustering/hgs_euc)
add_subdirectory(pipeline/clustering/hgs_euc/python_bindings)
add_subdirectory(tests)
add_subdirectory(experiments/validation/d1_small_cluster_stability)

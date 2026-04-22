cmake_minimum_required(VERSION 3.17)
project(paper3 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_subdirectory(pipeline/routing/hgsadc_sbc)
add_subdirectory(pipeline/clustering/hgs_euc)
add_subdirectory(tests)
add_subdirectory(experiments/validation/d1_small_cluster_stability)

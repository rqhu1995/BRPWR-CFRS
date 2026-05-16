# Library.cmake - Main library configuration
# Add main library
add_library(BRP-model ${BRP_MODEL_SOURCES})

# Add include directories for main library
target_include_directories(BRP-model PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# Set language properties for C files
set_source_files_properties(src/utils/ini.c PROPERTIES LANGUAGE C)

# Required so the static lib can be linked into the pybind11 shared module
# (Tier C-0).
set_target_properties(BRP-model PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Link main library with required libraries
target_link_libraries(BRP-model PUBLIC
    # nlohmann_json::nlohmann_json
    cxxopts::cxxopts
    fmt::fmt
    HighFive)

# Propagate OpenMP as a PUBLIC link dep so consumers (notably the pybind11
# shared module under python_bindings/) inherit -fopenmp and -lgomp. Without
# this, the shared module loses OMP symbols like omp_get_thread_num at import.
if(TARGET OpenMP::OpenMP_CXX)
    target_link_libraries(BRP-model PUBLIC OpenMP::OpenMP_CXX)
endif()
# Add main executable
add_executable(BRP-cluster main.cpp)

# Link main executable with the library
target_link_libraries(BRP-cluster PRIVATE BRP-model)

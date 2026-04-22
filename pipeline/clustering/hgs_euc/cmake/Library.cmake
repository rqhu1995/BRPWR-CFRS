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

# Link main library with required libraries
target_link_libraries(BRP-model PUBLIC
    # nlohmann_json::nlohmann_json
    cxxopts::cxxopts
    fmt::fmt)
# Add main executable
add_executable(BRP-cluster main.cpp)

# Link main executable with the library
target_link_libraries(BRP-cluster PRIVATE BRP-model)

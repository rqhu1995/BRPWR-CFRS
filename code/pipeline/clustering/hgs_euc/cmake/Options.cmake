# Options.cmake - Cross-platform CMake configuration
# ============================================================================

# ============================================
# C++ Standard
# ============================================
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ============================================
# Platform Detection
# ============================================
if(UNIX AND NOT APPLE)
    set(PLATFORM_LINUX TRUE)
elseif(APPLE)
    set(PLATFORM_MACOS TRUE)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
        set(HOMEBREW_PREFIX "/opt/homebrew")
    else()
        set(HOMEBREW_PREFIX "/usr/local")
    endif()
endif()

# ============================================
# Compiler Configuration
# ============================================
# For custom GCC: either set PATH to include its bin/ directory,
# or pass -DCMAKE_CXX_COMPILER=/path/to/g++ to cmake.
#
# For Clang using GCC's libstdc++ (advanced):
#   cmake -DGCC_TOOLCHAIN_PATH=/path/to/gcc ..
# ============================================

# Clang + GCC libstdc++ support (Linux only)
# Set via: cmake -DGCC_TOOLCHAIN_PATH=/path/to/gcc
# Or:      export GCC_TOOLCHAIN=/path/to/gcc (in your shell config)
set(GCC_TOOLCHAIN_PATH "" CACHE PATH "GCC installation for Clang's --gcc-toolchain")

# Fallback to environment variable
if(NOT GCC_TOOLCHAIN_PATH AND DEFINED ENV{GCC_TOOLCHAIN})
    set(GCC_TOOLCHAIN_PATH "$ENV{GCC_TOOLCHAIN}")
endif()

if(PLATFORM_LINUX AND CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND GCC_TOOLCHAIN_PATH)
    if(NOT EXISTS "${GCC_TOOLCHAIN_PATH}")
        message(FATAL_ERROR "GCC_TOOLCHAIN_PATH not found: ${GCC_TOOLCHAIN_PATH}")
    endif()
    set(GCC_TOOLCHAIN_FLAG "--gcc-toolchain=${GCC_TOOLCHAIN_PATH}")
    string(APPEND CMAKE_CXX_FLAGS " ${GCC_TOOLCHAIN_FLAG}")
    string(APPEND CMAKE_C_FLAGS " ${GCC_TOOLCHAIN_FLAG}")
    string(APPEND CMAKE_EXE_LINKER_FLAGS " ${GCC_TOOLCHAIN_FLAG}")
    string(APPEND CMAKE_SHARED_LINKER_FLAGS " ${GCC_TOOLCHAIN_FLAG}")
    set(CMAKE_BUILD_RPATH "${GCC_TOOLCHAIN_PATH}/lib64;${GCC_TOOLCHAIN_PATH}/lib")
    set(CMAKE_INSTALL_RPATH "${GCC_TOOLCHAIN_PATH}/lib64;${GCC_TOOLCHAIN_PATH}/lib")
endif()

# macOS: Use libc++
if(PLATFORM_MACOS AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    string(APPEND CMAKE_CXX_FLAGS " -stdlib=libc++")
endif()

# GCC version check
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS "11.0")
    message(WARNING "GCC 11+ recommended for full C++20 ranges support")
endif()

# ============================================
# Build Configuration
# ============================================
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} -g -O0 -Wall -Wextra -Wno-sign-compare")
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# ============================================
# RPATH Configuration
# ============================================
set(CMAKE_SKIP_RPATH FALSE)
set(CMAKE_BUILD_WITH_INSTALL_RPATH FALSE)
set(CMAKE_INSTALL_RPATH_USE_LINK_PATH TRUE)

if(PLATFORM_MACOS)
    set(CMAKE_MACOSX_RPATH ON)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "14.0" CACHE STRING "Minimum macOS version")
    list(APPEND CMAKE_BUILD_RPATH "@executable_path/../lib" "${HOMEBREW_PREFIX}/lib")
    list(APPEND CMAKE_INSTALL_RPATH "@executable_path/../lib" "${HOMEBREW_PREFIX}/lib")
endif()

# ============================================
# Build Options
# ============================================
option(BUILD_TESTING "Build tests" OFF)
option(ENABLE_SANITIZERS "Enable Address/Undefined sanitizers" OFF)
option(ENABLE_OPENMP "Enable OpenMP parallelization" ON)

# ============================================
# Sanitizers
# ============================================
if(ENABLE_SANITIZERS)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

# ============================================
# OpenMP Support
# ============================================
if(ENABLE_OPENMP)
    if(PLATFORM_MACOS)
        set(OpenMP_ROOT "${HOMEBREW_PREFIX}/opt/libomp")
    elseif(PLATFORM_LINUX AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        # Hint OpenMP location: /usr/local/llvm or latest /usr/lib/llvm-*
        if(EXISTS "/usr/local/llvm")
            set(LLVM_DIR "/usr/local/llvm")
        else()
            file(GLOB LLVM_DIRS "/usr/lib/llvm-*")
            if(LLVM_DIRS)
                list(SORT LLVM_DIRS)
                list(GET LLVM_DIRS -1 LLVM_DIR)
            endif()
        endif()
        if(LLVM_DIR)
            set(OpenMP_C_FLAGS "-fopenmp")
            set(OpenMP_CXX_FLAGS "-fopenmp")
            set(OpenMP_omp_LIBRARY "${LLVM_DIR}/lib/libomp.so")
        endif()
    endif()

    find_package(OpenMP)

    if(OpenMP_CXX_FOUND)
        add_compile_definitions(HAS_OPENMP)
        if(PLATFORM_MACOS)
            add_compile_options(-Xpreprocessor -fopenmp)
            add_link_options(-lomp)
            include_directories(SYSTEM "${OpenMP_CXX_INCLUDE_DIRS}")
            link_directories("${HOMEBREW_PREFIX}/opt/libomp/lib")
        else()
            add_compile_options(${OpenMP_CXX_FLAGS})
            add_link_options(${OpenMP_CXX_FLAGS})
            if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND LLVM_DIR)
                add_link_options(-L${LLVM_DIR}/lib -lomp)
            endif()
        endif()
    else()
        message(WARNING "OpenMP not found - parallel features disabled")
        if(PLATFORM_MACOS AND NOT EXISTS "${HOMEBREW_PREFIX}/opt/libomp")
            message(STATUS "Install with: brew install libomp")
        endif()
    endif()
endif()

# ============================================
# Summary
# ============================================
message(STATUS "======== Build Configuration ========")
message(STATUS "Platform:     ${CMAKE_SYSTEM_NAME}")
message(STATUS "Compiler:     ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
message(STATUS "C++ Standard: C++${CMAKE_CXX_STANDARD}")
message(STATUS "Build Type:   ${CMAKE_BUILD_TYPE}")
message(STATUS "OpenMP:       ${OpenMP_CXX_FOUND}")
message(STATUS "Sanitizers:   ${ENABLE_SANITIZERS}")
if(GCC_TOOLCHAIN_PATH)
    message(STATUS "GCC Toolchain: ${GCC_TOOLCHAIN_PATH}")
endif()
message(STATUS "=====================================")

add_library(hgsadc_sbc_lib STATIC ${HGSADC_SBC_SOURCES})

target_include_directories(hgsadc_sbc_lib PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(hgsadc_sbc_lib PUBLIC HighFive)

# Required so the static lib can be linked into the pybind11 shared module.
set_target_properties(hgsadc_sbc_lib PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_executable(hgsadc_sbc main.cpp)

target_link_libraries(hgsadc_sbc PRIVATE hgsadc_sbc_lib)

# Debug builds: attach abort/segv backtrace hook directly to CLI executable,
# and export symbols so backtrace_symbols_fd can resolve function names.
if(NOT CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT CMAKE_BUILD_TYPE STREQUAL "MinSizeRel")
    target_sources(hgsadc_sbc PRIVATE src/utils/debug_abort_hook.cpp)
    target_link_options(hgsadc_sbc PRIVATE -rdynamic)
endif()

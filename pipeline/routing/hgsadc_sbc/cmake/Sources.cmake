file(GLOB_RECURSE HGSADC_SBC_SOURCES CONFIGURE_DEPENDS
    "src/*.cpp"
)
# debug_abort_hook.cpp is attached directly to the CLI executable (see
# Library.cmake). Excluding it from the library prevents linker elimination
# of the static-init object when the library is consumed by tests.
list(FILTER HGSADC_SBC_SOURCES EXCLUDE REGEX "debug_abort_hook\\.cpp$")

file(GLOB_RECURSE HGSADC_SBC_HEADERS CONFIGURE_DEPENDS
    "include/*.hpp"
)

# Sources.cmake - Source file configuration

# Only collect ACTUAL source files that exist
file(GLOB BRP_MODEL_SOURCES CONFIGURE_DEPENDS
        # Core components
        "src/core/*.cpp"
        "src/core/*.c"

        # Problem components
        "src/problem/*.cpp"
        "src/problem/*.c"

        # Algorithm components
        "src/hgs/*.cpp"

        # Evaluation components
        "src/evaluation/*.cpp"
        "src/evaluation/*.c"

        # Exception components
        "src/exceptions/*.cpp"

        # Utility components
        "src/utils/*.cpp"
        "src/utils/*.c"

        # Library API (Tier C-0: pybind11 entry point)
        "src/api/*.cpp"
)

# Collect header files separately for IDE visibility (optional)
file(GLOB BRP_MODEL_HEADERS CONFIGURE_DEPENDS
        "include/core/*.hpp"
        "include/core/*.h"
        "include/problem/*.hpp"
        "include/problem/*.h"
        "include/hgs/*.hpp"
        "include/hgs/*.h"
        "include/evaluation/*.hpp"
        "include/evaluation/*.h"
        "include/exceptions/*.hpp"
        "include/exceptions/*.h"
        "include/utils/*.hpp"
        "include/utils/*.h"
)

pybind11_add_module(hgs_euc_pybind bindings.cpp)

target_link_libraries(hgs_euc_pybind PRIVATE BRP-model)
target_include_directories(hgs_euc_pybind PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../include
)

set_target_properties(hgs_euc_pybind PROPERTIES
    OUTPUT_NAME "_hgs_euc"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/python/hgs_euc"
)

# Copy the Python wrapper package alongside the compiled module so end users
# can `sys.path.insert(0, "<build>/python")` and `import hgs_euc`.
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/__init__.py
    ${CMAKE_BINARY_DIR}/python/hgs_euc/__init__.py
    COPYONLY
)
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/_hgs_euc.pyi
    ${CMAKE_BINARY_DIR}/python/hgs_euc/_hgs_euc.pyi
    COPYONLY
)

pybind11_add_module(hgsadc_sbc_pybind bindings.cpp)

target_link_libraries(hgsadc_sbc_pybind PRIVATE hgsadc_sbc_lib)
target_include_directories(hgsadc_sbc_pybind PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../include
)

set_target_properties(hgsadc_sbc_pybind PROPERTIES
    OUTPUT_NAME "_hgsadc_sbc"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/python/hgsadc_sbc"
)

# Copy the Python wrapper package alongside the compiled module so end users
# can `sys.path.insert(0, "<build>/python")` and `import hgsadc_sbc`.
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/__init__.py
    ${CMAKE_BINARY_DIR}/python/hgsadc_sbc/__init__.py
    COPYONLY
)
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/_hgsadc_sbc.pyi
    ${CMAKE_BINARY_DIR}/python/hgsadc_sbc/_hgsadc_sbc.pyi
    COPYONLY
)

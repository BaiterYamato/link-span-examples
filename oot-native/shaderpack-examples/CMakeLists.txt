cmake_minimum_required(VERSION 3.26)
project(shaderpack_examples LANGUAGES NONE)

enable_testing()
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_test(NAME shaderpack_examples_verify COMMAND Python3::Interpreter -B "${CMAKE_CURRENT_SOURCE_DIR}/verify.py")
add_test(NAME shaderpack_examples_manifest COMMAND Python3::Interpreter -B "${CMAKE_CURRENT_SOURCE_DIR}/verify_tests.py")
set_tests_properties(shaderpack_examples_verify shaderpack_examples_manifest PROPERTIES TIMEOUT 30)

add_custom_target(shaderpack_examples_assets ALL
    COMMAND Python3::Interpreter -B "${CMAKE_CURRENT_SOURCE_DIR}/build_examples_o2r.py"
            "${CMAKE_CURRENT_BINARY_DIR}/mod/assets/linkspan.shaderpack_examples.o2r"
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/mod/assets/linkspan.shaderpack_examples.o2r"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/build_examples_o2r.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/prepare_kokiri_unbound.py"
    VERBATIM)

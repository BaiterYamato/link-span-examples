cmake_minimum_required(VERSION 3.26)
project(labpbr_pilot LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(SHIP_NATIVE_INCLUDE_DIR "" CACHE PATH "Diretório include do core Link-Span")
set(OOT_GRAPHICS_INCLUDE_DIR "" CACHE PATH "Headers A1 congelados do SDK gráfico")
set(OOT_NATIVE_LAYOUT_ID "" CACHE STRING "Layout ID do SDK aprovado")

if(NOT EXISTS "${SHIP_NATIVE_INCLUDE_DIR}/shiplua/native/ship_native_abi.h")
    message(FATAL_ERROR "Informe SHIP_NATIVE_INCLUDE_DIR com shiplua/native/ship_native_abi.h")
endif()
if(NOT EXISTS "${OOT_GRAPHICS_INCLUDE_DIR}/oot_graphics_services.h" OR
   NOT EXISTS "${OOT_GRAPHICS_INCLUDE_DIR}/oot_graphics_hooks.h")
    message(FATAL_ERROR "Informe OOT_GRAPHICS_INCLUDE_DIR com os headers gráficos A1")
endif()

add_library(labpbr_pilot_core STATIC kokiri_catalog.cpp provider.cpp)
target_include_directories(labpbr_pilot_core PUBLIC "${SHIP_NATIVE_INCLUDE_DIR}" "${OOT_GRAPHICS_INCLUDE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}")
if(MINGW OR CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(labpbr_pilot_core PRIVATE -Wall -Wextra)
endif()

add_library(labpbr_pilot SHARED kokiri_catalog.cpp provider.cpp)
target_include_directories(labpbr_pilot PRIVATE "${SHIP_NATIVE_INCLUDE_DIR}" "${OOT_GRAPHICS_INCLUDE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}")
set_target_properties(labpbr_pilot PROPERTIES PREFIX "")
if(MINGW)
    target_compile_options(labpbr_pilot PRIVATE -Wall -Wextra)
    target_link_options(labpbr_pilot PRIVATE -static -static-libgcc -static-libstdc++)
endif()

enable_testing()
add_executable(labpbr_pilot_provider_tests provider_tests.cpp)
target_include_directories(labpbr_pilot_provider_tests PRIVATE "${SHIP_NATIVE_INCLUDE_DIR}" "${OOT_GRAPHICS_INCLUDE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(labpbr_pilot_provider_tests PRIVATE labpbr_pilot_core)
if(MINGW)
    target_compile_options(labpbr_pilot_provider_tests PRIVATE -Wall -Wextra)
    target_link_options(labpbr_pilot_provider_tests PRIVATE -static -static-libgcc -static-libstdc++)
endif()
add_test(NAME labpbr_pilot_provider COMMAND labpbr_pilot_provider_tests)
set_tests_properties(labpbr_pilot_provider PROPERTIES TIMEOUT 30)

find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    add_test(NAME labpbr_pilot_catalog COMMAND Python3::Interpreter -B "${CMAKE_CURRENT_SOURCE_DIR}/catalog_tests.py")
endif()

if(OOT_NATIVE_LAYOUT_ID)
    string(LENGTH "${OOT_NATIVE_LAYOUT_ID}" layout_length)
    if(NOT layout_length EQUAL 64 OR OOT_NATIVE_LAYOUT_ID MATCHES "[^0-9a-fA-F]")
        message(FATAL_ERROR "OOT_NATIVE_LAYOUT_ID deve conter 64 caracteres hexadecimais")
    endif()
    if(WIN32)
        set(PROVIDER_PLATFORM "win64")
        set(PROVIDER_LIBRARY "labpbr_pilot.dll")
    elseif(APPLE)
        set(PROVIDER_PLATFORM "macos")
        set(PROVIDER_LIBRARY "labpbr_pilot.dylib")
    else()
        set(PROVIDER_PLATFORM "linux64")
        set(PROVIDER_LIBRARY "labpbr_pilot.so")
    endif()
    configure_file(manifest.toml.in "${CMAKE_CURRENT_BINARY_DIR}/mod/manifest.toml" @ONLY)
    configure_file(main.lua "${CMAKE_CURRENT_BINARY_DIR}/mod/main.lua" COPYONLY)
    if(Python3_Interpreter_FOUND)
        add_custom_target(labpbr_pilot_assets ALL
            COMMAND Python3::Interpreter -B "${CMAKE_CURRENT_SOURCE_DIR}/generate_procedural_maps.py"
                    "${CMAKE_CURRENT_BINARY_DIR}/mod/assets/linkspan.labpbr_pilot.o2r"
            BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/mod/assets/linkspan.labpbr_pilot.o2r"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/generate_procedural_maps.py"
                    "${CMAKE_CURRENT_SOURCE_DIR}/data/kokiri-labpbr.json"
            VERBATIM)
    endif()
endif()

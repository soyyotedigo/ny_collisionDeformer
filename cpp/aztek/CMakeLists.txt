cmake_minimum_required(VERSION 3.20)
project(nyCollisionDeformerAztek LANGUAGES CXX)

# The plug-in for Aztek (https://github.com/srlegrand/Aztek), built with the kit
# in Aztek's source (its devkit folder). Use the source of the Aztek you run:
# the kit's plug-in ABI must match it.
#
#   cmake -S cpp/aztek -B build/aztek -DAZTEK_SOURCE=C:/repos/Aztek
#   cmake --build build/aztek --config Release
#
# Writes cpp/aztek/plug-ins/nyCollisionDeformer.dll (.so on Linux) and copies
# nyCollision_procs.mel to cpp/aztek/scripts. Aztek has no TBB: the parallel
# loops run on std::thread (NYCOL_NO_TBB, see source/Parallel.h).
set(AZTEK_SOURCE "" CACHE PATH "Aztek source checkout (with devkit/)")
if(NOT EXISTS "${AZTEK_SOURCE}/devkit/cmake/AztekDevkitConfig.cmake")
    message(FATAL_ERROR "Set AZTEK_SOURCE to an Aztek source checkout (devkit/cmake not found under '${AZTEK_SOURCE}')")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(AztekDevkit REQUIRED CONFIG PATHS "${AZTEK_SOURCE}/devkit/cmake" NO_DEFAULT_PATH)

set(SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../source")
aztek_add_plugin(nyCollisionDeformer
    SOURCES "${SOURCE_DIR}/main.cpp" "${SOURCE_DIR}/CollisionDeformer.cpp"
    DEFINITIONS NYCOL_NO_TBB _USE_MATH_DEFINES)

set(OUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/plug-ins")
set_target_properties(nyCollisionDeformer PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${OUT_DIR}"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${OUT_DIR}"
    LIBRARY_OUTPUT_DIRECTORY "${OUT_DIR}"
    LIBRARY_OUTPUT_DIRECTORY_RELEASE "${OUT_DIR}")
if(MSVC)
    target_compile_options(nyCollisionDeformer PRIVATE /O2 /fp:fast /W3)
endif()

# The MEL procedures ship next to the plug-in: aztek/scripts.
add_custom_command(TARGET nyCollisionDeformer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/nyCollision_procs.mel"
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/nyCollision_procs.mel")

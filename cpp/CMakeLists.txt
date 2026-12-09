cmake_minimum_required(VERSION 3.20)
project(nyCollisionDeformer LANGUAGES CXX)

# Configure once per Maya version, e.g.:
#   cmake -S cpp -B build/2027 -G "Visual Studio 17 2022" -A x64 -DMAYA_VERSION=2027
#   cmake --build build/2027 --config Release
set(MAYA_VERSION "2027" CACHE STRING "Maya version to build against")
set(MAYA_LOCATION "C:/Program Files/Autodesk/Maya${MAYA_VERSION}" CACHE PATH "Maya install folder")

if(NOT EXISTS "${MAYA_LOCATION}/include/maya/MPxDeformerNode.h")
    message(FATAL_ERROR "Maya headers not found under ${MAYA_LOCATION}/include")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(nyCollisionDeformer SHARED
    source/main.cpp
    source/CollisionDeformer.cpp
    source/CollisionDeformer.h
    source/Parallel.h
)

set_target_properties(nyCollisionDeformer PROPERTIES
    SUFFIX ".mll"
    PREFIX ""
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_SOURCE_DIR}/maya${MAYA_VERSION}/plug-ins"
    LIBRARY_OUTPUT_DIRECTORY_RELEASE "${CMAKE_CURRENT_SOURCE_DIR}/maya${MAYA_VERSION}/plug-ins"
)

target_include_directories(nyCollisionDeformer PRIVATE "${MAYA_LOCATION}/include")
target_link_directories(nyCollisionDeformer PRIVATE "${MAYA_LOCATION}/lib")
target_link_libraries(nyCollisionDeformer PRIVATE OpenMaya OpenMayaAnim Foundation tbb12)

target_compile_definitions(nyCollisionDeformer PRIVATE
    NT_PLUGIN REQUIRE_IOSTREAM _USE_MATH_DEFINES _BOOL NOMINMAX TBB_USE_DEBUG=0)
target_compile_options(nyCollisionDeformer PRIVATE /O2 /fp:fast /MP /W3)
target_link_options(nyCollisionDeformer PRIVATE
    /export:initializePlugin /export:uninitializePlugin)

# The MEL procedures ship next to the plug-in: <version>/scripts.
add_custom_command(TARGET nyCollisionDeformer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_SOURCE_DIR}/scripts/nyCollision_procs.mel"
        "${CMAKE_CURRENT_SOURCE_DIR}/maya${MAYA_VERSION}/scripts/nyCollision_procs.mel")

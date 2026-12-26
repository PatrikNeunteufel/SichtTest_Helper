# ==============================================================================
# CMakeLists.txt – SichtTest_Helper (consumer of CMakeCraft)
# ==============================================================================
#
# The build system (CMakeCraft) is not in the repository: configuring fetches
# the pinned version (cmakecraft.pin) into .externals/. What is built is
# defined by Solution.json alone.
#
#   Change the version:          edit cmakecraft.pin
#   Develop the build system:    -DCMAKECRAFT_LOCAL_DIR=../CMakeCraft
#
# The line project(... LANGUAGES NONE) is mandatory (since CMakeCraft v0.13.0,
# otherwise E005): without it CMake puts a project() of its own BEFORE
# cmake_minimum_required() and sets up the compilers by old rules.
# Name and version still come from Solution.json.
#
# ==============================================================================

cmake_minimum_required(VERSION 3.26)
project(SichtTest_Helper LANGUAGES NONE)

include("${CMAKE_CURRENT_LIST_DIR}/CMakeCraftBootstrap.cmake")

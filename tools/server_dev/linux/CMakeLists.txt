cmake_minimum_required(VERSION 3.21)
project(UnityCoreLinuxServerDev LANGUAGES CXX)
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "Build against the supported Linux x86 open.mp release with a 32-bit compiler toolchain.")
endif()
set(UNITYCORE_OPENMP_SOURCE "" CACHE PATH "Source checkout matching the isolated open.mp release")
if(NOT EXISTS "${UNITYCORE_OPENMP_SOURCE}/SDK/CMakeLists.txt")
    message(FATAL_ERROR "Set UNITYCORE_OPENMP_SOURCE and initialize its SDK and Pawn dependencies.")
endif()
find_package(OpenSSL 3.0 REQUIRED COMPONENTS SSL Crypto)
add_subdirectory("${UNITYCORE_OPENMP_SOURCE}/SDK" "${CMAKE_CURRENT_BINARY_DIR}/openmp-sdk" EXCLUDE_FROM_ALL)
set(root "${CMAKE_CURRENT_SOURCE_DIR}/../../..")
add_library(UnityCoreServerDev MODULE
    ../pairing_component.cpp
    "${root}/src/asset_security.cpp"
    "${root}/src/dev_catalog.cpp"
    "${root}/src/native_assignment_plan.cpp"
    "${root}/src/asset_assignments.cpp"
    "${root}/src/assignment_events.cpp")
set_target_properties(UnityCoreServerDev PROPERTIES PREFIX "" CXX_VISIBILITY_PRESET hidden)
target_compile_features(UnityCoreServerDev PRIVATE cxx_std_20)
target_compile_definitions(UnityCoreServerDev PRIVATE UNITYCORE_LINUX_DEV=1 HAVE_STDINT_H=1 _FILE_OFFSET_BITS=64)
target_include_directories(UnityCoreServerDev PRIVATE "${root}/src")
target_include_directories(UnityCoreServerDev SYSTEM PRIVATE
    "${root}/third_party" "${UNITYCORE_OPENMP_SOURCE}/lib/pawn/source"
    "${UNITYCORE_OPENMP_SOURCE}/lib/pawn/source/linux")
target_link_libraries(UnityCoreServerDev PRIVATE OMP-SDK OpenSSL::SSL OpenSSL::Crypto)
target_link_options(UnityCoreServerDev PRIVATE LINKER:--exclude-libs,ALL LINKER:-z,defs)

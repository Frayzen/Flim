cmake_minimum_required(VERSION 3.10)
project(Flim)

# Build the Vulkan renderer (flim library, simulations, shaders). Turn it off to
# only build the mesh / function core (flim_fvm) and its tests, which only
# need Kokkos.
option(FLIM_BUILD_RENDERER "Build the Vulkan renderer and simulations" ON)

if(FLIM_BUILD_RENDERER)
  include(${CMAKE_SOURCE_DIR}/cmake/Dependencies.cmake)
endif()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wextra -Werror -pedantic -std=c++20")

if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -g -O2")
endif()

if(CMAKE_BUILD_TYPE EQUAL "DEBUG")
  find_package(VulkanValidationLayers REQUIRED)
endif(CMAKE_BUILD_TYPE EQUAL "DEBUG")

# Kokkos related

option(InstallKokkos FALSE)
if(InstallKokkos)
  set(kokkos_SOURCE_DIR ${CMAKE_CURRENT_BINARY_DIR}/kokkos)
  if(NOT EXISTS ${kokkos_SOURCE_DIR})
    execute_process(COMMAND git clone https://github.com/kokkos/kokkos -b
                            master --depth 1 ${kokkos_SOURCE_DIR})
  endif()
  add_subdirectory(${kokkos_SOURCE_DIR})
else()
  find_package(Kokkos REQUIRED)
endif()

# -----------------------------------------------------------------
# Enable ccache if available
# -----------------------------------------------------------------
option(UseCcache FALSE)
if(UseCcache)
  find_program(CCACHE_PROGRAM ccache)
  if(CCACHE_PROGRAM)
    message(STATUS "Found ccache: ${CCACHE_PROGRAM}")
    set(CMAKE_C_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
    set(CMAKE_CXX_COMPILER_LAUNCHER ${CCACHE_PROGRAM})
  else()
    message(WARNING "ccache not found. Proceeding with standard compilation.")
  endif()
endif()

# -----------------------------------------------------------------
# flim_fvm: 3D mesh + function language evaluated with Kokkos
# -----------------------------------------------------------------
file(GLOB_RECURSE fvm_sources src/fvm/*.cc)
add_library(flim_fvm ${fvm_sources})
target_include_directories(flim_fvm PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(flim_fvm PUBLIC Kokkos::kokkos)
# Optional: compressed .vtu files
find_package(ZLIB QUIET)
if(ZLIB_FOUND)
  target_link_libraries(flim_fvm PRIVATE ZLIB::ZLIB)
  target_compile_definitions(flim_fvm PRIVATE FLIM_HAVE_ZLIB)
else()
  message(STATUS "zlib not found: compressed .vtu files cannot be read")
endif()

enable_testing()
add_executable(fvm_tests tests/fvm_tests.cc)
target_link_libraries(fvm_tests PRIVATE flim_fvm)
add_test(NAME fvm_tests COMMAND fvm_tests)

if(NOT FLIM_BUILD_RENDERER)
  return()
endif()

# Fields are computed on the GPU, in memory shared with Vulkan. A Kokkos without
# GPU backend would silently run every kernel on the CPU.
option(FLIM_ALLOW_CPU "Accept a Kokkos without GPU backend (CPU kernels)" OFF)
if(NOT Kokkos_ENABLE_CUDA AND NOT Kokkos_ENABLE_HIP)
  if(NOT FLIM_ALLOW_CPU)
    message(FATAL_ERROR "Kokkos has no GPU backend (devices: ${Kokkos_DEVICES})."
                        " Install it with CUDA or HIP, or configure with "
                        "-DFLIM_ALLOW_CPU=ON to run the kernels on the CPU.")
  endif()
  message(WARNING "Kokkos has no GPU backend: kernels run on the CPU")
endif()

# -----------------------------------------------------------------
# flim: Vulkan renderer
# -----------------------------------------------------------------
file(GLOB_RECURSE sources src/*.cc)
list(FILTER sources EXCLUDE REGEX "${CMAKE_SOURCE_DIR}/src/fvm/.*")
add_library(flim ${sources})

target_link_libraries(flim ${Vulkan_LIBRARY} glfw Eigen3::Eigen assimp imgui
                      flim_fvm)
target_include_directories(flim PUBLIC ${CMAKE_SOURCE_DIR}/src)

if(Kokkos_ENABLE_HIP)
  find_package(HIP QUIET)
  if(HIP_FOUND)
    message(STATUS "Found HIP: " ${HIP_VERSION})
    target_link_libraries(flim hip::device hip::host)
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -I$ENV{ROCM_PATH}/include")
    # else() message( FATAL_ERROR "Could not find HIP. Ensure that HIP is either
    # installed in /opt/rocm/hip or the variable HIP_PATH is set to point to the
    # right location.")
  endif()
endif()

add_subdirectory(simulations)
add_subdirectory(shaders)

add_dependencies(flim shaders)

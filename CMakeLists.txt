cmake_minimum_required(VERSION 3.18)
project(WaveSim LANGUAGES CXX CUDA)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
	set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

set(CMAKE_CXX_STANDARD 17)
if(NOT DEFINED CMAKE_CUDA_ARCHITECTURES)
	set(CMAKE_CUDA_ARCHITECTURES 89)
endif()

find_package(OpenMP)

enable_testing()

add_subdirectory("src/wave")
add_subdirectory(tests)
add_subdirectory(bench)

# The window app needs SFML (lib/SFML submodule); the core, tests and bench do not.
if(TARGET wave)
	add_executable(WaveSim src/main.cpp)
	target_link_libraries(WaveSim PRIVATE wave)
endif()

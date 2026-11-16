cmake_policy(SET CMP0104 NEW)

# Core simulation: no window or SFML needed (used by the tests and the headless bench).
add_library(
	wavecore
	"world.cpp"
	"world.h"
	"function_generator.cpp"
	"function_generator.h"
	"calculate_wave_cuda.h"
	"calculate_wave_cuda.cu"
)

set_target_properties(
	wavecore PROPERTIES 
	CUDA_SEPARABLE_COMPILATION ON
)

target_include_directories(
	wavecore PUBLIC 
	${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_options(wavecore PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-O3>)

if(OpenMP_CXX_FOUND)
	target_link_libraries(wavecore PUBLIC OpenMP::OpenMP_CXX)
endif()

if(EXISTS "${CMAKE_SOURCE_DIR}/lib/SFML/CMakeLists.txt")
	add_library(
		wave
		"display.cpp"
		"display.h"
		"benchmark.h"
		"benchmark.cpp"
	)

	set(SFML_BUILD_EXAMPLES OFF CACHE BOOL "")
	set(SFML_BUILD_TESTS OFF CACHE BOOL "")
	set(SFML_BUILD_DOC OFF CACHE BOOL "")
	set(SFML_BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/sfml-build")
	add_subdirectory("${CMAKE_SOURCE_DIR}/lib/SFML" ${SFML_BINARY_DIR})

	target_link_libraries(
		wave PUBLIC
		wavecore
		sfml-graphics
		sfml-window
		sfml-system
	)
endif()

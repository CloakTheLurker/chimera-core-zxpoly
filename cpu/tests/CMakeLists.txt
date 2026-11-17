cmake_minimum_required(VERSION 3.5)

# Headless Z80 test runner. Builds the real z80/ core and devices/device.cpp,
# with a test-only device shim in place of the platform devices.
project(usp_z80_tests C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()

set(USP_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/..)

# Vendored Brotli decoder (google/brotli, MIT). Used to read the SingleStep test cases.
set(BROTLI_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/brotli/c)
set(BROTLI_SOURCES
	${BROTLI_ROOT}/common/constants.c
	${BROTLI_ROOT}/common/context.c
	${BROTLI_ROOT}/common/dictionary.c
	${BROTLI_ROOT}/common/platform.c
	${BROTLI_ROOT}/common/shared_dictionary.c
	${BROTLI_ROOT}/common/transform.c
	${BROTLI_ROOT}/dec/bit_reader.c
	${BROTLI_ROOT}/dec/decode.c
	${BROTLI_ROOT}/dec/huffman.c
	${BROTLI_ROOT}/dec/prefix.c
	${BROTLI_ROOT}/dec/state.c
	${BROTLI_ROOT}/dec/static_init.c
)

add_executable(usp_z80_tests
	${USP_ROOT}/z80/z80.cpp
	${USP_ROOT}/z80/z80_opcodes.cpp
	${USP_ROOT}/z80/z80_op_tables.cpp
	${USP_ROOT}/devices/device.cpp
	shim/device_shim.cpp
	harness/z80_harness.cpp
	harness/program_runner.cpp
	suites/program_suites.cpp
	suites/state.cpp
	suites/instruction_suites.cpp
	suites/interrupt_suite.cpp
	suites/singlestep_suite.cpp
	suites/zx_timing_suite.cpp
	main.cpp
	${BROTLI_SOURCES}
)

target_include_directories(usp_z80_tests PRIVATE ${USP_ROOT} ${BROTLI_ROOT}/include)
target_compile_options(usp_z80_tests PRIVATE -Wall -Wno-unused-function -Wno-unused-variable)

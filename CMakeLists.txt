cmake_minimum_required(VERSION 3.24)
project(soda-sst-system CXX)

# SST elements of the system. Configure with:
#   cmake -S . -B build/elements -DVERILATOR_SST_SRC=../verilator-sst
# and put build/elements on SST_LIB_PATH (scripts/env.sh does).

set(VERILATOR_SST_SRC "" CACHE PATH "verilator-sst source tree (for verilatorSSTAPI.h)")
if(NOT EXISTS "${VERILATOR_SST_SRC}/verilator-sst-element/verilatorSSTAPI.h")
  message(FATAL_ERROR "set VERILATOR_SST_SRC to a verilator-sst checkout")
endif()

find_program(SST_CONFIG sst-config REQUIRED)
execute_process(COMMAND ${SST_CONFIG} --prefix OUTPUT_VARIABLE SST_PREFIX OUTPUT_STRIP_TRAILING_WHITESPACE)
execute_process(COMMAND ${SST_CONFIG} --CXX OUTPUT_VARIABLE SST_CXX OUTPUT_STRIP_TRAILING_WHITESPACE)
execute_process(COMMAND ${SST_CONFIG} --ELEMENT_CXXFLAGS OUTPUT_VARIABLE SST_CXXFLAGS OUTPUT_STRIP_TRAILING_WHITESPACE)
separate_arguments(SST_CXXFLAGS)

add_library(sodakernel SHARED src/BambuKernelHost.cpp src/BambuKernelHost.h)
set_property(TARGET sodakernel PROPERTY CXX_STANDARD 17)
target_include_directories(sodakernel PRIVATE src
  ${VERILATOR_SST_SRC}/verilator-sst-element ${SST_PREFIX}/include)
target_compile_options(sodakernel PRIVATE ${SST_CXXFLAGS})
# SST and verilator-sst symbols resolve when SST loads the library
target_link_options(sodakernel PRIVATE -undefined dynamic_lookup)

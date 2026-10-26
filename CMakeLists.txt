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

# the Vanadis headers (the RoCC interface) come from the SST elements source
set(SST_ELEMENTS_SRC "$ENV{SST_HOME}/elements-src/sst-elements/src" CACHE PATH "sst-elements source tree (src/)")
if(NOT EXISTS "${SST_ELEMENTS_SRC}/sst/elements/vanadis/rocc/vroccinterface.h")
  message(FATAL_ERROR "set SST_ELEMENTS_SRC to the src/ directory of an sst-elements source tree")
endif()

# the kernel engine and the device helper are compiled once and go into both element libraries
add_library(bambu_engine OBJECT src/BambuKernelEngine.cpp src/BambuKernelEngine.h src/BambuImage.cpp src/BambuImage.h
  src/BambuKernelDevice.cpp src/BambuKernelDevice.h)
set_property(TARGET bambu_engine PROPERTY CXX_STANDARD 17)
set_property(TARGET bambu_engine PROPERTY POSITION_INDEPENDENT_CODE ON)
target_include_directories(bambu_engine PRIVATE src ${VERILATOR_SST_SRC}/verilator-sst-element ${SST_PREFIX}/include)
target_compile_options(bambu_engine PRIVATE ${SST_CXXFLAGS})

add_library(sodakernel SHARED
  $<TARGET_OBJECTS:bambu_engine>
  src/BambuKernelHost.cpp src/BambuKernelHost.h
  src/BambuKernelRoCC.cpp src/BambuKernelRoCC.h)
set_property(TARGET sodakernel PROPERTY CXX_STANDARD 17)
target_include_directories(sodakernel PRIVATE src
  ${VERILATOR_SST_SRC}/verilator-sst-element ${SST_PREFIX}/include ${SST_ELEMENTS_SRC})
target_compile_options(sodakernel PRIVATE ${SST_CXXFLAGS})
# SST and verilator-sst symbols resolve when SST loads the library
target_link_options(sodakernel PRIVATE -undefined dynamic_lookup)

# ---- Rev coprocessors. They need the Rev headers (declarations only; Rev's own library supplies
# the code when SST loads it) and a Rev that forwards init/setup to its coprocessor (branch
# coproc-init of the Rev repository) ----
set(REV_SRC "$ENV{HOME}/git/rev" CACHE PATH "Rev source tree")
if(EXISTS "${REV_SRC}/include/RevCoProc.h")
  add_library(sodarev SHARED $<TARGET_OBJECTS:bambu_engine>
    src/rev/RevSpikeCoProc.cpp src/rev/RevSpikeCoProc.h
    src/rev/BambuKernelRevCoProc.cpp src/rev/BambuKernelRevCoProc.h)
  set_property(TARGET sodarev PROPERTY CXX_STANDARD 17)
  target_include_directories(sodarev PRIVATE src src/rev ${VERILATOR_SST_SRC}/verilator-sst-element
    ${REV_SRC}/include ${REV_SRC}/common/include
    ${REV_SRC}/SST_SRC ${SST_PREFIX} ${SST_PREFIX}/include)
  target_compile_options(sodarev PRIVATE ${SST_CXXFLAGS} -frounding-math -ftrapping-math)
  target_link_options(sodarev PRIVATE -undefined dynamic_lookup)

  # an example of a coprocessor built on Rev's RevMemCoProc (examples/rev_memcoproc), no bambu in it
  add_library(sodaexample SHARED examples/rev_memcoproc/SumCoProc.cpp examples/rev_memcoproc/SumCoProc.h)
  set_property(TARGET sodaexample PROPERTY CXX_STANDARD 17)
  target_include_directories(sodaexample PRIVATE examples/rev_memcoproc
    ${REV_SRC}/include ${REV_SRC}/common/include ${REV_SRC}/SST_SRC ${SST_PREFIX} ${SST_PREFIX}/include)
  target_compile_options(sodaexample PRIVATE ${SST_CXXFLAGS} -frounding-math -ftrapping-math)
  target_link_options(sodaexample PRIVATE -undefined dynamic_lookup)
else()
  message(STATUS "Rev not found at ${REV_SRC}: not building the Rev coprocessors")
endif()

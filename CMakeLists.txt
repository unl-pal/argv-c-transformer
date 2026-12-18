# SPDX-FileCopyrightText: Copyright (C) 2026 The ARG-V Project
#
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20)

if(APPLE)
  set(LLVM_HOMEBREW_NAMES llvm llvm@22 llvm@21 llvm@20)
  foreach(brew_prefix /opt/homebrew/opt /usr/local/opt)
    foreach(llvm_name ${LLVM_HOMEBREW_NAMES})
      if(EXISTS "${brew_prefix}/${llvm_name}")
        set(LLVM_HOMEBREW_PREFIX "${brew_prefix}/${llvm_name}")
        break()
      endif()
    endforeach()
    if(LLVM_HOMEBREW_PREFIX)
      break()
    endif()
  endforeach()
  if(NOT LLVM_HOMEBREW_PREFIX)
    message(FATAL_ERROR "No Homebrew LLVM found (looked for: ${LLVM_HOMEBREW_NAMES}). Install with: brew install llvm")
  endif()

  set(CMAKE_CXX_COMPILER "${LLVM_HOMEBREW_PREFIX}/bin/clang++")
  set(CMAKE_C_COMPILER "${LLVM_HOMEBREW_PREFIX}/bin/clang")
  list(APPEND CMAKE_PREFIX_PATH "${LLVM_HOMEBREW_PREFIX}")
elseif(NOT DEFINED CMAKE_CXX_COMPILER AND NOT DEFINED ENV{CXX})
  # This project links libclang-cpp/libLLVM and compiles against Clang's C++
  # headers directly, so it must be built with clang, not whatever CMake's
  # default search would otherwise pick (e.g. GCC on most Linux distros).
  find_program(ARGV_C_CLANGXX NAMES clang++-22 clang++-21 clang++-20 clang++)
  find_program(ARGV_C_CLANG NAMES clang-22 clang-21 clang-20 clang)
  if(ARGV_C_CLANGXX AND ARGV_C_CLANG)
    set(CMAKE_CXX_COMPILER "${ARGV_C_CLANGXX}")
    set(CMAKE_C_COMPILER "${ARGV_C_CLANG}")
  else()
    message(WARNING "No clang found on PATH. This project requires clang/LLVM "
      "20+ and will likely fail to build with CMake's default compiler. "
      "Install clang or point cmake at one: "
      "CXX=clang++ CC=clang cmake -B build -S .")
  endif()
endif()

set(CMAKE_CXX_STANDARD 20)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE) # unset means -O0
endif()
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

project(
  argv-argc-transformer
  VERSION 0.1.0
  LANGUAGES C CXX
)

find_package(LLVM REQUIRED)
if(LLVM_PACKAGE_VERSION VERSION_LESS "20")
  message(FATAL_ERROR "LLVM 20 required, found ${LLVM_PACKAGE_VERSION}")
endif()

link_directories(${LLVM_LIBRARY_DIRS})
# The builtin headers matching the libclang linked below, so no clang on PATH is needed to find them
add_compile_definitions(
  ARGV_C_BUILD_RESOURCE_DIR="${LLVM_LIBRARY_DIR}/clang/${LLVM_VERSION_MAJOR}")

set(LLVM_LIBS LLVM LLVMSupport clang-cpp clang)

set(HEADERS_FILTER src/filter/include)
set(HEADERS_TRANSFORM src/transform/include)
set(HEADERS_VERIFY src/verify/include)
set(HEADERS_COMMON src/common/include)

set(SOURCE_COMMON
  src/common/HavocPolicy.cpp
)

set(SOURCE_FILTER
  src/filter/CountingConsumer.cpp
  src/filter/CountingVisitor.cpp
  src/filter/FilterAction.cpp
  src/filter/Filterer.cpp
  src/filter/FilterFunctionsConsumer.cpp
  src/filter/HeaderClosure.cpp
  src/filter/RemoveConsumer.cpp
  src/filter/RemoveVisitor.cpp
)

set(SOURCE_TRANSFORM
  src/transform/AddStdIncludesConsumer.cpp
  src/transform/MainGenConsumer.cpp
  src/transform/HavocCallsVisitor.cpp
  src/transform/HavocCallsConsumer.cpp
  src/transform/IndexUsage.cpp
  src/transform/TransformAction.cpp
  src/transform/Transformer.cpp
  src/transform/UnknownTypeDiagConsumer.cpp
)

set(SOURCE_VERIFY
  src/verify/HarnessSplitConsumer.cpp
  src/verify/Verifier.cpp
  src/verify/VerifyAction.cpp
  src/verify/VerifyFunctionsConsumer.cpp
)

add_library(common_lib STATIC ${SOURCE_COMMON})
target_include_directories(common_lib SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS} ${HEADERS_COMMON})
target_link_libraries(common_lib PRIVATE ${LLVM_LIBS})

# filter_lib / transform_lib / verify_lib let the test binaries link the
# pipelines without pulling in main()
add_library(filter_lib STATIC ${SOURCE_FILTER})
target_include_directories(filter_lib SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS} ${HEADERS_FILTER} ${HEADERS_COMMON})
target_link_libraries(filter_lib PRIVATE common_lib ${LLVM_LIBS})

add_library(transform_lib STATIC ${SOURCE_TRANSFORM})
target_include_directories(transform_lib SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS} ${HEADERS_TRANSFORM} ${HEADERS_COMMON})
target_link_libraries(transform_lib PRIVATE common_lib ${LLVM_LIBS})

# verify reuses the filter's counting/removal consumers, hence HEADERS_FILTER
# and the filter_lib link
add_library(verify_lib STATIC ${SOURCE_VERIFY})
target_include_directories(verify_lib SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS} ${HEADERS_VERIFY} ${HEADERS_FILTER} ${HEADERS_COMMON})
target_link_libraries(verify_lib PRIVATE filter_lib ${LLVM_LIBS})

# Stamped into each benchmark. Captured at configure time, so a dev build that
# commits without reconfiguring keeps the previous hash.
execute_process(
  COMMAND git rev-parse --short=12 HEAD
  WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
  OUTPUT_VARIABLE ARGV_C_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT ARGV_C_COMMIT)
  set(ARGV_C_COMMIT "unknown") # tarball build, no git
endif()
target_compile_definitions(verify_lib PRIVATE
  ARGV_C_VERSION="${PROJECT_VERSION}" ARGV_C_COMMIT="${ARGV_C_COMMIT}")

add_executable(filter src/filter/main.cpp)
add_executable(transform src/transform/main.cpp)
add_executable(verify src/verify/main.cpp)
# full binary that runs the entire pipeline:
add_executable(argv-c src/full/main.cpp)

target_include_directories(filter SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS} ${HEADERS_FILTER} ${HEADERS_COMMON})
target_include_directories(transform SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS} ${HEADERS_TRANSFORM} ${HEADERS_COMMON})
target_include_directories(verify SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS} ${HEADERS_VERIFY} ${HEADERS_FILTER} ${HEADERS_COMMON})
target_include_directories(argv-c SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS} ${HEADERS_VERIFY} ${HEADERS_TRANSFORM} ${HEADERS_FILTER} ${HEADERS_COMMON})

target_link_libraries(filter PRIVATE filter_lib ${LLVM_LIBS})
target_link_libraries(transform PRIVATE transform_lib ${LLVM_LIBS})
target_link_libraries(verify PRIVATE verify_lib filter_lib ${LLVM_LIBS})
target_link_libraries(argv-c PRIVATE filter_lib transform_lib verify_lib ${LLVM_LIBS})

if(UNIX)
  # Homebrew will install a different linker so search explicitly and pass -B
  find_program(ARGV_C_LLD_LINKER NAMES ld.lld ld64.lld lld
    PATHS "${LLVM_TOOLS_BINARY_DIR}" "${LLVM_HOMEBREW_PREFIX}/bin")
  if(ARGV_C_LLD_LINKER)
    get_filename_component(ARGV_C_LLD_DIR "${ARGV_C_LLD_LINKER}" DIRECTORY)
    string(APPEND CMAKE_EXE_LINKER_FLAGS " -B${ARGV_C_LLD_DIR}")
    set_property(TARGET filter PROPERTY LINKER_TYPE LLD)
    set_property(TARGET transform PROPERTY LINKER_TYPE LLD)
    set_property(TARGET verify PROPERTY LINKER_TYPE LLD)
    set_property(TARGET argv-c PROPERTY LINKER_TYPE LLD)
  else()
    message(WARNING "lld not found; falling back to the platform default linker")
  endif()
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra -Wunused -fcolor-diagnostics")
endif()

enable_testing()
add_subdirectory(tests)

# Only argv-c is meant for a normal user's install
install(TARGETS argv-c)

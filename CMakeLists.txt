cmake_minimum_required( VERSION 3.13 FATAL_ERROR )
project( EDABK_HEVC LANGUAGES CXX )

find_program( CCACHE_FOUND ccache )
if( CCACHE_FOUND )
  message( STATUS "ccache found. using it." )
  set_property( GLOBAL PROPERTY RULE_LAUNCH_COMPILE ccache )
  set_property( GLOBAL PROPERTY RULE_LAUNCH_LINK ccache )
endif()

if( NOT CMAKE_BUILD_TYPE )
  set( CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type: Debug Release RelWithDebInfo MinSizeRel" FORCE )
endif()

if( CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU" )
  option( USE_ADDRESS_SANITIZER "Compile and link with -fsanitize=address" OFF )
endif()
option( EDABK_RMD_RECON_REF "Rank Gradient10 on reconstructed edges at PU visit" OFF )
if( EDABK_RMD_RECON_REF )
  add_compile_definitions( EDABK_RMD_RECON_REF=1 )
endif()

option( EDABK_ENABLE_BENCH_COUNTERS "Enable optional hardware-load counters (TU/RDOQ/CABAC per CTU)" OFF )

if( EDABK_ENABLE_BENCH_COUNTERS )
  add_compile_definitions( EDABK_ENABLE_BENCH_COUNTERS=1 )
endif()

set( CMAKE_CXX_STANDARD 17 )
set( CMAKE_CXX_STANDARD_REQUIRED ON )
set( CMAKE_POSITION_INDEPENDENT_CODE TRUE )
set_property( GLOBAL PROPERTY USE_FOLDERS ON )

set( CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin" )
set( CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib" )

if( MSVC )
  add_compile_options( /W3 /WX /wd4996 /MP /EHsc )
elseif( CMAKE_CXX_COMPILER_ID MATCHES "Clang" )
  add_compile_options( -Wall -Werror -Wno-unknown-attributes -Wno-deprecated-register
                       -Wno-pessimizing-move -Wno-absolute-value -Wno-unused-const-variable )
  if( APPLE )
    add_compile_options( -Wno-deprecated-declarations )
  endif()
elseif( CMAKE_CXX_COMPILER_ID STREQUAL "GNU" )
  add_compile_options( -Wall -fdiagnostics-show-option -Werror -Wno-sign-compare -Wno-class-memaccess )
endif()

if( USE_ADDRESS_SANITIZER )
  add_compile_options( -fsanitize=address )
  add_link_options( -fsanitize=address )
endif()

add_subdirectory( "source/Lib/CommonLib" )
add_subdirectory( "source/Lib/EncoderLib" )
add_subdirectory( "source/App/EncApp" )

include( CTest )
if( BUILD_TESTING )
  find_package( Python3 3.10 COMPONENTS Interpreter REQUIRED )
  add_subdirectory( "source/App/ModelTests" )
  add_test( NAME ModelTests COMMAND ModelTests )
  if( EDABK_RMD_RECON_REF )
    set( EDABK_CLI_VECTOR_ARGS --rmd-recon-ref )
  endif()
  add_test(
    NAME CliIoRegression
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test/test_cli_io.py"
            --encoder $<TARGET_FILE:EncApp> --require-hm-decoder ${EDABK_CLI_VECTOR_ARGS}
  )
  add_test(
    NAME BenchmarkUtilsTest
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/test/test_benchmark_edabk.py" -v
  )
endif()

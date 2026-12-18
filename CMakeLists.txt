cmake_minimum_required(VERSION 3.16)
project(PanGenie)

set (CMAKE_CXX_STANDARD 20)

enable_testing()

find_package(PkgConfig REQUIRED)
find_package(ZLIB REQUIRED)
find_package(cereal REQUIRED)
pkg_check_modules(JELLYFISH REQUIRED jellyfish-2.0)

link_directories(${JELLYFISH_LIBRARY_DIRS} ${ZLIB_LIBRARY_DIRS} ${cereal_LIBRARY_DIRS})

include_directories(${JELLYFISH_INCLUDE_DIRS} ${ZLIB_INCLUDE_DIRS} ${cereal_INCLUDE_DIRS} ${CMAKE_BINARY_DIR}/src)
add_compile_options(${JELLYFISH_CFLAGS_OTHER})

option(PANGENIE_ACCELERATION "Build Linux Rust read prefetch and two-stream support" ON)
if(PANGENIE_ACCELERATION)
    include(acceleration.cmake)
endif()
set(CMAKE_CXX_FLAGS "-Wall -Wextra -Wno-long-long -Wno-unknown-pragmas -O3 -I${ZLIB_INCLUDE_DIRS}")

add_subdirectory(src)
add_subdirectory(tests)
if(PANGENIE_ACCELERATION)
    target_link_libraries(PanGenieLib pg_io)
    target_link_libraries(tests pg_io)
endif()

add_custom_target(check COMMAND ${CMAKE_CTEST_COMMAND} DEPENDS tests)

get_property(dirs DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} PROPERTY INCLUDE_DIRECTORIES)
foreach(dir ${dirs})
	message(STATUS "${dir}")
endforeach()

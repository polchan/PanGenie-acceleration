find_package(Threads REQUIRED)
find_path(PARSER_ROOT jellyfish/mer_overlap_sequence_parser.hpp
          HINTS ${JELLYFISH_INCLUDE_DIRS} NO_DEFAULT_PATH)
if(NOT PARSER_ROOT)
    message(FATAL_ERROR "Jellyfish parser header missing from pkg-config include directories")
endif()

# Jellyfish 2.2.10 updates two statistics from different input streams.
# Adapt a build-local copy only. Preserve the dependency's notices.
set(parser jellyfish/mer_overlap_sequence_parser.hpp)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PARSER_ROOT}/${parser}")
file(READ "${PARSER_ROOT}/${parser}" header)
foreach(counter IN ITEMS files_read_ reads_read_)
    if(NOT header MATCHES "size_t[ \t]+${counter};")
        message(FATAL_ERROR "Unrecognized Jellyfish counter ${counter}. Use 2.2.10 or disable acceleration.")
    endif()
    string(REGEX REPLACE "size_t[ \t]+${counter};" "std::atomic<size_t> ${counter};" header "${header}")
endforeach()
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/compat/jellyfish")
file(WRITE "${CMAKE_BINARY_DIR}/compat/${parser}" "// Local change: atomic read and file counters\n#include <atomic>\n${header}")
include_directories(BEFORE "${CMAKE_BINARY_DIR}/compat")
add_compile_definitions(PANGENIE_ACCELERATION)

set(PGIO_LIBRARY "" CACHE FILEPATH "Optional prebuilt libpgio.a for a separate Rust build host")
add_library(pg_io INTERFACE)
if(NOT PGIO_LIBRARY)
    find_program(CARGO cargo)
    if(NOT CARGO)
        message(FATAL_ERROR "Install Cargo or configure -DPANGENIE_ACCELERATION=OFF")
    endif()
    set(PGIO_LIBRARY "${CMAKE_BINARY_DIR}/cargo/release/libpgio.a")
    add_custom_command(OUTPUT "${PGIO_LIBRARY}"
        COMMAND "${CARGO}" build --release --locked --target-dir "${CMAKE_BINARY_DIR}/cargo"
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/rust"
        DEPENDS rust/io.rs rust/Cargo.toml rust/Cargo.lock VERBATIM)
    add_custom_target(pg_archive DEPENDS "${PGIO_LIBRARY}")
    add_dependencies(pg_io pg_archive)
endif()
target_link_libraries(pg_io INTERFACE "${PGIO_LIBRARY}" Threads::Threads ${CMAKE_DL_LIBS} m rt)

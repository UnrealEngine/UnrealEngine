cmake_minimum_required(VERSION 3.10)
PROJECT(SYMLIBS)

set(SRC_FILES
    syms/symslib.c
)

add_library(syms STATIC ${SRC_FILES})
target_include_directories(syms PUBLIC ${CMAKE_SOURCE_DIR})

# syms_elf_parser.c includes zlib.h. The library itself is linked by SymsLib.Build.cs.
target_include_directories(syms PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../ThirdParty/zlib/1.3)

if(NOT MSVC)
    # Lets the final link drop unused parts of the library
    target_compile_options(syms PRIVATE -ffunction-sections -fdata-sections)

    # Release libraries ship without debug info, as before. Toolchain files such as the shared Unix one add -g to every
    # configuration, and target options come after them on the command line, so -g0 wins.
    target_compile_options(syms PRIVATE $<$<CONFIG:Release>:-g0>)
endif()

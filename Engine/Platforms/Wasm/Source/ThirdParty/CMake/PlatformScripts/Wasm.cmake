# Copyright Epic Games, Inc. All Rights Reserved.

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_VERSION 1)
set(CMAKE_CONFIGURATION_TYPES Debug Release CACHE STRING "" FORCE)

file(TO_CMAKE_PATH "$ENV{EMSDK}" EMSDK)

if(NOT EXISTS ${EMSDK})
	message(FATAL_ERROR "EMSDK environment variable must point to the SDK (Try running 'emsdk_env.bat' or 'source emsdk_env.sh')")
endif()

# message(FATAL_ERROR "PARAMS ${UE_FLAGS_ARCH}" )

string(CONCAT UE_FLAGS
	" -fPIC"
	" -g"
	" -v"
	${UE_FLAGS_ARCH}
	)

string(CONCAT UE_FLAGS_RELEASE
	" -O3"
	" -DNDEBUG"
	)

string(CONCAT UE_FLAGS_DEBUG
	" -O0"
	" -D_DEBUG"
	" -DDEBUG"
	)


set(CMAKE_C_FLAGS           "${UE_FLAGS}"         CACHE STRING "C Flags"           FORCE)
set(CMAKE_CXX_FLAGS         "${UE_FLAGS}"         CACHE STRING "C++ Flags"         FORCE)
set(CMAKE_C_FLAGS_DEBUG     "${UE_FLAGS_DEBUG}"   CACHE STRING "C Debug Flags"     FORCE)
set(CMAKE_CXX_FLAGS_DEBUG   "${UE_FLAGS_DEBUG}"   CACHE STRING "C++ Debug Flags"   FORCE)
set(CMAKE_C_FLAGS_RELEASE   "${UE_FLAGS_RELEASE}" CACHE STRING "C Release Flags"   FORCE)
set(CMAKE_CXX_FLAGS_RELEASE "${UE_FLAGS_RELEASE}" CACHE STRING "C++ Release Flags" FORCE)

SET(CMAKE_C_COMPILER   "${EMSDK}/upstream/emscripten/emcc.bat"   CACHE PATH "C Compiler")
SET(CMAKE_CXX_COMPILER "${EMSDK}/upstream/emscripten/emcc.bat" CACHE PATH "C++ Compiler")

set(CMAKE_AR           "${EMSDK}/upstream/emscripten/emar.bat"      CACHE PATH "Archive")
#set(CMAKE_LINKER       "${EMSDK}"      CACHE PATH "Linker")
# set(CMAKE_AS           "${EMSDK}"      CACHE PATH "Assembler")
set(CMAKE_NM           "${EMSDK}/upstream/emscripten/emnm.bat"      CACHE PATH "NM")
#set(CMAKE_OBJCOPY      "${EMSDK}" CACHE PATH "ObjCopy")
set(CMAKE_OBJDUMP      "${EMSDK}/upstream/emscripten/emdump.bat" CACHE PATH "ObjDump")

SET(CMAKE_SHARED_LIBRARY_PREFIX_C   "lib")
SET(CMAKE_SHARED_LIBRARY_PREFIX_CXX "lib")
SET(CMAKE_STATIC_LIBRARY_PREFIX_C   "lib")
SET(CMAKE_STATIC_LIBRARY_PREFIX_CXX "lib")
SET(CMAKE_STATIC_LIBRARY_SUFFIX_C   ".a")
SET(CMAKE_STATIC_LIBRARY_SUFFIX_CXX ".a")

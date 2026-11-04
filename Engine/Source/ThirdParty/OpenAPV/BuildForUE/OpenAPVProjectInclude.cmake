# Copyright Epic Games, Inc. All Rights Reserved.

# Passed as -DCMAKE_PROJECT_INCLUDE (BuildCMakeLib's -CMakeProjectIncludeFile sets a variable CMake ignores).

# src/CMakeLists.txt picks the SIMD sources (NEON or SSE/AVX) from CMAKE_SYSTEM_PROCESSOR, which on macOS is the
# host CPU. Build one architecture at a time and make the processor match it.
if(APPLE AND CMAKE_OSX_ARCHITECTURES MATCHES "^(arm64|x86_64)$")
	set(CMAKE_SYSTEM_PROCESSOR ${CMAKE_OSX_ARCHITECTURES})
endif()

# src/CMakeLists.txt pins the static library to ${CMAKE_BINARY_DIR}/lib, which BuildCMakeLib deletes with the
# intermediates. Point it back at BuildCMakeLib's output directory once all targets exist. The per-config
# properties stop multi-config generators (Xcode) from adding a Release subfolder.
cmake_language(DEFER DIRECTORY ${CMAKE_SOURCE_DIR} CALL
	set_target_properties oapv PROPERTIES
		ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
		ARCHIVE_OUTPUT_DIRECTORY_RELEASE "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}"
		ARCHIVE_OUTPUT_DIRECTORY_DEBUG "${CMAKE_ARCHIVE_OUTPUT_DIRECTORY}")

# Copyright Epic Games, Inc. All Rights Reserved.

string(CONCAT UE_FLAGS_ARCH
	" -sMEMORY64"
	" -Wno-experimental"
	)

# Required for Wasm.cmake to be found.
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}")
include(Wasm)

# Copyright Epic Games, Inc. All Rights Reserved.

# Toolchain for the simulator, which has no file in ThirdParty/CMake/PlatformScripts.
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_LIST_DIR}/../../../CMake")
include(PlatformScripts/VisionOS)

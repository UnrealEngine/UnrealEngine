// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AutoRTFM/CAPI.h"
#include "AutoRTFM/Defines.h"

#include <cstddef>

// Enabled by UnrealBuildTool for targets built with bAutoRTFMCoverage.
// See Documentation/Coverage.md.
#ifndef AUTORTFM_COVERAGE
#define AUTORTFM_COVERAGE 0
#endif

#if AUTORTFM_COVERAGE

namespace AutoRTFM::Coverage
{

// Returns this process's run kind, or an empty string if none was set.
AUTORTFM_DISABLE UE_AUTORTFM_API const char* GetRunKind();

// Writes the path of this process's coverage directory to Out.
// Only this process writes coverage files to the directory.
//
// Returns false and sets Out to an empty string if coverage is disabled, if the
// process doesn't have a directory of its own, or if the path doesn't fit in
// Capacity.
//
// The directory might not exist yet, and might contain files that aren't
// coverage files. Don't delete coverage files from it while this process is
// running, or coverage recorded after that point is lost.
AUTORTFM_DISABLE UE_AUTORTFM_API bool GetProcessDirectory(char* Out, size_t Capacity);

// Returns true if Data holds a complete coverage file of Size bytes.
AUTORTFM_DISABLE UE_AUTORTFM_API bool IsCompleteFile(const void* Data, size_t Size);

}  // namespace AutoRTFM::Coverage

#endif  // AUTORTFM_COVERAGE

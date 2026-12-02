// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/CAPI.h"
#include "AutoRTFM/Defines.h"

#include <cstddef>

// AUTORTFM_COVERAGE is set by UnrealBuildTool for every module of a target built
// with bAutoRTFMCoverage, and must agree with the compiler's -autortfm-coverage.
// Documentation/Coverage.md describes closed-function coverage.
#ifndef AUTORTFM_COVERAGE
#define AUTORTFM_COVERAGE 0
#endif

#if AUTORTFM_COVERAGE

// What a program needs to collect the coverage files of its own process, such as
// a server that packs them into an archive and uploads it, without knowing how
// the runtime resolves its paths or how a coverage file is laid out.
// "Collecting a process's coverage files" in Documentation/Coverage.md describes
// how they fit together.
namespace AutoRTFM::Coverage
{

// The run kind that the runtime read from AUTORTFM_COVERAGE_RUN_KIND and writes
// into every coverage file of this process. It is empty when the variable is not
// set or could not be used, or before autortfm_initialize has run.
AUTORTFM_DISABLE UE_AUTORTFM_API const char* GetRunKind();

// Copies into Out the full path of the directory that holds every coverage file
// this process writes, and that no other process writes into. That is
// AUTORTFM_COVERAGE_DIR with its substitutions expanded and, when it is
// relative, joined to the working directory, which is what every relative path
// the runtime opens is resolved against. The path is not normalized, so it may
// still spell `..`.
//
// Returns false, leaving Out empty, when the process has no such directory,
// because AUTORTFM_COVERAGE_DIR does not spell ${PROCESS_ID}, spells
// ${IMAGE_NAME} or ${UNIQUE_ID}, which name more than one directory, or is
// ignored because AUTORTFM_COVERAGE_FILE is absolute. It also returns false when
// coverage is disabled, before autortfm_initialize has run, and when the path
// does not fit in Capacity characters, counting its terminator.
//
// The directory may not exist yet, and it may hold files that are not coverage
// files. A coverage file in it must not be deleted while the process can still
// mark it, as "Getting the data out" in Documentation/Coverage.md describes.
AUTORTFM_DISABLE UE_AUTORTFM_API bool GetProcessDirectory(char* Out, size_t Capacity);

// Whether the Size bytes at Data hold a complete coverage file of the format this
// runtime writes. A file that the runtime is still exporting has no header yet,
// and a copy cut short lacks part of its bitmap, so neither is one.
AUTORTFM_DISABLE UE_AUTORTFM_API bool IsCompleteFile(const void* Data, size_t Size);

}  // namespace AutoRTFM::Coverage

#endif  // AUTORTFM_COVERAGE

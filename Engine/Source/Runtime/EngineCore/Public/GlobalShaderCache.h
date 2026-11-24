// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "RHIShaderPlatform.h"
#include "ShaderPermutation.h"

#define UE_API ENGINECORE_API

/** Path of the cooked global shader cache file for Platform, relative to the root directory. */
UE_API FString GetGlobalShaderCacheFilename(EShaderPlatform Platform);

/** Loads the cooked global shader cache file into GGlobalShaderMap[Platform]. Returns false if there is no file. */
UE_API bool TryLoadCookedGlobalShaderMap(EShaderPlatform Platform);

/** Fatal error if GGlobalShaderMap[Platform] lacks a global shader or pipeline that Platform compiles. */
UE_API void VerifyCookedGlobalShaders(EShaderPlatform Platform, EShaderPermutationFlags PermutationFlags);

UE_API void ShutdownGlobalShaderMap();

#undef UE_API

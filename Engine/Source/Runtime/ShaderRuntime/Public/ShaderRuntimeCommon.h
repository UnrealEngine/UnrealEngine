// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

SHADERRUNTIME_API DECLARE_LOG_CATEGORY_EXTERN(LogShaderRuntime, Log, All)

SHADERRUNTIME_API bool IsShaderRuntimeMaterializationEnabled();
SHADERRUNTIME_API bool IsShaderRuntimeGroupCompressionEnabled();
SHADERRUNTIME_API bool IsShaderRuntimeByteAlignmentEnabled();
SHADERRUNTIME_API bool IsShaderRuntimeBitExactEnabled();
SHADERRUNTIME_API bool IsShaderRuntimeColumnGroupsEnabled();
SHADERRUNTIME_API bool IsShaderRuntimeClusteringEnabled();

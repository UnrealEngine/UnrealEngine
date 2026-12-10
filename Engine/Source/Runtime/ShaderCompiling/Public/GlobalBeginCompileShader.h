// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/UnrealString.h"
#include "ShaderCompilerCore.h"

#define UE_API SHADERCOMPILING_API

UE_API bool UseMaterialVSUniformBuffer();

#if WITH_EDITOR

/** Fills in the compile input and environment for a shader of the given type. */
extern UE_API void GlobalBeginCompileShader(
	const FString& DebugGroupName,
	const class FVertexFactoryType* VFType,
	const class FShaderType* ShaderType,
	const class FShaderPipelineType* ShaderPipelineType,
	int32 PermutationId,
	const TCHAR* SourceFilename,
	const TCHAR* FunctionName,
	FShaderTarget Target,
	FShaderCompilerInput& Input,
	bool bAllowDevelopmentShaderCompile,
	const FString& DebugDescription,
	const FString& DebugExtension
	);

/** Fills in the compile input and environment for a shader of the given type. */
extern UE_API void GlobalBeginCompileShader(
	const FString& DebugGroupName,
	const class FVertexFactoryType* VFType,
	const class FShaderType* ShaderType,
	const class FShaderPipelineType* ShaderPipelineType,
	int32 PermutationId,
	const TCHAR* SourceFilename,
	const TCHAR* FunctionName,
	FShaderTarget Target,
	FShaderCompilerInput& Input,
	bool bAllowDevelopmentShaderCompile = true,
	const TCHAR* DebugDescription = nullptr,
	const TCHAR* DebugExtension = nullptr
);

/**
 * Debug group name segments as GlobalBeginCompileShader writes them when r.DumpShaderDebugShortNames is set.
 * Tools that read debug group names use these to map a shortened segment back to its type.
 */
extern UE_API bool AreShaderDebugNamesShortened();
extern UE_API FString GetShortShaderDebugName(const class FShaderType* ShaderType);
extern UE_API FString GetShortShaderDebugName(const class FVertexFactoryType* VFType);
extern UE_API FString GetShortShaderDebugName(const class FShaderPipelineType* ShaderPipelineType);
/** Any other segment of a debug group name, e.g. the material name, which the same table also shortens. */
extern UE_API FString GetShortShaderDebugName(const FString& Segment);

#endif // WITH_EDITOR

#undef UE_API

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GBufferInfo.h"
#include "RHIDefinitions.h"
#include "RHIFeatureLevel.h"
#include "RHIShaderPlatform.h"
#include "ShaderMaterial.h"

class FShaderKeyGenerator;
struct FShaderCompilerEnvironment;

#define UE_API SHADERCOMPILING_API

class FShaderCompileUtilities
{
public:
	UE_API static void GenerateBrdfHeaders(const EShaderPlatform Platform);
	UE_API static void GenerateBrdfHeaders(const FName& ShaderFormat);
	UE_API static void ApplyDerivedDefines(FShaderCompilerEnvironment& OutEnvironment, FShaderCompilerEnvironment* SharedEnvironment, const EShaderPlatform Platform);
	UE_API static void AppendGBufferDDCKeyString(const EShaderPlatform Platform, FUtf8StringBuilderBase& KeyString);
	UE_API static void AppendGBufferDDCKey(const EShaderPlatform Platform, FShaderKeyGenerator& KeyGen);
	UE_API static void WriteGBufferInfoAutogen(EShaderPlatform TargetPlatform, ERHIFeatureLevel::Type FeatureLevel);

	UE_API static void ApplyFetchEnvironment(FShaderMaterialPropertyDefines& DefineData, const FShaderCompilerEnvironment& Environment);
	UE_API static void ApplyFetchEnvironment(FShaderGlobalDefines& DefineData, const FShaderCompilerEnvironment& Environment, const EShaderPlatform Platform);
	UE_API static void ApplyFetchEnvironment(FShaderLightmapPropertyDefines& DefineData, const FShaderCompilerEnvironment& Environment);
	UE_API static void ApplyFetchEnvironment(FShaderCompilerDefines& DefineData, const FShaderCompilerEnvironment& Environment);

	UE_API static EGBufferLayout FetchGBufferLayout(const FShaderCompilerEnvironment& Environment);

	UE_API static FGBufferParams FetchGBufferParamsRuntime(EShaderPlatform Platform, EGBufferLayout Layout);
	UE_API static FGBufferParams FetchGBufferParamsPipeline(EShaderPlatform Platform, EGBufferLayout Layout);
};

#undef UE_API

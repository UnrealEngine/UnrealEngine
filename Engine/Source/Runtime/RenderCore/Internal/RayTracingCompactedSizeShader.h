// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BuiltInRayTracingShaders.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "RHIDefinitions.h"
#include "ShaderCompilerCore.h"
#include "ShaderParameters.h"

#if RHI_RAYTRACING

/**
 * Writes the compacted sizes of built BLASes (FRayTracingGeometryBuildParams::CompactedSizeOutputBuffer) on platforms
 * that support it (FDataDrivenShaderPlatformInfo::GetSupportsRayTracingCompactedSizeShader).
 * The platform shader directory provides the body (RayTracingCompactedSize.ush), and the RHI binds the parameters itself.
 *
 * Items: NumItems x uint4 { BLAS GPU address low, BLAS GPU address high, byte offset in CompactedSizes, unused }.
 * CompactedSizes: receives the compacted size of each item as a uint64 at its offset (0 if the BLAS isn't compactable).
 */
class FRayTracingCompactedSizeCS : public FBuiltInRayTracingShader
{
	DECLARE_EXPORTED_GLOBAL_SHADER(FRayTracingCompactedSizeCS, RENDERCORE_API);

public:
	FRayTracingCompactedSizeCS() = default;
	FRayTracingCompactedSizeCS(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FBuiltInRayTracingShader(Initializer)
	{
		ItemsParam.Bind(Initializer.ParameterMap, TEXT("Items"), SPF_Mandatory);
		CompactedSizesParam.Bind(Initializer.ParameterMap, TEXT("CompactedSizes"), SPF_Mandatory);
		NumItemsParam.Bind(Initializer.ParameterMap, TEXT("NumItems"), SPF_Mandatory);
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsRayTracingEnabledForProject(Parameters.Platform)
			&& FDataDrivenShaderPlatformInfo::GetSupportsRayTracingCompactedSizeShader(Parameters.Platform);
	}

	static constexpr uint32 ThreadGroupSize = 64;
	static constexpr uint32 ItemSizeInBytes = 16;

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FBuiltInRayTracingShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

		// Calls into the platform ray tracing library, which is only linked into ray tracing and inline ray tracing shaders
		OutEnvironment.CompilerFlags.Add(CFLAG_InlineRayTracing);

		// RHIs bind the parameters by slot index
		if (FDataDrivenShaderPlatformInfo::GetRequiresBindfulUtilityShaders(Parameters.Platform))
		{
			OutEnvironment.CompilerFlags.Add(CFLAG_ForceBindful);
		}

		OutEnvironment.SetDefine(TEXT("THREADGROUP_SIZE"), ThreadGroupSize);
	}

	LAYOUT_FIELD(FShaderResourceParameter, ItemsParam);
	LAYOUT_FIELD(FShaderResourceParameter, CompactedSizesParam);
	LAYOUT_FIELD(FShaderParameter, NumItemsParam);
};

#endif // RHI_RAYTRACING

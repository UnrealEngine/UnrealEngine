// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#ifdef WITH_NNE_RUNTIME_IREE_SHADER

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "GlobalShader.h"
#include "Shader.h"
#if WITH_EDITOR
#include "DataDrivenShaderPlatformInfo.h"
#include "ShaderCompiler.h"
#endif

class FShaderCommonCompileJob;
class FShaderCompileJob;

class FNNERuntimeIREEResource;


struct FNNERuntimeIREEShaderPermutationParameters : public FShaderPermutationParameters
{
	FNNERuntimeIREEShaderPermutationParameters(EShaderPlatform InPlatform)
		: FShaderPermutationParameters(InPlatform)
	{
	}
};

class FNNERuntimeIREEShaderType : public FShaderType
{
public:
	struct FParameters : public FShaderType::FParameters
	{
		const FShaderParametersMetadata& ShaderParamMetadata;

		FParameters(
			const FShaderParametersMetadata& InShaderParamMetadata
			)
			: ShaderParamMetadata(InShaderParamMetadata)
		{
		}
	};

	struct CompiledShaderInitializerType : FGlobalShaderType::CompiledShaderInitializerType
	{
		const FString DebugDescription;

		CompiledShaderInitializerType(
			const FShaderType* InType,
			const FParameters* InParameters,
			int32 InPermutationId,
			const FShaderCompilerOutput& CompilerOutput,
			uint64 InKernelShaderMapHash,
			const FString& InDebugDescription
			)
			: FGlobalShaderType::CompiledShaderInitializerType(
				InType,
				InParameters,
				InPermutationId,
				CompilerOutput, 
				InKernelShaderMapHash,
				nullptr,
				nullptr
				)
			, DebugDescription(InDebugDescription)
		{
		}
	};

	IMPLEMENT_SHADER_TYPE_CONSTRUCTOR_DECL_AND_INIT(FNNERuntimeIREEShaderType, EShaderTypeForDynamicCast::NNERuntimeIREE, SF_Compute)
	{
	}

#if WITH_EDITOR
	void BeginCompileShader(
		uint32 ShaderMapId,
		int32 PermutationId,
		const FNNERuntimeIREEResource* InKernel,
		FSharedShaderCompilerEnvironment* InCompilationEnvironment,
		EShaderPlatform Platform,
		TArray<FShaderCommonCompileJobPtr>& InOutNewJobs,
		FShaderTarget Target
		);

	/**
	 * Either creates a new instance of this type or returns an equivalent existing shader.
	 */
	FShader* FinishCompileShader(
		uint64 InKernelShaderMapHash,
		const FShaderCompileJob& CurrentJob,
		const FString& InDebugDescription
		) const;
#endif // WITH_EDITOR

	/**
	 * Checks if the shader type should be cached.
	 * @return True if this shader type should be cached.
	 */
	bool ShouldCache(EShaderPlatform InPlatform, const FNNERuntimeIREEResource* Kernel) const
	{
		return ShouldCompilePermutation(FNNERuntimeIREEShaderPermutationParameters(InPlatform));
	}

#if WITH_EDITOR
protected:
	/**
	 * Sets up the environment used to compile an instance of this shader type.
	 * @param InPlatform - Platform to compile for.
	 * @param OutEnvironment - The shader compile environment that the function modifies.
	 */
	void SetupCompileEnvironment(EShaderPlatform InPlatform, const FNNERuntimeIREEResource* Kernel, FShaderCompilerEnvironment& OutEnvironment) const
	{
		ModifyCompilationEnvironment(FNNERuntimeIREEShaderPermutationParameters(InPlatform), OutEnvironment);

		if (FDataDrivenShaderPlatformInfo::GetSupportsRealTypes(InPlatform) != ERHIFeatureSupport::Unsupported)
		{
			OutEnvironment.CompilerFlags.Add(CFLAG_AllowRealTypes);
		}

		// On all supported platforms we prefer wave32
		OutEnvironment.CompilerFlags.Add(CFLAG_Wave32);
	}
#endif // WITH_EDITOR
};

#endif // WITH_NNE_RUNTIME_IREE_SHADER
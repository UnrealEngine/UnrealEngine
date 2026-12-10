// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "GlobalShader.h"
#include "Shader.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif

class FShaderCommonCompileJob;
class FShaderCompileJob;
class FComputeKernelResource;


struct FComputeKernelShaderPermutationParameters : public FShaderPermutationParameters
{
	FComputeKernelShaderPermutationParameters(EShaderPlatform InPlatform)
		: FShaderPermutationParameters(InPlatform)
	{
	}
};

class FComputeKernelShaderType : public FShaderType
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
			uint64 InComputeKernelShaderMapHash,
			const FString& InDebugDescription
			)
			: FGlobalShaderType::CompiledShaderInitializerType(
				InType,
				InParameters,
				InPermutationId,
				CompilerOutput, 
				InComputeKernelShaderMapHash,
				nullptr,
				nullptr
				)
			, DebugDescription(InDebugDescription)
		{
		}
	};

	IMPLEMENT_SHADER_TYPE_CONSTRUCTOR(FComputeKernelShaderType, EShaderTypeForDynamicCast::ComputeKernel, TEXT("compute kernel shader"));

#if WITH_EDITOR
	void BeginCompileShader(
		uint32 ShaderMapId,
		int32 PermutationId,
		const FComputeKernelResource* InKernel,
		FSharedShaderCompilerEnvironment* InCompilationEnvironment,
		EShaderPlatform Platform,
		TArray<FShaderCommonCompileJobPtr>& InOutNewJobs,
		FShaderTarget Target
		);

	/**
	 * Either creates a new instance of this type or returns an equivalent existing shader.
	 */
	FShader* FinishCompileShader(
		uint64 InComputeKernelShaderMapHash,
		const FShaderCompileJob& CurrentJob,
		const FString& InDebugDescription
		) const;
#endif // WITH_EDITOR

	/**
	 * Checks if the shader type should be cached.
	 * @return True if this shader type should be cached.
	 */
	bool ShouldCache(EShaderPlatform InPlatform, const FComputeKernelResource* Kernel) const
	{
		return ShouldCompilePermutation(FComputeKernelShaderPermutationParameters(InPlatform));
	}

#if WITH_EDITOR
protected:
	/**
	 * Sets up the environment used to compile an instance of this shader type.
	 * @param InPlatform - Platform to compile for.
	 * @param OutEnvironment - The shader compile environment that the function modifies.
	 */
	void SetupCompileEnvironment(EShaderPlatform InPlatform, const FComputeKernelResource* Kernel, FShaderCompilerEnvironment& OutEnvironment) const
	{
		ModifyCompilationEnvironment(FComputeKernelShaderPermutationParameters(InPlatform), OutEnvironment);
	}
#endif // WITH_EDITOR
};

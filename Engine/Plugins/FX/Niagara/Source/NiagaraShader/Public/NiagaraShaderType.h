// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	NiagaraShaderType.h: Niagara shader type definition.
=============================================================================*/

#pragma once

#include "Shader.h"

struct FNiagaraShaderScriptParametersMetadata;
struct FShaderTarget;
struct FSharedShaderCompilerEnvironment;

/** A macro to implement Niagara shaders. */
#define IMPLEMENT_NIAGARA_SHADER_TYPE(TemplatePrefix,ShaderClass,SourceFilename,FunctionName,Frequency) \
	IMPLEMENT_SHADER_TYPE( \
		TemplatePrefix, \
		ShaderClass, \
		SourceFilename, \
		FunctionName, \
		Frequency \
		);

class FNiagaraShaderScript;
class FShaderCommonCompileJob;
class FShaderCompileJob;
struct FSimulationStageMetaData;
class FUniformExpressionSet;


/** Called for every Niagara shader to update the appropriate stats. */
extern void UpdateNiagaraShaderCompilingStats(const FNiagaraShaderScript* Script);

/**
 * Dump shader stats for a given platform.
 * 
 * @param	Platform	Platform to dump stats for.
 */
extern ENGINE_API void DumpComputeShaderStats( EShaderPlatform Platform );

struct FNiagaraShaderPermutationParameters : public FShaderPermutationParameters
{
	const FNiagaraShaderScript* Script;

	FNiagaraShaderPermutationParameters(EShaderPlatform InPlatform, const FNiagaraShaderScript* InScript)
		: FShaderPermutationParameters(InPlatform)
		, Script(InScript)
	{}
};

/**
 * A shader meta type for niagara-linked shaders.
 */
class FNiagaraShaderType : public FShaderType
{
public:
	struct FParameters : public FShaderType::FParameters
	{
		TSharedRef<FNiagaraShaderScriptParametersMetadata> ScriptParametersMetadata;

		FParameters(const TSharedRef<FNiagaraShaderScriptParametersMetadata>& InScriptParametersMetadata)
			: ScriptParametersMetadata(InScriptParametersMetadata)
		{
		}
	};

	struct CompiledShaderInitializerType : FShaderCompiledShaderInitializerType
	{
		CompiledShaderInitializerType(
			const FShaderType* InType,
			const FParameters* InParameters,
			int32 InPermutationId,
			const FShaderCompilerOutput& CompilerOutput,
			uint64 InNiagaraShaderMapHash
		)
			: FShaderCompiledShaderInitializerType(InType, InParameters, InPermutationId, CompilerOutput, InNiagaraShaderMapHash, nullptr, nullptr)
		{
		}
	};

	IMPLEMENT_SHADER_TYPE_CONSTRUCTOR_DECL_AND_INIT(FNiagaraShaderType, EShaderTypeForDynamicCast::Niagara, SF_Compute)
	{
		check(InTotalPermutationCount == 1);
	}

#if WITH_EDITOR
	/**
	 * Enqueues a compilation for a new shader of this type.
	 * @param Script - The script to link the shader with.
	 */
	void BeginCompileShader(
			uint32 ShaderMapId,
			int32 PermutationId,
			const FNiagaraShaderScript* Script,
			FSharedShaderCompilerEnvironment* CompilationEnvironment,
			EShaderPlatform Platform,
			TArray<TRefCountPtr<FShaderCommonCompileJob>>& NewJobs,
			FShaderTarget Target
		);

	void BeginCompileShaderFromSource(
		FStringView FriendlyName,
		uint32 ShaderMapId,
		int32 PermutationId,
		TSharedRef<FNiagaraShaderScriptParametersMetadata> ShaderParameters,
		FSharedShaderCompilerEnvironment* CompilationEnvironment,
		FStringView ScriptSource,
		EShaderPlatform Platform,
		const FSimulationStageMetaData& SimStageMetaData,
		FShaderTarget Target,
		TArray<TRefCountPtr<FShaderCommonCompileJob>>& NewJobs
	) const;

	/**
	 * Either creates a new instance of this type or returns an equivalent existing shader.
	 * @param NiagaraShaderMapHash - The hash computed for the owning shadermap
	 * @param CurrentJob - Compile job that was enqueued by BeginCompileShader.
	 */
	FShader* FinishCompileShader(
		uint64 NiagaraShaderMapHash,
		const FShaderCompileJob& CurrentJob
		) const;
#endif // WITH_EDITOR

	/**
	 * Checks if the shader type should be cached for a particular platform and script.
	 * @param Platform - The platform to check.
	 * @param script - The script to check.
	 * @return True if this shader type should be cached.
	 */
	bool ShouldCache(EShaderPlatform Platform,const FNiagaraShaderScript* Script) const
	{
		return ShouldCompilePermutation(FNiagaraShaderPermutationParameters(Platform, Script));
	}

#if WITH_EDITOR
	/** Adds include statements for uniform buffers that this shader type references, and builds a prefix for the shader file with the include statements. */
	void AddUniformBufferIncludesToEnvironment(FShaderCompilerEnvironment& OutEnvironment, EShaderPlatform Platform) const;
protected:

	/**
	 * Sets up the environment used to compile an instance of this shader type.
	 * @param Platform - Platform to compile for.
	 * @param Environment - The shader compile environment that the function modifies.
	 */
	void SetupCompileEnvironment(EShaderPlatform Platform, const FNiagaraShaderScript* Script, FShaderCompilerEnvironment& Environment) const
	{
		ModifyCompilationEnvironment(FNiagaraShaderPermutationParameters(Platform, Script), Environment);
	}
#endif // WITH_EDITOR
};


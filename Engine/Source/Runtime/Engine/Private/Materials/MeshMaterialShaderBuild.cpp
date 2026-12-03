// Copyright Epic Games, Inc. All Rights Reserved.

/*=============================================================================
	MeshMaterialShaderBuild.cpp: Editor mesh material shader compile jobs.
=============================================================================*/

#if WITH_EDITOR

#include "MeshMaterialShaderType.h"

#include "MaterialShared.h"
#include "ShaderCompiler.h"
#include "ShaderDiagnostics.h"
#include "VertexFactory.h"

namespace UE::Materials::Private
{

static void PrepareMeshMaterialShaderCompileJob(
	EShaderPlatform Platform,
	EShaderPermutationFlags PermutationFlags,
	const FMaterial* Material,
	const FMaterialCompilationOutput& CompilationOutput,
	FSharedShaderCompilerEnvironment* MaterialEnvironment,
	const FShaderPipelineType* ShaderPipeline,
	const FString& DebugGroupName,
	const TCHAR* DebugDescription,
	const TCHAR* DebugExtension,
	FShaderCompileJob* NewJob)
{
	const FShaderCompileJobKey& Key = NewJob->Key;
	const FMeshMaterialShaderType* ShaderType = Key.ShaderType->AsMeshMaterialShaderType();
	const FVertexFactoryType* VertexFactoryType = Key.VFType;

	NewJob->Input.SharedEnvironment = MaterialEnvironment;
	FShaderCompilerEnvironment& ShaderEnvironment = NewJob->Input.Environment;
	ShaderEnvironment.TargetPlatform = MaterialEnvironment->TargetPlatform;
	NewJob->bIsDefaultMaterial = Material->IsDefaultMaterial();
	NewJob->bIsGlobalShader = false;
	NewJob->bBypassCache = Material->IsPreview() || !Material->IsPersistent();

	if (IsShaderDevelopmentModeEnabled())
	{
		NewJob->bErrorsAreLikelyToBeCode = true;
	}

	const FCompilationShaderParameters MaterialParameters(Material, CompilationOutput);

	// apply the vertex factory changes to the compile environment
	check(VertexFactoryType);
	VertexFactoryType->ModifyCompilationEnvironment(FVertexFactoryShaderPermutationParameters(Platform, MaterialParameters, VertexFactoryType, ShaderType, PermutationFlags), ShaderEnvironment);

	Material->SetupExtraCompilationSettings(NewJob->Input.ExtraSettings);

	// update material shader stats
	UpdateMaterialShaderCompilingStats(Material);

	UE_LOGF(LogShaders, Verbose, "\t\t\t%ls", ShaderType->GetName());

	// Allow the shader type to modify the compile environment.
	ShaderType->SetupCompileEnvironment(Platform, MaterialParameters, VertexFactoryType, Key.PermutationId, PermutationFlags, ShaderEnvironment);

	bool bAllowDevelopmentShaderCompile = Material->GetAllowDevelopmentShaderCompile();

	// Compile the shader environment passed in with the shader type's source code.
	::GlobalBeginCompileShader(
		DebugGroupName,
		VertexFactoryType,
		ShaderType,
		ShaderPipeline,
		Key.PermutationId,
		ShaderType->GetShaderFilename(),
		ShaderType->GetFunctionName(),
		FShaderTarget(ShaderType->GetFrequency(), Platform),
		NewJob->Input,
		bAllowDevelopmentShaderCompile,
		DebugDescription,
		DebugExtension
	);
}

static inline FString GetJobName(const FShaderCompileJob* SingleJob, const FShaderPipelineType* ShaderPipelineType, const FString& InDebugDescription)
{
	FString String = SingleJob->Input.GenerateShaderName();
	if (ShaderPipelineType)
	{
		String += FString::Printf(TEXT(" Pipeline '%s'"), ShaderPipelineType->GetName());
	}
	if (SingleJob->Key.VFType)
	{
		String += FString::Printf(TEXT(" VF '%s'"), SingleJob->Key.VFType->GetName());
	}
	String += FString::Printf(TEXT(" Type '%s'"), SingleJob->Key.ShaderType->GetName());
	String += FString::Printf(TEXT(" '%s' Entry '%s' Permutation %i %s"), *SingleJob->Input.VirtualSourceFilePath, *SingleJob->Input.EntryPointName, SingleJob->Key.PermutationId, *InDebugDescription);
	return String;
}

void BeginCompileMeshMaterialShaderImpl(
	const FMeshMaterialShaderType& ShaderType,
	EShaderCompileJobPriority Priority,
	uint32 ShaderMapJobId,
	int32 PermutationId,
	EShaderPlatform Platform,
	EShaderPermutationFlags PermutationFlags,
	const FMaterial* Material,
	const FMaterialCompilationOutput& CompilationOutput,
	FSharedShaderCompilerEnvironment* MaterialEnvironment,
	const FVertexFactoryType* VertexFactoryType,
	TArray<TRefCountPtr<FShaderCommonCompileJob>>& NewJobs,
	const FString& DebugGroupName,
	const TCHAR* DebugDescription,
	const TCHAR* DebugExtension)
{
	FShaderCompileJob* NewJob = GShaderCompilingManager->PrepareShaderCompileJob(ShaderMapJobId, FShaderCompileJobKey(&ShaderType, Platform, VertexFactoryType, PermutationId), Priority);
	if (NewJob)
	{
		PrepareMeshMaterialShaderCompileJob(Platform, PermutationFlags, Material, CompilationOutput, MaterialEnvironment, nullptr, DebugGroupName, DebugDescription, DebugExtension, NewJob);
		NewJobs.Add(FShaderCommonCompileJobPtr(NewJob));
	}
}

void BeginCompileMeshMaterialShaderPipelineImpl(
	EShaderCompileJobPriority Priority,
	uint32 ShaderMapJobId,
	int32 PermutationId,
	EShaderPlatform Platform,
	EShaderPermutationFlags PermutationFlags,
	const FMaterial* Material,
	const FMaterialCompilationOutput& CompilationOutput,
	FSharedShaderCompilerEnvironment* MaterialEnvironment,
	const FVertexFactoryType* VertexFactoryType,
	const FShaderPipelineType* ShaderPipeline,
	TArray<TRefCountPtr<FShaderCommonCompileJob>>& NewJobs,
	const FString& DebugGroupName,
	const TCHAR* DebugDescription,
	const TCHAR* DebugExtension)
{
	check(ShaderPipeline);
	UE_LOGF(LogShaders, Verbose, "\tPipeline: %ls", ShaderPipeline->GetName());

	// Add all the jobs as individual first, then add the dependencies into a pipeline job
	auto* NewPipelineJob = GShaderCompilingManager->PreparePipelineCompileJob(ShaderMapJobId, FShaderPipelineCompileJobKey(ShaderPipeline, Platform, VertexFactoryType, PermutationId), Priority);
	if (NewPipelineJob)
	{
		for (FShaderCompileJob* StageJob : NewPipelineJob->StageJobs)
		{
			PrepareMeshMaterialShaderCompileJob(Platform, PermutationFlags, Material, CompilationOutput, MaterialEnvironment, ShaderPipeline, DebugGroupName, DebugDescription, DebugExtension, StageJob);
		}
		NewJobs.Add(FShaderCommonCompileJobPtr(NewPipelineJob));
	}
}

FShader* FinishCompileMeshMaterialShaderImpl(
	const FMeshMaterialShaderType& ShaderType,
	const FMaterialUniformView& Uniforms,
	uint64 MaterialShaderMapHash,
	const FShaderCompileJob& CurrentJob,
	const FShaderPipelineType* ShaderPipelineType,
	const FString& InDebugDescription)
{
	checkf(CurrentJob.bSucceeded, TEXT("Failed MeshMaterialType compilation job: %s"), *GetJobName(&CurrentJob, ShaderPipelineType, InDebugDescription));
	checkf(CurrentJob.Key.VFType, TEXT("No VF on MeshMaterialType compilation job: %s"), *GetJobName(&CurrentJob, ShaderPipelineType, InDebugDescription));

	if (ShaderPipelineType && !ShaderPipelineType->ShouldOptimizeUnusedOutputs(CurrentJob.Input.Target.GetPlatform()))
	{
		// If sharing shaders in this pipeline, remove it from the type/id so it uses the one in the shared shadermap list
		ShaderPipelineType = nullptr;
	}

	FShader* Shader = ShaderType.ConstructCompiled(FMeshMaterialShaderType::CompiledShaderInitializerType(&ShaderType, CurrentJob.Key.PermutationId, CurrentJob.Output, Uniforms, MaterialShaderMapHash, InDebugDescription, ShaderPipelineType, CurrentJob.Key.VFType));
	CurrentJob.Output.ParameterMap.VerifyBindingsAreComplete(ShaderType.GetName(), CurrentJob.Output.Target, CurrentJob.Key.VFType);

	return Shader;
}

void SetupMeshMaterialShaderCompileEnvironmentImpl(
	const FMeshMaterialShaderType& ShaderType,
	EShaderPlatform Platform,
	const FMaterialShaderParameters& MaterialParameters,
	const FVertexFactoryType* VertexFactoryType,
	int32 PermutationId,
	EShaderPermutationFlags Flags,
	FShaderCompilerEnvironment& Environment)
{
	// Set precision environment first, so shader type has a chance to override it
	MaterialParameters.SetupPrecisionCompileEnvironment(Platform, Environment);

	// Allow the shader type to modify its compile environment.
	ShaderType.ModifyCompilationEnvironment(FMeshMaterialShaderPermutationParameters(Platform, MaterialParameters, VertexFactoryType, PermutationId, Flags), Environment);
}

} // namespace UE::Materials::Private

#endif // WITH_EDITOR

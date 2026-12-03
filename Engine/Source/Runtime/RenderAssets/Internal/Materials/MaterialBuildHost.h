// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "RHIShaderPlatform.h"
#include "Templates/RefCounting.h"

class FMaterial;
class FMaterialCompilationOutput;
class FMaterialUniformView;
class FMeshMaterialShaderType;
class FShader;
class FShaderCommonCompileJob;
class FShaderCompileJob;
class FShaderPipelineType;
class FString;
class FVertexFactoryType;
class UMaterial;
class UMaterialInstanceConstant;
class UMaterialInterface;
struct FMaterialCachedExpressionData;
struct FMaterialLayersFunctions;
struct FMaterialShaderParameters;
struct FShaderCompilerEnvironment;
struct FSharedShaderCompilerEnvironment;
enum class EShaderCompileJobPriority : uint8;
enum class EShaderPermutationFlags : uint32;

namespace UE::Materials
{

/**
 * Non-runtime material shader build / DDC host interface.
 * Registered by Engine (and later MaterialBuild/RenderCooker) when shader compilation is available.
 * When no build host is installed, IsMaterialMapDDCEnabled() returns false (never attempts compilation on PostLoad).
 */
class IMaterialBuildHost
{
public:
	virtual bool IsMaterialMapDDCEnabled() = 0;
	virtual bool IsShaderCompilationSkipped() = 0;
	virtual bool AreShaderErrorsFatal() = 0;
	virtual void FinishAllShaderCompilation() = 0;

	virtual uint64 GetExternalCodeReferencesHash(const FMaterialCachedExpressionData& CachedData) = 0;

#if WITH_EDITOR
	virtual void AnalyzeMaterialCachedExpressionData(FMaterialCachedExpressionData& CachedData, UMaterial& Material, const FMaterialLayersFunctions* LayersOverrides) = 0;
	virtual void ValidateMaterialCachedExpressionData(FMaterialCachedExpressionData& CachedData, const UMaterialInterface& Material) = 0;

	virtual void BeginCompileMeshMaterialShader(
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
		const TCHAR* DebugExtension) = 0;

	virtual void BeginCompileMeshMaterialShaderPipeline(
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
		const TCHAR* DebugExtension) = 0;

	virtual FShader* FinishCompileMeshMaterialShader(
		const FMeshMaterialShaderType& ShaderType,
		const FMaterialUniformView& Uniforms,
		uint64 MaterialShaderMapHash,
		const FShaderCompileJob& CurrentJob,
		const FShaderPipelineType* ShaderPipelineType,
		const FString& InDebugDescription) = 0;

	virtual void SetupMeshMaterialShaderCompileEnvironment(
		const FMeshMaterialShaderType& ShaderType,
		EShaderPlatform Platform,
		const FMaterialShaderParameters& MaterialParameters,
		const FVertexFactoryType* VertexFactoryType,
		int32 PermutationId,
		EShaderPermutationFlags Flags,
		FShaderCompilerEnvironment& Environment) = 0;

	virtual void RegenerateMICParameterStateId(UMaterialInstanceConstant& MIC) = 0;
	virtual uint32 GetMICParameterStateIdCRC(const UMaterialInstanceConstant& MIC, uint32 CurrentCRC) = 0;
#endif // WITH_EDITOR

protected:
	~IMaterialBuildHost() = default;
};

RENDERASSETS_API void SetMaterialBuildHost(IMaterialBuildHost* Host);
RENDERASSETS_API IMaterialBuildHost& GetMaterialBuildHost();

} // namespace UE::Materials

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Containers/Utf8String.h"
#include "CoreTypes.h"
#include "MaterialQualityLevel.h"
#include "RHIDefinitions.h"
#include "RHIShaderPlatform.h"
#include "Templates/Function.h"

#define UE_API ENGINE_API

class FMaterial;
class FMaterialShaderMap;
class FMaterialShaderMapId;
class FShaderPipelineType;
class FShaderType;
class FVertexFactoryType;
class ITargetPlatform;
class UMaterialInterface;
struct FCompilationShaderParameters;
struct FConservativeShaderParameters;
struct FDebugShaderTypeInfo;
struct FExpressionInput;
struct FMaterialShaderParametersBase;
struct FPackageFileVersion;

#if WITH_EDITOR
class FMaterialKeyGeneratorContext;

extern UE_API FUtf8String GetMaterialShaderMapKeyString(
	const FMaterialShaderMapId& ShaderMapId,
	const FConservativeShaderParameters& ShaderParameters,
	EShaderPlatform Platform,
	bool bIncludeKeyStringShaderDependencies = true);

extern UE_API void RecordOrEmitMaterialShaderMapKey(
	FMaterialKeyGeneratorContext& Context,
	FMaterialShaderMapId& ShaderMapId,
	FConservativeShaderParameters& ShaderParameters);

// Alternate arguments for RecordOrEmitMaterialShaderMapKey: Support being called with const&
// when emitting or saving.
extern UE_API void RecordOrEmitMaterialShaderMapKey(
	FMaterialKeyGeneratorContext& Context,
	const FMaterialShaderMapId& ShaderMapId,
	const FConservativeShaderParameters& ShaderParameters);

UE_API void RecordConservativeShaderParameters(
	FMaterialKeyGeneratorContext& Context,
	FConservativeShaderParameters& Parameters);

UE_API void RecordAndEmitMaterialShaderMapId(
	FMaterialKeyGeneratorContext& Context,
	FMaterialShaderMapId& ShaderMapId);

/**
 * Utility method for getting the shaders for the current platform, using FCompilationShaderParameters.
 * In case the ShaderMap is available, it uses the Compilation output within to generate the shaders.
 * In case it is not, it handles creating that output efficiently, without triggering shader compilation.
 */
UE_API TArray<FDebugShaderTypeInfo> GetShadersUsingCompilationParameters_GameThread(
	UMaterialInterface* InMaterial,
	const EShaderPlatform InShaderPlatform = GMaxRHIShaderPlatform);

/**
 * Visits every shader the shader map of the material for the platform and quality level holds, without compiling it:
 * each material shader (null vertex factory type), each mesh material shader, and each stage of each shader pipeline
 * (non-null pipeline type), with its permutation id, filtered as FMaterialShaderMap::SubmitCompileJobs filters them.
 * InTargetPlatform selects the layout the cook builds for that platform (no editor-only shaders); null is the editor's
 * own. InQualityLevel EMaterialQualityLevel::Num is the quality-less resource.
 * The layout depends on the material's translation. InCompiledShaderMap, a compile of that shader map, supplies it;
 * otherwise the material is translated for the platform's own feature level, and if that fails, nothing is visited,
 * OutErrors receives the translation errors and the function returns false.
 */
UE_API bool ForEachMaterialShaderInLayout_GameThread(
	UMaterialInterface* InMaterial,
	const EShaderPlatform InShaderPlatform,
	const EMaterialQualityLevel::Type InQualityLevel,
	const ITargetPlatform* InTargetPlatform,
	const FMaterialShaderMap* InCompiledShaderMap,
	TArray<FString>& OutErrors,
	TFunctionRef<void(const FVertexFactoryType* VertexFactoryType, const FShaderType* ShaderType, const FShaderPipelineType* PipelineType, int32 PermutationId)> Visitor);

/**
 * The quality level of the resource the cook builds to serve InQualityLevel for a shader map owner (a material, or a
 * material instance with its own static permutation): InQualityLevel when the owner has a quality switch or a quality
 * override for it, otherwise EMaterialQualityLevel::Num, the quality-less resource.
 */
UE_API EMaterialQualityLevel::Type GetMaterialQualityLevelForCooking(
	UMaterialInterface* InShaderMapOwner,
	const EShaderPlatform InShaderPlatform,
	const EMaterialQualityLevel::Type InQualityLevel);

/** Builds a conservative-vs-compilation shader parameter diff string for the given material. */
UE_API FString DescribeCompilationShaderParametersDifferences(
	const FMaterial* InMaterial,
	const FCompilationShaderParameters& InCompilationParams);

/** Returns a field-by-field diff of two FMaterialShaderParametersBase structs. */
UE_API FString DescribeShaderParameterDifferences(
	const FMaterialShaderParametersBase& A,
	const FMaterialShaderParametersBase& B,
	const TCHAR* LabelA = TEXT("A"),
	const TCHAR* LabelB = TEXT("B"));
#endif // WITH_EDITOR

#if WITH_EDITORONLY_DATA
/** TODO - This can be removed whenever VER_UE4_MATERIAL_ATTRIBUTES_REORDERING is no longer relevant. */
UE_API void DoMaterialAttributeReorder(FExpressionInput* Input, const FPackageFileVersion&, int32 RenderObjVer, int32 UE5MainVer);
#endif // WITH_EDITORONLY_DATA

#undef UE_API

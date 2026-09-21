// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshModelingToolsetShaders/Selection/DynamicMeshSelectableShaders.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "PipelineStateCache.h"
#include "RHI.h"

namespace MeshModelingToolsetShadersLocals
{
	static bool ShouldCompileSelectableShader(const FGlobalShaderPermutationParameters& Parameters)
	{
		return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::ES3_1);
	}
}

IMPLEMENT_GLOBAL_SHADER(
	FDynamicMeshSelectableDeriveRenderablePositionsCS,
	"/Plugin/MeshModelingToolset/Private/ModelingComponents/Selection/DynamicMeshSelectableDerivePositions.usf",
	"DeriveRenderablePositionsCS", SF_Compute);

IMPLEMENT_GLOBAL_SHADER(
	FDynamicMeshSelectablePointOverlayVS,
	"/Plugin/MeshModelingToolset/Private/ModelingComponents/Selection/DynamicMeshSelectablePointOverlay.usf",
	"PointOverlayVS", SF_Vertex);

IMPLEMENT_GLOBAL_SHADER(
	FDynamicMeshSelectablePointOverlayPS,
	"/Plugin/MeshModelingToolset/Private/ModelingComponents/Selection/DynamicMeshSelectablePointOverlay.usf",
	"PointOverlayPS", SF_Pixel);

IMPLEMENT_GLOBAL_SHADER(
	FDynamicMeshSelectableLineOverlayVS,
	"/Plugin/MeshModelingToolset/Private/ModelingComponents/Selection/DynamicMeshSelectableLineOverlay.usf",
	"LineOverlayVS", SF_Vertex);

IMPLEMENT_GLOBAL_SHADER(
	FDynamicMeshSelectableLineOverlayPS,
	"/Plugin/MeshModelingToolset/Private/ModelingComponents/Selection/DynamicMeshSelectableLineOverlay.usf",
	"LineOverlayPS", SF_Pixel);

IMPLEMENT_GLOBAL_SHADER(
	FDynamicMeshSelectableTriangleOverlayVS,
	"/Plugin/MeshModelingToolset/Private/ModelingComponents/Selection/DynamicMeshSelectableTriangleOverlay.usf",
	"TriangleOverlayVS", SF_Vertex);

IMPLEMENT_GLOBAL_SHADER(
	FDynamicMeshSelectableTriangleOverlayPS,
	"/Plugin/MeshModelingToolset/Private/ModelingComponents/Selection/DynamicMeshSelectableTriangleOverlay.usf",
	"TriangleOverlayPS", SF_Pixel);

IMPLEMENT_GLOBAL_SHADER(
	FDynamicMeshSelectableOverlayComposePS,
	"/Plugin/MeshModelingToolset/Private/ModelingComponents/Selection/DynamicMeshSelectableOverlayCompose.usf",
	"SelectableOverlayComposePS", SF_Pixel);

bool FDynamicMeshSelectableDeriveRenderablePositionsCS::ShouldCompilePermutation(
	const FGlobalShaderPermutationParameters& Parameters)
{
	return MeshModelingToolsetShadersLocals::ShouldCompileSelectableShader(Parameters);
}

void FDynamicMeshSelectableDeriveRenderablePositionsCS::ModifyCompilationEnvironment(
	const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
{
	FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

	OutEnvironment.SetDefine(TEXT("THREAD_GROUP_SIZE"), ThreadGroupSize);
}

bool FDynamicMeshSelectablePointOverlayVS::ShouldCompilePermutation(
	const FGlobalShaderPermutationParameters& Parameters)
{
	return MeshModelingToolsetShadersLocals::ShouldCompileSelectableShader(Parameters);
}

bool FDynamicMeshSelectablePointOverlayPS::ShouldCompilePermutation(
	const FGlobalShaderPermutationParameters& Parameters)
{
	return MeshModelingToolsetShadersLocals::ShouldCompileSelectableShader(Parameters);
}

bool FDynamicMeshSelectableLineOverlayVS::ShouldCompilePermutation(
	const FGlobalShaderPermutationParameters& Parameters)
{
	return MeshModelingToolsetShadersLocals::ShouldCompileSelectableShader(Parameters);
}

bool FDynamicMeshSelectableLineOverlayPS::ShouldCompilePermutation(
	const FGlobalShaderPermutationParameters& Parameters)
{
	return MeshModelingToolsetShadersLocals::ShouldCompileSelectableShader(Parameters);
}

bool FDynamicMeshSelectableTriangleOverlayVS::ShouldCompilePermutation(
	const FGlobalShaderPermutationParameters& Parameters)
{
	return MeshModelingToolsetShadersLocals::ShouldCompileSelectableShader(Parameters);
}

bool FDynamicMeshSelectableTriangleOverlayPS::ShouldCompilePermutation(
	const FGlobalShaderPermutationParameters& Parameters)
{
	return MeshModelingToolsetShadersLocals::ShouldCompileSelectableShader(Parameters);
}

bool FDynamicMeshSelectableOverlayComposePS::ShouldCompilePermutation(
	const FGlobalShaderPermutationParameters& Parameters)
{
	return MeshModelingToolsetShadersLocals::ShouldCompileSelectableShader(Parameters);
}

FRHIVertexDeclaration* GetDynamicMeshSelectableOverlayVertexDeclaration(uint32 NumVerticesPerInstance)
{
	const uint16 Stride = (uint16)(sizeof(FVector3f) * NumVerticesPerInstance);
	FVertexDeclarationElementList Elements;
	for (uint32 VertexIndex = 0; VertexIndex < NumVerticesPerInstance; ++VertexIndex)
	{
		Elements.Add(FVertexElement(0, (uint8)(sizeof(FVector3f) * VertexIndex), VET_Float3, (uint8)VertexIndex, Stride, true));
	}

	return PipelineStateCache::GetOrCreateVertexDeclaration(Elements);
}

IMPLEMENT_GLOBAL_SHADER(
	FDynamicMeshSelectionTriangleVisibilityVS,
	"/Plugin/MeshModelingToolset/Private/ModelingComponents/Selection/DynamicMeshSelectionTriangleVisibility.usf",
	"TriangleVisibilityVS", SF_Vertex);

IMPLEMENT_GLOBAL_SHADER(
	FDynamicMeshSelectionTriangleVisibilityPS,
	"/Plugin/MeshModelingToolset/Private/ModelingComponents/Selection/DynamicMeshSelectionTriangleVisibility.usf",
	"TriangleVisibilityPS", SF_Pixel);

IMPLEMENT_GLOBAL_SHADER(
	FDynamicMeshSelectableVertexVisibilityCS,
	"/Plugin/MeshModelingToolset/Private/ModelingComponents/Selection/DynamicMeshSelectableVisibility.usf",
	"SelectableVertexVisibilityCS", SF_Compute);

bool FDynamicMeshSelectionTriangleVisibilityVS::ShouldCompilePermutation(
	const FGlobalShaderPermutationParameters& Parameters)
{
	return MeshModelingToolsetShadersLocals::ShouldCompileSelectableShader(Parameters);
}

bool FDynamicMeshSelectionTriangleVisibilityPS::ShouldCompilePermutation(
	const FGlobalShaderPermutationParameters& Parameters)
{
	return MeshModelingToolsetShadersLocals::ShouldCompileSelectableShader(Parameters);
}

bool FDynamicMeshSelectableVertexVisibilityCS::ShouldCompilePermutation(
	const FGlobalShaderPermutationParameters& Parameters)
{
	return MeshModelingToolsetShadersLocals::ShouldCompileSelectableShader(Parameters);
}

void FDynamicMeshSelectableVertexVisibilityCS::ModifyCompilationEnvironment(
	const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
{
	FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

	OutEnvironment.SetDefine(TEXT("THREAD_GROUP_SIZE"), ThreadGroupSize);
}

FRHIVertexDeclaration* GetDynamicMeshSelectionTriangleVertexDeclaration()
{
	FVertexDeclarationElementList Elements;
	Elements.Add(FVertexElement(0, 0, VET_Float3, 0, (uint16)sizeof(FVector3f), false));

	return PipelineStateCache::GetOrCreateVertexDeclaration(Elements);
}

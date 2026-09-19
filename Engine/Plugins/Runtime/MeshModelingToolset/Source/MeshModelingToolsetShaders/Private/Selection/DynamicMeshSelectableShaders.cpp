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

	static bool ShouldCompileOverlayShader(const FGlobalShaderPermutationParameters& Parameters)
	{
		const FDynamicMeshSelectableOverlayVS::FPermutationDomain PermutationVector(Parameters.PermutationId);

		const EDynamicMeshSelectableRenderableType RenderableType = PermutationVector.Get<FDynamicMeshSelectableRenderableType>();
		return ShouldCompileSelectableShader(Parameters)
			&& (RenderableType == EDynamicMeshSelectableRenderableType::Point || RenderableType == EDynamicMeshSelectableRenderableType::Line);
	}

	static void SetOverlayCompilationEnvironment(FShaderCompilerEnvironment& OutEnvironment)
	{
		OutEnvironment.SetDefine(TEXT("RENDERABLE_TYPE_POINT"), (uint32)EDynamicMeshSelectableRenderableType::Point);
		OutEnvironment.SetDefine(TEXT("RENDERABLE_TYPE_LINE"), (uint32)EDynamicMeshSelectableRenderableType::Line);
	}
}

IMPLEMENT_GLOBAL_SHADER(
	FDynamicMeshSelectableDeriveRenderablePositionsCS,
	"/Plugin/MeshModelingToolset/Private/ModelingComponents/Selection/DynamicMeshSelectableDerivePositions.usf",
	"DeriveRenderablePositionsCS", SF_Compute);

IMPLEMENT_GLOBAL_SHADER(
	FDynamicMeshSelectableOverlayVS,
	"/Plugin/MeshModelingToolset/Private/ModelingComponents/Selection/DynamicMeshSelectableOverlay.usf",
	"SelectableOverlayVS", SF_Vertex);

IMPLEMENT_GLOBAL_SHADER(
	FDynamicMeshSelectableOverlayPS,
	"/Plugin/MeshModelingToolset/Private/ModelingComponents/Selection/DynamicMeshSelectableOverlay.usf",
	"SelectableOverlayPS", SF_Pixel);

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

bool FDynamicMeshSelectableOverlayVS::ShouldCompilePermutation(
	const FGlobalShaderPermutationParameters& Parameters)
{
	return MeshModelingToolsetShadersLocals::ShouldCompileOverlayShader(Parameters);
}

void FDynamicMeshSelectableOverlayVS::ModifyCompilationEnvironment(
	const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
{
	FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

	MeshModelingToolsetShadersLocals::SetOverlayCompilationEnvironment(OutEnvironment);
}

bool FDynamicMeshSelectableOverlayPS::ShouldCompilePermutation(
	const FGlobalShaderPermutationParameters& Parameters)
{
	return MeshModelingToolsetShadersLocals::ShouldCompileOverlayShader(Parameters);
}

void FDynamicMeshSelectableOverlayPS::ModifyCompilationEnvironment(
	const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
{
	FGlobalShader::ModifyCompilationEnvironment(Parameters, OutEnvironment);

	MeshModelingToolsetShadersLocals::SetOverlayCompilationEnvironment(OutEnvironment);
}

bool FDynamicMeshSelectableOverlayComposePS::ShouldCompilePermutation(
	const FGlobalShaderPermutationParameters& Parameters)
{
	return MeshModelingToolsetShadersLocals::ShouldCompileSelectableShader(Parameters);
}

FRHIVertexDeclaration* GetDynamicMeshSelectableOverlayVertexDeclaration(EDynamicMeshSelectableRenderableType RenderableType)
{
	check(RenderableType == EDynamicMeshSelectableRenderableType::Point || RenderableType == EDynamicMeshSelectableRenderableType::Line);

	const uint32 NumVerticesPerRenderable = RenderableType == EDynamicMeshSelectableRenderableType::Line
		? FDynamicMeshSelectableOverlayVS::NumVerticesPerLine
		: FDynamicMeshSelectableOverlayVS::NumVerticesPerPoint;
	const uint16 Stride = (uint16)(sizeof(FVector3f) * NumVerticesPerRenderable);
	FVertexDeclarationElementList Elements;
	Elements.Add(FVertexElement(0, 0, VET_Float3, 0, Stride, true));
	if (RenderableType == EDynamicMeshSelectableRenderableType::Line)
	{
		Elements.Add(FVertexElement(0, (uint8)sizeof(FVector3f), VET_Float3, 1, Stride, true));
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
	FDynamicMeshSelectableVisibilityCS,
	"/Plugin/MeshModelingToolset/Private/ModelingComponents/Selection/DynamicMeshSelectableVisibility.usf",
	"SelectableVisibilityCS", SF_Compute);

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

bool FDynamicMeshSelectableVisibilityCS::ShouldCompilePermutation(
	const FGlobalShaderPermutationParameters& Parameters)
{
	return MeshModelingToolsetShadersLocals::ShouldCompileSelectableShader(Parameters);
}

void FDynamicMeshSelectableVisibilityCS::ModifyCompilationEnvironment(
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

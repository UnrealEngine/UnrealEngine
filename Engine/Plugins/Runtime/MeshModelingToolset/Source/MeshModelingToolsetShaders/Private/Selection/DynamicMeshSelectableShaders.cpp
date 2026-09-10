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
	return MeshModelingToolsetShadersLocals::ShouldCompileSelectableShader(Parameters);
}

bool FDynamicMeshSelectableOverlayPS::ShouldCompilePermutation(
	const FGlobalShaderPermutationParameters& Parameters)
{
	return MeshModelingToolsetShadersLocals::ShouldCompileSelectableShader(Parameters);
}

bool FDynamicMeshSelectableOverlayComposePS::ShouldCompilePermutation(
	const FGlobalShaderPermutationParameters& Parameters)
{
	return MeshModelingToolsetShadersLocals::ShouldCompileSelectableShader(Parameters);
}

FRHIVertexDeclaration* GetDynamicMeshSelectableOverlayVertexDeclaration()
{
	FVertexDeclarationElementList Elements;
	Elements.Add(FVertexElement(0, 0, VET_Float3, 0, (uint16)sizeof(FVector3f), true));
	return PipelineStateCache::GetOrCreateVertexDeclaration(Elements);
}

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GlobalShader.h"
#include "SceneView.h"
#include "ShaderParameterMacros.h"
#include "ShaderParameterStruct.h"

class FDynamicMeshSelectableDeriveRenderablePositionsCS : public FGlobalShader
{
	DECLARE_EXPORTED_GLOBAL_SHADER(
		FDynamicMeshSelectableDeriveRenderablePositionsCS, MESHMODELINGTOOLSETSHADERS_API);
	SHADER_USE_PARAMETER_STRUCT(FDynamicMeshSelectableDeriveRenderablePositionsCS, FGlobalShader);

public:
	static constexpr uint32 ThreadGroupSize = 64;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(uint32, NumRenderableVerts)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float>, MeshPositions)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, VertexIDPerRenderable)
		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float>, OutRenderablePositions)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);
};

BEGIN_SHADER_PARAMETER_STRUCT(FDynamicMeshSelectableOverlayVSParameters, )
	SHADER_PARAMETER(FMatrix44f, LocalToClip)
	SHADER_PARAMETER(FVector2f, UnscaledPixelSpaceSize)
	SHADER_PARAMETER(float, MaxPointSizePixels)
	SHADER_PARAMETER(float, FeatherPixels)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FDynamicMeshSelectableOverlayPSParameters, )
	SHADER_PARAMETER(float, MaxPointSizePixels)
	SHADER_PARAMETER(float, UnselectedPointSizePixels)
	SHADER_PARAMETER(float, SelectedPointSizePixels)
	SHADER_PARAMETER(float, FeatherPixels)
	SHADER_PARAMETER(FVector4f, UnselectedColor)
	SHADER_PARAMETER(FVector4f, SelectedColor)
	SHADER_PARAMETER(FVector4f, HoverOverSelectedColor)
	SHADER_PARAMETER(FVector4f, HoverOverUnselectedColor)
	SHADER_PARAMETER(uint32, NumSelectableWords)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SelectablePerRenderable)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, SelectionMask)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, HoverMask)
END_SHADER_PARAMETER_STRUCT()

class FDynamicMeshSelectableOverlayVS : public FGlobalShader
{
	DECLARE_EXPORTED_GLOBAL_SHADER(FDynamicMeshSelectableOverlayVS, MESHMODELINGTOOLSETSHADERS_API);
	SHADER_USE_PARAMETER_STRUCT(FDynamicMeshSelectableOverlayVS, FGlobalShader);

public:
	using FParameters = FDynamicMeshSelectableOverlayVSParameters;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
};

class FDynamicMeshSelectableOverlayPS : public FGlobalShader
{
	DECLARE_EXPORTED_GLOBAL_SHADER(FDynamicMeshSelectableOverlayPS, MESHMODELINGTOOLSETSHADERS_API);
	SHADER_USE_PARAMETER_STRUCT(FDynamicMeshSelectableOverlayPS, FGlobalShader);

public:
	using FParameters = FDynamicMeshSelectableOverlayPSParameters;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
};

class FDynamicMeshSelectableOverlayComposePS : public FGlobalShader
{
	DECLARE_EXPORTED_GLOBAL_SHADER(FDynamicMeshSelectableOverlayComposePS, MESHMODELINGTOOLSETSHADERS_API);
	SHADER_USE_PARAMETER_STRUCT(FDynamicMeshSelectableOverlayComposePS, FGlobalShader);

public:
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, OverlayColorTexture)
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, EyeAdaptationBuffer)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
};

MESHMODELINGTOOLSETSHADERS_API FRHIVertexDeclaration* GetDynamicMeshSelectableOverlayVertexDeclaration();

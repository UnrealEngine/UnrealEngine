// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "GlobalShader.h"
#include "SceneView.h"
#include "ShaderParameterMacros.h"
#include "ShaderParameterStruct.h"
#include "ShaderPermutation.h"

class FDynamicMeshSelectableDeriveRenderablePositionsCS : public FGlobalShader
{
	DECLARE_EXPORTED_GLOBAL_SHADER(
		FDynamicMeshSelectableDeriveRenderablePositionsCS, MESHMODELINGTOOLSETSHADERS_API);
	SHADER_USE_PARAMETER_STRUCT(FDynamicMeshSelectableDeriveRenderablePositionsCS, FGlobalShader);

public:
	static constexpr uint32 ThreadGroupSize = 64;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(uint32, NumRenderableVertices)

		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float>, MeshPositions)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, MeshVertexIDPerRenderableVertex)

		SHADER_PARAMETER_RDG_BUFFER_UAV(RWBuffer<float>, OutRenderablePositions)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);
};

class FDynamicMeshSelectionTriangleVisibilityVS : public FGlobalShader
{
	DECLARE_EXPORTED_GLOBAL_SHADER(FDynamicMeshSelectionTriangleVisibilityVS, MESHMODELINGTOOLSETSHADERS_API);
	SHADER_USE_PARAMETER_STRUCT(FDynamicMeshSelectionTriangleVisibilityVS, FGlobalShader);

public:
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(FMatrix44f, LocalToClip)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
};

class FDynamicMeshSelectionTriangleVisibilityPS : public FGlobalShader
{
	DECLARE_EXPORTED_GLOBAL_SHADER(FDynamicMeshSelectionTriangleVisibilityPS, MESHMODELINGTOOLSETSHADERS_API);
	SHADER_USE_PARAMETER_STRUCT(FDynamicMeshSelectionTriangleVisibilityPS, FGlobalShader);

public:
	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER(float, FrontFaceSign)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
};

BEGIN_SHADER_PARAMETER_STRUCT(FDynamicMeshSelectableOcclusionParameters, )
	SHADER_PARAMETER(FMatrix44f, LocalToClip)
	SHADER_PARAMETER(FVector2f, ViewSize)
	SHADER_PARAMETER(uint32, bPerspective)
	SHADER_PARAMETER(FVector3f, LocalViewOrigin)
	SHADER_PARAMETER(FVector3f, LocalViewDirection)
	SHADER_PARAMETER(float, RelativeCoplanarTolerance)
	SHADER_PARAMETER(float, ProjectedTriangleTolerancePixels)

	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float>, TrianglePositions)
END_SHADER_PARAMETER_STRUCT()

class FDynamicMeshSelectableVisibilityCS : public FGlobalShader
{
	DECLARE_EXPORTED_GLOBAL_SHADER(FDynamicMeshSelectableVisibilityCS, MESHMODELINGTOOLSETSHADERS_API);
	SHADER_USE_PARAMETER_STRUCT(FDynamicMeshSelectableVisibilityCS, FGlobalShader);

public:
	static constexpr uint32 ThreadGroupSize = 64;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT(FDynamicMeshSelectableOcclusionParameters, Occlusion)

		SHADER_PARAMETER(uint32, NumRenderables)
		SHADER_PARAMETER(uint32, NumSelectables)

		SHADER_PARAMETER(FIntPoint, RegionMin)
		SHADER_PARAMETER(FIntPoint, RegionSize)

		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<float>, RenderablePositions)
		SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SelectablePerRenderable)

		SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, VisibilityTriangleIndex)

		SHADER_PARAMETER_RDG_BUFFER_UAV(RWStructuredBuffer<uint>, OutVisibleSelectableMask)
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);
};

enum class EDynamicMeshSelectableRenderableType : uint8
{
	Point,
	Line,
	Face,
	MAX
};

class FDynamicMeshSelectableRenderableType : SHADER_PERMUTATION_ENUM_CLASS(
	"RENDERABLE_TYPE", EDynamicMeshSelectableRenderableType);

class FDynamicMeshSelectableOverlayLayerCount : SHADER_PERMUTATION_SPARSE_INT("OVERLAY_LAYER_COUNT", 1, 2);

BEGIN_SHADER_PARAMETER_STRUCT(FDynamicMeshSelectableOverlayVSParameters, )
	SHADER_PARAMETER(FMatrix44f, LocalToClip)

	SHADER_PARAMETER(FVector2f, UnscaledViewSize)
	SHADER_PARAMETER(FVector2f, ViewSize)
	SHADER_PARAMETER(float, MaxPointSizePixels)
	SHADER_PARAMETER(float, LineWidthPixels)
	SHADER_PARAMETER(uint32, NumSelectableWords)
	SHADER_PARAMETER(uint32, bDrawSelected)

	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, SelectionMask)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, HoverMask)
	SHADER_PARAMETER_RDG_BUFFER_SRV(Buffer<uint>, SelectablePerRenderable)
END_SHADER_PARAMETER_STRUCT()

BEGIN_SHADER_PARAMETER_STRUCT(FDynamicMeshSelectableOverlayPSParameters, )
	SHADER_PARAMETER(float, MaxPointSizePixels)
	SHADER_PARAMETER(float, UnselectedPointSizePixels)
	SHADER_PARAMETER(float, SelectedPointSizePixels)
	SHADER_PARAMETER(float, LineWidthPixels)
	SHADER_PARAMETER(FVector2f, UnscaledViewSize)

	SHADER_PARAMETER(FVector4f, UnselectedColor)
	SHADER_PARAMETER(FVector4f, SelectedColor)
	SHADER_PARAMETER(FVector4f, HoverOverSelectedColor)
	SHADER_PARAMETER(FVector4f, HoverOverUnselectedColor)

	SHADER_PARAMETER(uint32, NumSelectableWords)

	SHADER_PARAMETER(FIntPoint, ViewRectMin)
	SHADER_PARAMETER(FVector2f, ViewSize)
	SHADER_PARAMETER(FVector2f, SceneDepthJitterPixels)

	SHADER_PARAMETER(float, SceneDeviceDepthMinimumTolerance)
	SHADER_PARAMETER(float, SceneDeviceDepthRelativeTolerance)
	SHADER_PARAMETER(float, OcclusionSlopeWeight)

	SHADER_PARAMETER_STRUCT(FDynamicMeshSelectableOcclusionParameters, Occlusion)

	SHADER_PARAMETER_RDG_TEXTURE(Texture2D<uint>, VisibilityTriangleIndex)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, VisibilityDepth)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float2>, VisibilityDepthGradient)
	SHADER_PARAMETER_RDG_TEXTURE(Texture2D<float>, SceneDepth)

	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, VisibleSelectableMask)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, SelectionMask)
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<uint>, HoverMask)
END_SHADER_PARAMETER_STRUCT()

class FDynamicMeshSelectableOverlayVS : public FGlobalShader
{
	DECLARE_EXPORTED_GLOBAL_SHADER(FDynamicMeshSelectableOverlayVS, MESHMODELINGTOOLSETSHADERS_API);
	SHADER_USE_PARAMETER_STRUCT(FDynamicMeshSelectableOverlayVS, FGlobalShader);

public:
	static constexpr uint32 NumVerticesPerPoint = 1;
	static constexpr uint32 NumVerticesPerLine = 2;
	static constexpr uint32 NumVerticesPerFace = 3;
	static constexpr uint32 NumTrianglesPerQuad = 2;
	static constexpr uint32 NumTrianglesPerFace = 1;

	using FParameters = FDynamicMeshSelectableOverlayVSParameters;
	using FPermutationDomain = TShaderPermutationDomain<FDynamicMeshSelectableRenderableType>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);
};

class FDynamicMeshSelectableOverlayPS : public FGlobalShader
{
	DECLARE_EXPORTED_GLOBAL_SHADER(FDynamicMeshSelectableOverlayPS, MESHMODELINGTOOLSETSHADERS_API);
	SHADER_USE_PARAMETER_STRUCT(FDynamicMeshSelectableOverlayPS, FGlobalShader);

public:
	using FParameters = FDynamicMeshSelectableOverlayPSParameters;
	using FPermutationDomain = TShaderPermutationDomain<FDynamicMeshSelectableRenderableType>;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
	static void ModifyCompilationEnvironment(
		const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment);
};

class FDynamicMeshSelectableOverlayComposePS : public FGlobalShader
{
	DECLARE_EXPORTED_GLOBAL_SHADER(FDynamicMeshSelectableOverlayComposePS, MESHMODELINGTOOLSETSHADERS_API);
	SHADER_USE_PARAMETER_STRUCT(FDynamicMeshSelectableOverlayComposePS, FGlobalShader);

public:
	using FPermutationDomain = TShaderPermutationDomain<FDynamicMeshSelectableOverlayLayerCount>;

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)

		SHADER_PARAMETER_RDG_TEXTURE_ARRAY(Texture2D, OverlayLayers, [2])
		SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, EyeAdaptationBuffer)

		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters);
};

MESHMODELINGTOOLSETSHADERS_API FRHIVertexDeclaration* GetDynamicMeshSelectionTriangleVertexDeclaration();
MESHMODELINGTOOLSETSHADERS_API FRHIVertexDeclaration* GetDynamicMeshSelectableOverlayVertexDeclaration(EDynamicMeshSelectableRenderableType RenderableType);
MESHMODELINGTOOLSETSHADERS_API uint32 GetDynamicMeshSelectableOverlayNumVerticesPerRenderable(EDynamicMeshSelectableRenderableType RenderableType);
MESHMODELINGTOOLSETSHADERS_API uint32 GetDynamicMeshSelectableOverlayNumTrianglesPerRenderable(EDynamicMeshSelectableRenderableType RenderableType);

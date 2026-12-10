// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ScreenPass.h"
#include "OverridePassSequence.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "PostProcess/LensDistortion.h"
#include "SceneView.h"

//UE_ENABLE_DEBUG_DRAWING i.e. !(UE_BUILD_SHIPPING || UE_BUILD_TEST) || WITH_EDITOR
//Only available in Debug/Development/Editor builds due to current use cases, but can be extended in future
#if UE_ENABLE_DEBUG_DRAWING

/** Base class for a global pixel shader which renders primitives (outlines, helpers, etc). */
class FCompositePrimitiveShaderBase : public FGlobalShader
{
public:
	static const uint32 kMSAASampleCountMax = 8;

	class FSampleCountDimension : SHADER_PERMUTATION_RANGE_INT("MSAA_SAMPLE_COUNT", 1, kMSAASampleCountMax + 1);
	class FMSAADontResolve : SHADER_PERMUTATION_BOOL("MSAA_DONT_RESOLVE");
	using FPermutationDomain = TShaderPermutationDomain<FSampleCountDimension, FMSAADontResolve>;

	static bool ShouldCompilePermutation(const FPermutationDomain& PermutationVector, const EShaderPlatform Platform)
	{
		const int32 SampleCount = PermutationVector.Get<FSampleCountDimension>();
		const bool bMSAADontResolve = PermutationVector.Get<FMSAADontResolve>();

		// Only use permutations with valid MSAA sample counts.
		if (!FMath::IsPowerOfTwo(SampleCount))
		{
			return false;
		}
		if (!RHISupportsMSAA(Platform) && (SampleCount > 1 || bMSAADontResolve))
		{
			return false;
		}

		return IsPCPlatform(Platform);
	}

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		return ShouldCompilePermutation(PermutationVector, Parameters.Platform);
	}

	FCompositePrimitiveShaderBase() = default;
	FCompositePrimitiveShaderBase(const ShaderMetaType::CompiledShaderInitializerType& Initializer)
		: FGlobalShader(Initializer)
	{}
};

/**
 * The view editor and debug primitives draw with after the tonemapper. Renderer state (element lists, collectors, base pass inputs) stays on the
 * parent view, which FViewInfo::FromSceneView returns for View.
 */
struct FCompositePrimitiveView
{
	FCompositePrimitiveView(const FViewInfo& ParentView, const FIntRect& InViewRect);

	/** Copy of the parent's FSceneView without TAA jitter or material texture mip bias, holding the composite view uniform buffers. */
	FSceneView View;

	/** The rect the primitives are drawn in, the composite counterpart of FViewInfo::ViewRect. */
	FIntRect ViewRect;

	/** 1, because the primitives draw after the tonemapper; the composite counterpart of FViewInfo::PreExposure. */
	float PreExposure = 1.0f;
};

/** Creates the composite primitive view of ParentView at ViewRect on the graph builder with NumMSAASamples scene color samples. */
const FCompositePrimitiveView& CreateCompositePrimitiveView(FRDGBuilder& GraphBuilder, const FViewInfo& ParentView, FIntRect ViewRect, uint32 NumMSAASamples);

void TemporalUpscaleDepthPass(
	FRDGBuilder& GraphBuilder,
	const FViewInfo& View,
	const FScreenPassTexture& InSceneColor,
	FScreenPassTexture& InOutSceneDepth,
	FVector2f& SceneDepthJitter);

void PopulateDepthPass(FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FScreenPassTexture& InSceneColor, 
	const FScreenPassTexture& InSceneDepth, 
	FRDGTextureRef OutPopColor, 
	FRDGTextureRef OutPopDepth, 
	const FIntRect& OutputViewRect,
	const FVector2f& SceneDepthJitter,
	uint32 NumMSAASamples,
	bool bForceDrawColor = false,
	bool bUseMetalPlatformHDRDecode = false);
	

/**
 * Authoring overlay: off-screen layer receiving all editor and debug elements.
 */
struct FAuthoringOverlay
{
	static constexpr EPixelFormat ColorFormat = PF_FloatRGBA;
	static constexpr EPixelFormat DepthFormat = PF_R32_FLOAT;

	FScreenPassTexture Color;

	// [Optional] Device Z to write to the view family depth output. Only allocated when that output is requested, and fully
	// written by the editor primitive pass.
	FRDGTextureRef Depth = nullptr;

	// When the alpha channel isn't processed, output 0 alpha instead of the scene alpha. Set when editor or debug primitives are resolved.
	bool bClearSceneAlpha = false;

	bool IsValid() const
	{
		return Color.IsValid();
	}
};

// Premultiplied "over" blending into the overlay.
FRHIBlendState* GetAuthoringOverlayBlendState();

struct FComposePrimitivesToOverlayInputs
{
	// [Required] Primitive color/depth/stencil (optionally MSAA) to resolve into the overlay.
	FRDGTextureRef PrimitivesColor = nullptr;
	FRDGTextureRef PrimitivesDepth = nullptr;
	FIntRect PrimitivesViewRect;

	// [Required] Scene depth used to detect occluded primitives, and its jitter.
	FScreenPassTexture SceneDepth;
	FVector2f SceneDepthJitter = FVector2f::ZeroVector;

	// When false, primitives are never considered occluded.
	bool bTestAgainstSceneDepth = true;

	// [Optional] Lens distortion applied on the scene color.
	FLensDistortionLUT LensDistortionLUT;

	bool bOpaqueEditorGizmo = false;
	bool bCompositeAnyNonNullDepth = false;
	float OccludedDitheringPatternSize = 2.0f;
	float OccludedDithering = 0.0f;
	float OccludedBrightness = 1.0f;

	// Write max(scene, primitive) device Z into Overlay.Depth, if allocated.
	bool bWriteOverlayDepth = false;
};

// Resolves primitives drawn off-screen into the overlay: MSAA resolve and dithering of occluded parts. With a multisampled
// overlay, samples are copied one to one instead of resolved, which requires matching sample counts.
void AddComposePrimitivesToOverlayPass(FRDGBuilder& GraphBuilder, const FViewInfo& View, const FComposePrimitivesToOverlayInputs& Inputs, FAuthoringOverlay& Overlay);


class FComposePrimitivesToOverlayPS : public FCompositePrimitiveShaderBase
{
public:
	class FWriteDepth : SHADER_PERMUTATION_BOOL("WRITE_DEPTH");
					
	using FPermutationDomain = TShaderPermutationDomain<FWriteDepth, FSampleCountDimension, FMSAADontResolve>;
			
	DECLARE_GLOBAL_SHADER(FComposePrimitivesToOverlayPS);
	SHADER_USE_PARAMETER_STRUCT(FComposePrimitivesToOverlayPS, FCompositePrimitiveShaderBase);

	BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
		SHADER_PARAMETER_STRUCT_REF(FViewUniformShaderParameters, View)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, Depth)
		SHADER_PARAMETER_STRUCT(FScreenPassTextureViewportParameters, EditorPrimitives)
		SHADER_PARAMETER_ARRAY(FVector4f, SampleOffsetArray, [FCompositePrimitiveShaderBase::kMSAASampleCountMax])

		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, UndistortingDisplacementTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState,  UndistortingDisplacementSampler)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<float>, EditorPrimitivesDepth)
		SHADER_PARAMETER_RDG_TEXTURE_SRV(Texture2D<uint2>, EditorPrimitivesStencil)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, EditorPrimitivesColor)
		SHADER_PARAMETER_RDG_TEXTURE(Texture2D, DepthTexture)
		SHADER_PARAMETER_SAMPLER(SamplerState,  DepthSampler)

		SHADER_PARAMETER(FScreenTransform, PassSvPositionToViewportUV)
		SHADER_PARAMETER(FScreenTransform, ViewportUVToDepthUV)
		SHADER_PARAMETER(FScreenTransform, ViewportUVToEditorPrimitivesUV)
		SHADER_PARAMETER(uint32, bOpaqueEditorGizmo)
		SHADER_PARAMETER(uint32, bCompositeAnyNonNullDepth)
		SHADER_PARAMETER(FVector2f, DepthTextureJitter)
		SHADER_PARAMETER(float, OccludedDitheringPatternSize)
		SHADER_PARAMETER(float, OccludedDithering)
		SHADER_PARAMETER(float, OccludedBrightness)
		RENDER_TARGET_BINDING_SLOTS()
	END_SHADER_PARAMETER_STRUCT()

	// SDPG_World means "with occlusion", SDPG_Foreground means "without occlusion". But, SDPG_Foreground can be drawn fully opaque, or with dithering on 'occluded' areas (e.g. gizmos).
	// The stencil flag marks which areas should *not* receive dithering.
	static constexpr uint32 EditorStencilFlagForegroundNoDithering = 0x1;

	static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
	{
		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		const int32 SampleCount = PermutationVector.Get<FSampleCountDimension>();

		// Only use permutations with valid MSAA sample counts.
		if (!FMath::IsPowerOfTwo(SampleCount))
		{
			return false;
		}
		if (!RHISupportsMSAA(Parameters.Platform) && SampleCount > 1)
		{
			return false;
		}
		if (PermutationVector.Get<FMSAADontResolve>() && SampleCount == 1)
		{
			return false;
		}

		return true;
	}

	static void ModifyCompilationEnvironment(const FGlobalShaderPermutationParameters& Parameters, FShaderCompilerEnvironment& OutEnvironment)
	{
		FCompositePrimitiveShaderBase::ModifyCompilationEnvironment(Parameters, OutEnvironment);

		OutEnvironment.SetDefine(TEXT("EDITOR_STENCIL_FLAG_FOREGROUND_NO_DITHERING"), EditorStencilFlagForegroundNoDithering);
		OutEnvironment.SetRenderTargetOutputFormat(0, FAuthoringOverlay::ColorFormat);

		const FPermutationDomain PermutationVector(Parameters.PermutationId);
		if (PermutationVector.Get<FWriteDepth>())
		{
			OutEnvironment.SetRenderTargetOutputFormat(1, FAuthoringOverlay::DepthFormat);
		}
	}
};

#endif //#if UE_ENABLE_DEBUG_DRAWING

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HDRHelper.h"
#include "Layout/SlateRect.h"
#include "Layout/Clipping.h"
#include "ScreenPass.h"

struct FSlateSceneItemOp;

struct FSlateClippingOp
{
	union
	{
		struct
		{
			FSlateRect Rect;
		} Data_Scissor;

		struct
		{
			TConstArrayView<FSlateClippingZone> Zones;
		} Data_Stencil;
	};

	FVector2f Offset;
	/**
	 * Set when the elements are drawn into a 3D view (UE::SlateRHI::AddSceneDrawPass): the item the op's batches draw with.
	 * Every item has an op, a scissor at the item's rect when unclipped; its clip zones are always stencil quads, projected by the item and bounded by its rect.
	 */
	const FSlateSceneItemOp* SceneItem;
	EClippingMethod Method;
	uint8 MaskingId;

	static inline FSlateClippingOp* Scissor(FRDGBuilder& GraphBuilder, FVector2f Offset, FSlateRect Rect)
	{
		FSlateClippingOp* Op = GraphBuilder.AllocPOD<FSlateClippingOp>();
		Op->Data_Scissor.Rect = Rect;
		Op->Offset = Offset;
		Op->SceneItem = nullptr;
		Op->Method = EClippingMethod::Scissor;
		Op->MaskingId = 0;
		return Op;
	}

	static inline FSlateClippingOp* Stencil(FRDGBuilder& GraphBuilder, FVector2f Offset, TConstArrayView<FSlateClippingZone> Zones, int32 MaskingId)
	{
		FSlateClippingOp* Op = GraphBuilder.AllocPOD<FSlateClippingOp>();
		Op->Data_Stencil.Zones = Zones;
		Op->Offset = Offset;
		Op->SceneItem = nullptr;
		Op->Method = EClippingMethod::Stencil;
		Op->MaskingId = MaskingId;
		return Op;
	}
};

bool GetSlateClippingPipelineState(const FSlateClippingOp* ClippingStateOp, FRHIDepthStencilState*& OutDepthStencilState, uint8& OutStencilRef);

void SetSlateClipping(FRHICommandList& RHICmdList, const FSlateClippingOp* ClippingStateOp, FIntRect ViewportRect);

/** r.HDR.UI.CompositeBlend: 0 blends the UI and scene tints in gamma space, 1 in linear. */
int32 GetSlateHDRUICompositeBlend();

struct FSlatePostProcessBlurPassInputs
{
	// An optional in/out separately composited UI texture that is composited with the input.
	// When bClearCompositeUITexture is true (the default), the output rect is also reset to transparent.
	FRDGTexture* SDRCompositeUITexture = nullptr;
	FRDGTexture* InputTexture = nullptr;
	FRDGTexture* OutputTexture = nullptr;
	ERenderTargetLoadAction OutputLoadAction = ERenderTargetLoadAction::ELoad;

	// An optional set of inputs for when a blur is performed as part of a slate render batch.
	const FSlateClippingOp* ClippingOp = nullptr;
	const FDepthStencilBinding* ClippingStencilBinding = nullptr;
	FIntRect ClippingElementsViewRect;

	FIntRect InputRect;
	FIntRect OutputRect;
	uint32 KernelSize = 0;
	float  Strength = 0.0f;
	uint32 DownsampleAmount = 0;
	FVector4f CornerRadius = FVector4f::Zero();
	float HDRPaperWhiteInNits = UE_HDR_REFERENCE_WHITE_NITS;
	float HDRMaximumLuminanceInNits = UE_HDR_DEFAULT_MAX_LUMINANCE_NITS;

	// When SDRCompositeUITexture is set, also reset its output rect to transparent ("punch out") on upsample.
	// Disable this when the composite UI texture must be preserved for later use (e.g. capturing into a post buffer).
	bool bClearCompositeUITexture = true;

	// Scene and UI share an encoding; skip HDR conversion.
	bool bSceneIsSDR = false;
};

extern ETextureCreateFlags GetSlateTransientRenderTargetFlags();
extern ETextureCreateFlags GetSlateTransientDepthStencilFlags();

/** Directly copies or resamples Input into Output with bilinear interpolation if the extent is different. */
SLATERHIRENDERER_API void AddSlatePostProcessCopy(FRDGBuilder& GraphBuilder, FScreenPassTexture Input, FScreenPassTexture Output);

SLATERHIRENDERER_API void AddSlatePostProcessBlurPass(FRDGBuilder& GraphBuilder, const FSlatePostProcessBlurPassInputs& Inputs);

// UI material blend modes that must be combined against the composited scene, not the separate SDR UI layer.
// (In SDR/HDR composite modes the UI is drawn to its own texture, so these would otherwise blend against empty UI.)
enum class ESlateSceneTintMode
{
	None,
	Modulate,	// dst = scene * tint
	Additive,	// dst = scene + tint
	MAX
};

/** One scene-tint material's screen region and the clipping it was drawn with. */
struct FSlateSceneTintRegion
{
	// In ElementsTexture space.
	FIntRect Rect;
	const FSlateClippingOp* ClippingOp = nullptr;
};

struct FSlateSceneTintComposeInputs
{
	// HDR scene texture.
	FRDGTexture* SceneTexture = nullptr;
	// Separately composited SDR UI texture.
	FRDGTexture* ElementsTexture = nullptr;
	// Regions, in ElementsTexture space, covered by the materials. Both textures are sampled through them, so
	// SceneTexture must share ElementsTexture's extent.
	TConstArrayView<FSlateSceneTintRegion> Regions;
	// Bounding rect of Regions; the intermediate is this size and UnionRect.Min maps to its origin.
	FIntRect UnionRect;
	float HDRPaperWhiteInNits = UE_HDR_REFERENCE_WHITE_NITS;
	float HDRMaximumLuminanceInNits = UE_HDR_DEFAULT_MAX_LUMINANCE_NITS;
	// Scene and UI share an encoding; skip HDR conversion.
	bool bSceneIsSDR = false;
};

/**
 * Composites scene + UI into a UnionRect-sized texture: linear, or in the scene's encoding when the scene is SDR.
 * Texels outside Regions are undefined.
 */
FRDGTexture* AddSlateSceneTintComposePass(FRDGBuilder& GraphBuilder, const FSlateSceneTintComposeInputs& Inputs);

struct FSlateSceneTintWriteBackInputs
{
	// Composited scene + UI the tint blends against (the emulated blend's "dst" operand), UnionRect-sized at origin. Read only; the combined result goes to OutputTexture.
	FRDGTexture* IntermediateTexture = nullptr;
	// Tint the materials rendered over the blend identity; combined with IntermediateTexture in-shader.
	FRDGTexture* TintTexture = nullptr;
	// HDR scene texture the blended regions are re-encoded into.
	FRDGTexture* OutputTexture = nullptr;
	// SDR UI texture that gets the regions punched out to transparent.
	FRDGTexture* ElementsTexture = nullptr;
	// How the tint combines with the composited scene (multiply for Modulate, add for Additive).
	ESlateSceneTintMode BlendMode = ESlateSceneTintMode::Modulate;
	// Holdout coverage bypasses color decoding.
	bool bTintIsCoverage = false;
	// UI paper white (nits); the Additive combine uses it to reconcile the scene and tint luminance scales.
	float HDRPaperWhiteInNits = UE_HDR_REFERENCE_WHITE_NITS;
	// Display peak (nits); clamps the combined result in both blend modes, and the Additive luminance scale.
	float HDRMaximumLuminanceInNits = UE_HDR_DEFAULT_MAX_LUMINANCE_NITS;
	// Scene and UI share an encoding; skip HDR conversion.
	bool bSceneIsSDR = false;
	// Each region is written back with its own clipping. Stencil clipping needs ClippingStencilBinding.
	TConstArrayView<FSlateSceneTintRegion> Regions;
	FIntRect UnionRect;

	const FDepthStencilBinding* ClippingStencilBinding = nullptr;
	// Stencil op whose mask ClippingStencilBinding already holds; regions using it skip rebuilding the mask.
	const FSlateClippingOp* PreservedStencilOp = nullptr;
	FIntRect ClippingElementsViewRect;
};

/**
 * Combines the material tints with the composited scene+UI base in-shader (in the composite's blend space), re-encodes
 * each region into the HDR scene, and punches transparent holes in the UI texture so the final UI composite does not
 * double-draw them.
 */
void AddSlateSceneTintWriteBackPass(FRDGBuilder& GraphBuilder, const FSlateSceneTintWriteBackInputs& Inputs);

/** r.HDR.UI.Level, read from the render-thread shadow so pass setup matches render-thread reads in the frame it changes. */
float GetSlateHDRUILevel();

/** The composite UI luminance shared by every pass supplying it; see HDRGetUILuminance(). */
float GetSlateHDRCompositeUILuminance(float HDRPaperWhiteInNits, float MaxLuminance);

struct FSlatePostProcessColorDeficiencyPassInputs
{
	FScreenPassTexture InputTexture;
	FScreenPassTexture OutputTexture;
};

void AddSlatePostProcessColorDeficiencyPass(FRDGBuilder& GraphBuilder, const FSlatePostProcessColorDeficiencyPassInputs& Inputs);

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HDRHelper.h"
#include "Layout/SlateRect.h"
#include "Layout/Clipping.h"
#include "ScreenPass.h"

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
	EClippingMethod Method;
	uint8 MaskingId;

	static inline FSlateClippingOp* Scissor(FRDGBuilder& GraphBuilder, FVector2f Offset, FSlateRect Rect)
	{
		FSlateClippingOp* Op = GraphBuilder.AllocPOD<FSlateClippingOp>();
		Op->Data_Scissor.Rect = Rect;
		Op->Offset = Offset;
		Op->Method = EClippingMethod::Scissor;
		Op->MaskingId = 0;
		return Op;
	}

	static inline FSlateClippingOp* Stencil(FRDGBuilder& GraphBuilder, FVector2f Offset, TConstArrayView<FSlateClippingZone> Zones, int32 MaskingId)
	{
		FSlateClippingOp* Op = GraphBuilder.AllocPOD<FSlateClippingOp>();
		Op->Data_Stencil.Zones = Zones;
		Op->Offset = Offset;
		Op->Method = EClippingMethod::Stencil;
		Op->MaskingId = MaskingId;
		return Op;
	}
};

bool GetSlateClippingPipelineState(const FSlateClippingOp* ClippingStateOp, FRHIDepthStencilState*& OutDepthStencilState, uint8& OutStencilRef);

void SetSlateClipping(FRHICommandList& RHICmdList, const FSlateClippingOp* ClippingStateOp, FIntRect ViewportRect);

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
};

extern ETextureCreateFlags GetSlateTransientRenderTargetFlags();
extern ETextureCreateFlags GetSlateTransientDepthStencilFlags();

/** Directly copies or resamples Input into Output with bilinear interpolation if the extent is different. */
SLATERHIRENDERER_API void AddSlatePostProcessCopy(FRDGBuilder& GraphBuilder, FScreenPassTexture Input, FScreenPassTexture Output);

SLATERHIRENDERER_API void AddSlatePostProcessBlurPass(FRDGBuilder& GraphBuilder, const FSlatePostProcessBlurPassInputs& Inputs);

// UI material blend modes that must be combined against the composited scene, not the separate SDR UI layer.
// (In HDR composite mode the UI is drawn to its own texture, so these would otherwise blend against empty UI.)
enum class ESlateSceneTintMode
{
	None,
	Modulate,	// dst = scene * tint
	Additive,	// dst = scene + tint
	MAX
};

struct FSlateSceneTintComposeInputs
{
	// HDR scene texture.
	FRDGTexture* SceneTexture = nullptr;
	// Separately composited SDR UI texture.
	FRDGTexture* ElementsTexture = nullptr;
	// Region, in ElementsTexture space, covered by the material. Both textures are sampled through this rect, so
	// SceneTexture must share ElementsTexture's extent.
	FIntRect Rect;
	float HDRPaperWhiteInNits = UE_HDR_REFERENCE_WHITE_NITS;
	float HDRMaximumLuminanceInNits = UE_HDR_DEFAULT_MAX_LUMINANCE_NITS;
};

/**
 * Composites the HDR scene and the separately-composited SDR UI over Rect into a region-sized transient intermediate
 * (in the linear working space the blur path uses). A UI material can then blend against the result so it combines
 * with the real scene + UI instead of the otherwise-empty UI texture. Returns the intermediate (region-sized, origin).
 */
FRDGTexture* AddSlateSceneTintComposePass(FRDGBuilder& GraphBuilder, const FSlateSceneTintComposeInputs& Inputs);

struct FSlateSceneTintWriteBackInputs
{
	// Composited scene + UI the tint blends against (the emulated blend's "dst" operand), region-sized at origin. Read only; the combined result goes to OutputTexture.
	FRDGTexture* IntermediateTexture = nullptr;
	// Tint the material rendered over the blend identity; combined with IntermediateTexture in-shader.
	FRDGTexture* TintTexture = nullptr;
	// HDR scene texture the blended region is re-encoded into.
	FRDGTexture* OutputTexture = nullptr;
	// SDR UI texture that gets the region punched out to transparent.
	FRDGTexture* ElementsTexture = nullptr;
	// How the tint combines with the composited scene (multiply for Modulate, add for Additive).
	ESlateSceneTintMode BlendMode = ESlateSceneTintMode::Modulate;
	// UI paper white (nits); the Additive combine uses it to reconcile the scene and tint luminance scales.
	float HDRPaperWhiteInNits = UE_HDR_REFERENCE_WHITE_NITS;
	// Display peak (nits); clamps the combined result in both blend modes, and the Additive luminance scale.
	float HDRMaximumLuminanceInNits = UE_HDR_DEFAULT_MAX_LUMINANCE_NITS;
	FIntRect Rect;

	const FSlateClippingOp* ClippingOp = nullptr;
	const FDepthStencilBinding* ClippingStencilBinding = nullptr;
	FIntRect ClippingElementsViewRect;
};

/**
 * Combines the material tint with the composited scene+UI base in-shader (in the composite's blend space), re-encodes
 * into the HDR scene, and punches a transparent hole in the UI texture so the final UI composite does not double-draw.
 */
void AddSlateSceneTintWriteBackPass(FRDGBuilder& GraphBuilder, const FSlateSceneTintWriteBackInputs& Inputs);

/**
 * The composite UI luminance shared by every pass supplying it: the base level (explicit luminance or paper
 * white), re-targeted to displays brighter than the UI's 1000-nit reference, scaled by the UI level, and
 * clamped to the display.
 */
float GetSlateHDRCompositeUILuminance(float HDRPaperWhiteInNits, float MaxLuminance);

struct FSlatePostProcessColorDeficiencyPassInputs
{
	FScreenPassTexture InputTexture;
	FScreenPassTexture OutputTexture;
};

void AddSlatePostProcessColorDeficiencyPass(FRDGBuilder& GraphBuilder, const FSlatePostProcessColorDeficiencyPassInputs& Inputs);

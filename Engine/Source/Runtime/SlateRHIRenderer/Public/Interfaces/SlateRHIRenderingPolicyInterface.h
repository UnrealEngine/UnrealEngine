// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HDRHelper.h"
#include "ScreenPass.h"

#define UE_API SLATERHIRENDERER_API

struct FSlatePostProcessSimpleBlurPassInputs
{
	FScreenPassTexture InputTexture;
	FScreenPassTexture OutputTexture;
	float Strength = 0.0f;

	// Optional separately composited SDR UI texture. When set (SDR/HDR composite modes), it is composited with InputTexture
	// before blurring. The blurred result is written to the post buffer as SDR.
	FRDGTexture* SDRCompositeUITexture = nullptr;

	// Paper white level used when compositing the SDR UI into the HDR scene.
	float HDRPaperWhiteInNits = UE_HDR_REFERENCE_WHITE_NITS;

	// Scene and UI share an encoding; skip HDR conversion.
	bool bSceneIsSDR = false;
};

struct FSlatePostProcessSimpleCopyPassInputs
{
	FScreenPassTexture InputTexture;
	FScreenPassTexture OutputTexture;

	// Optional separately composited SDR UI texture. When set (SDR/HDR composite modes), it is composited with InputTexture
	// and the result is written to the post buffer as SDR. Otherwise the input is copied directly.
	FRDGTexture* SDRCompositeUITexture = nullptr;

	// Paper white level used when compositing the SDR UI into the HDR scene.
	float HDRPaperWhiteInNits = UE_HDR_REFERENCE_WHITE_NITS;
	float HDRMaximumLuminanceInNits = UE_HDR_DEFAULT_MAX_LUMINANCE_NITS;

	// Scene and UI share an encoding; skip HDR conversion.
	bool bSceneIsSDR = false;
};

UE_API void AddSlatePostProcessCopy(FRDGBuilder& GraphBuilder, FScreenPassTexture Input, FScreenPassTexture Output);
UE_API void AddSlatePostProcessCopy(FRDGBuilder& GraphBuilder, const FSlatePostProcessSimpleCopyPassInputs& Inputs);
UE_API void AddSlatePostProcessBlurPass(FRDGBuilder& GraphBuilder, const FSlatePostProcessSimpleBlurPassInputs& Inputs);

#undef UE_API

//////////////////////////////////////////////////////////////////////////
// Deprecated API

#include "CoreMinimal.h"
#include "RendererInterface.h"
#include "Rendering/RenderingCommon.h"
#include "Rendering/ShaderResourceManager.h"
#include "Rendering/DrawElements.h"
#include "Rendering/RenderingPolicy.h"

class UE_DEPRECATED(5.5, "FSlateRHIRenderingPolicyInterface is no longer used.") FSlateRHIRenderingPolicyInterface
{
public:
	FSlateRHIRenderingPolicyInterface(const class FSlateRHIRenderingPolicy* InRenderingPolicy) {}

	static int32 GetProcessSlatePostBuffers() { return 0; }

	bool IsValid() const { return false; }
	bool IsVertexColorInLinearSpace() const { return false; }
	bool GetApplyColorDeficiencyCorrection() const { return false; }
	void BlurRectExternal(FRHICommandListImmediate& RHICmdList, FRHITexture* BlurSrc, FRHITexture* BlurDst, FIntRect SrcRect, FIntRect DstRect, float BlurStrength) const {}
};

class UE_DEPRECATED(5.5, "Use ICustomSlateElement instead.") ICustomSlateElementRHI : public ICustomSlateElement
{
public:
	UE_DEPRECATED(5.5, "Use Draw_RenderThread with an RDG builder instead")
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	virtual void Draw_RHIRenderThread(FRHICommandListImmediate& RHICmdList, const FTextureRHIRef& RenderTarget, const FSlateCustomDrawParams& Params, FSlateRHIRenderingPolicyInterface RenderingPolicyInterface) {}
PRAGMA_ENABLE_DEPRECATION_WARNINGS
};

//////////////////////////////////////////////////////////////////////////

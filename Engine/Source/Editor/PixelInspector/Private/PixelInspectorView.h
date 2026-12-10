// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/EnumAsByte.h"
#include "Engine/EngineTypes.h"
#include "Math/Color.h"
#include "Math/IntRect.h"
#include "Math/UnrealMathSSE.h"
#include "Math/Vector.h"
#include "UObject/Object.h"
#include "UObject/UObjectGlobals.h"
#include "PixelInspectorSubsystem.h"

#include "PixelInspectorView.generated.h"

struct FPixelInspectorSample;

#define FinalColorContextGridSize 7

// Note: UPixelInspectorView is only ever created as a transient object, so making properties transient is redundant.

UCLASS(HideCategories = Object, MinimalAPI)
class UPixelInspectorView : public UObject
{
	GENERATED_UCLASS_BODY()

	/** Substrate material properties. */
	UPROPERTY(VisibleAnywhere, Category = Substrate)
	FPixelInspectorSubstrateSample Substrate;

	/** Decoded context colors; unavailable cells use the existing green UI sentinel. */
	FLinearColor FinalColorContext[FinalColorContextGridSize*FinalColorContextGridSize];

	/** Linearized final color. PQ/scRGB: Rec.709, 1.0 = 100 nits. */
	UPROPERTY(VisibleAnywhere, category = FinalColor)
	FLinearColor FinalColor;

	/** Amount of exposure applied to Scene Color due to auto-exposure and/or exposure compensation. */
	UPROPERTY(VisibleAnywhere, category = SceneColor)
	float PreExposure;

	/** HDR scene-linear color in working color space, before post-processing. Previously called Scene Color. */
	UPROPERTY(VisibleAnywhere, category = SceneColor, meta = (DisplayName = "Scene Color Before Post-Processing"))
	FLinearColor SceneColorBeforePostProcessing;

	/** HDR scene-linear color in working color space, before tone mapping. Previously called Hdr Color. */
	UPROPERTY(VisibleAnywhere, category = SceneColor)
	FLinearColor SceneColorBeforeTonemap;

	/** Luminance of the Scene Color Before Tonemap. */
	UPROPERTY(VisibleAnywhere, category = SceneColor)
	float LuminanceBeforeTonemap;

	/** From the GBufferA RGB Channels. */
	UPROPERTY(VisibleAnywhere, category = GBufferA)
	FVector Normal;

	/** From the GBufferA A Channel. */
	UPROPERTY(VisibleAnywhere, category = GBufferA)
	float PerObjectGBufferData;

	/** From the GBufferB R Channel. */
	UPROPERTY(VisibleAnywhere, category = GBufferB)
	float Metallic;

	/** From the GBufferB G Channel. */
	UPROPERTY(VisibleAnywhere, category = GBufferB)
	float Specular;

	/** From the GBufferB B Channel. */
	UPROPERTY(VisibleAnywhere, category = GBufferB)
	float Roughness;

	/** From the GBufferB A Channel encoded with SelectiveOutputMask. */
	UPROPERTY(VisibleAnywhere, category = GBufferB)
	TEnumAsByte<enum EMaterialShadingModel> MaterialShadingModel;

	/** From the GBufferB A Channel encoded with ShadingModel. */
	UPROPERTY(VisibleAnywhere, category = GBufferB)
	int32 SelectiveOutputMask;

	/** From the GBufferC RGB Channels. */
	UPROPERTY(VisibleAnywhere, category = GBufferC)
	FLinearColor BaseColor;

	/** From the GBufferC A Channel encoded with AmbientOcclusion. */
	UPROPERTY(VisibleAnywhere, category = GBufferC)
	float IndirectIrradiance;

	/** From the GBufferC A Channel encoded with IndirectIrradiance. */
	UPROPERTY(VisibleAnywhere, category = GBufferC)
	float AmbientOcclusion;

	//Custom Data section

	/** From the GBufferD RGB Channels. */
	UPROPERTY(VisibleAnywhere, category = GBufferD)
	FLinearColor SubSurfaceColor;

	/** From the GBufferD RGB Channels. */
	UPROPERTY(VisibleAnywhere, category = GBufferD)
	FVector SubsurfaceProfile;

	/** From the GBufferD A Channel. */
	UPROPERTY(VisibleAnywhere, category = GBufferD)
	float Opacity;

	/** From the GBufferD R Channel. */
	UPROPERTY(VisibleAnywhere, category = GBufferD)
	float ClearCoat;

	/** From the GBufferD G Channel. */
	UPROPERTY(VisibleAnywhere, category = GBufferD)
	float ClearCoatRoughness;

	/** From the GBufferD RG Channels. */
	UPROPERTY(VisibleAnywhere, category = GBufferD)
	FVector WorldNormal;

	/** From the GBufferD B Channel. */
	UPROPERTY(VisibleAnywhere, category = GBufferD)
	float BackLit;

	/** From the GBufferD A Channel. */
	UPROPERTY(VisibleAnywhere, category = GBufferD)
	float Cloth;

	/** From the GBufferD RG Channels. */
	UPROPERTY(VisibleAnywhere, category = GBufferD)
	FVector EyeTangent;

	/** From the GBufferD B Channel. */
	UPROPERTY(VisibleAnywhere, category = GBufferD)
	float IrisMask;

	/** From the GBufferD A Channel. */
	UPROPERTY(VisibleAnywhere, category = GBufferD)
	float IrisDistance;

	/** Whether the displayed legacy material fields were available for this snapshot. */
	UPROPERTY(VisibleAnywhere, Category = GBufferA)
	bool bGBufferValid = false;

	/** Whether the displayed shading-model-specific fields have a supported decoder. */
	UPROPERTY(VisibleAnywhere, Category = GBufferD)
	bool bCustomDataValid = false;

	/** Populate the panel from the same immutable snapshot used by scripting; mark missing context cells green. */
	void SetFromSample(const FPixelInspectorSample& Result);

	/** Map a valid context cell to a pixel of the sampled viewport, accounting for letterboxing and resolution scaling. */
	bool GetContextCoordinate(int32 Row, int32 Column, FIntPoint& OutCoordinate) const;

	int32 SampleViewportId = INDEX_NONE;

	FIntPoint SampleViewportSize = FIntPoint::ZeroValue;

private:
	/** Requested pixel of the displayed snapshot, independent of subsequent mouse movement. */
	FIntPoint SampleCoordinate = FIntPoint::ZeroValue;

	FIntRect SampleViewRect = FIntRect(0, 0, 0, 0);

	/** Rendered final-color dimensions used to map context texture pixels back to viewport pixels. */
	FIntPoint FinalColorViewSize = FIntPoint::ZeroValue;

	TArray<bool> ContextValid;
};

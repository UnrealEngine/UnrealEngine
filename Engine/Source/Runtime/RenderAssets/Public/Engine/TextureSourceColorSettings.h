// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/TextureDefines.h"
#include "Math/Vector2D.h"

#include "TextureSourceColorSettings.generated.h"

#define UE_API RENDERASSETS_API

USTRUCT(BlueprintType)
struct FTextureSourceColorSettings
{
	GENERATED_USTRUCT_BODY()

	/** Default constructor. */
	UE_API FTextureSourceColorSettings();

	/** Source encoding of the texture, exposing more options than just sRGB. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = ColorManagement)
	ETextureSourceEncoding EncodingOverride;

	/** Source color space of the texture. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = ColorManagement)
	ETextureColorSpace ColorSpace;

	/** Red chromaticity coordinate of the source color space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = ColorManagement, meta = (EditCondition = "ColorSpace == ETextureColorSpace::TCS_Custom", EditConditionHides))
	FVector2D RedChromaticityCoordinate;

	/** Green chromaticity coordinate of the source color space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = ColorManagement, meta = (EditCondition = "ColorSpace == ETextureColorSpace::TCS_Custom", EditConditionHides))
	FVector2D GreenChromaticityCoordinate;

	/** Blue chromaticity coordinate of the source color space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = ColorManagement, meta = (EditCondition = "ColorSpace == ETextureColorSpace::TCS_Custom", EditConditionHides))
	FVector2D BlueChromaticityCoordinate;

	/** White chromaticity coordinate of the source color space. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = ColorManagement, meta = (EditCondition = "ColorSpace == ETextureColorSpace::TCS_Custom", EditConditionHides))
	FVector2D WhiteChromaticityCoordinate;

	/** Chromatic adaption method applied if the source white point differs from the working color space white point. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = ColorManagement)
	ETextureChromaticAdaptationMethod ChromaticAdaptationMethod;

#if WITH_EDITORONLY_DATA
	/** Update the chromaticity coordinates member variables based on the color space choice (unless custom). */
	UE_API void UpdateColorSpaceChromaticities();
#endif
};

#undef UE_API

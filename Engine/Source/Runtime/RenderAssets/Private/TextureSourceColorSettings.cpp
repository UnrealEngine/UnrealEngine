// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Engine/TextureSourceColorSettings.h"

#include "ColorManagement/ColorSpace.h"

FTextureSourceColorSettings::FTextureSourceColorSettings()
	: EncodingOverride(ETextureSourceEncoding::TSE_None)
	, ColorSpace(ETextureColorSpace::TCS_None)
	, RedChromaticityCoordinate(FVector2D::ZeroVector)
	, GreenChromaticityCoordinate(FVector2D::ZeroVector)
	, BlueChromaticityCoordinate(FVector2D::ZeroVector)
	, WhiteChromaticityCoordinate(FVector2D::ZeroVector)
	, ChromaticAdaptationMethod(static_cast<ETextureChromaticAdaptationMethod>(UE::Color::DEFAULT_CHROMATIC_ADAPTATION_METHOD))
{}

#if WITH_EDITORONLY_DATA

void FTextureSourceColorSettings::UpdateColorSpaceChromaticities()
{
	if(ColorSpace != ETextureColorSpace::TCS_Custom)
	{
		UE::Color::FColorSpace ColorSpacChromaticities(static_cast<UE::Color::EColorSpace>(ColorSpace));
		ColorSpacChromaticities.GetChromaticities(RedChromaticityCoordinate, GreenChromaticityCoordinate, BlueChromaticityCoordinate, WhiteChromaticityCoordinate);
	}
}

#endif

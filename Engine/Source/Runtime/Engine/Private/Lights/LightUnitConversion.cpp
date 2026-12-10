// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Lights/LightUnitConversion.h"

#include "ColorManagement/ColorSpace.h"
#include "Engine/EngineTypes.h"
#include "Engine/Scene.h"
#include "Engine/TextureLightProfile.h"
#include "RenderUtils.h"

namespace UE::Lights
{
float ApplyIESBrightness(const float InIntensity
	, const ELightUnits InUnits
	, const UTextureLightProfile* InIESTexture
	, const bool bInUseIESBrightness
	, const float InIESBrightnessScale)
{
	float LightBrightness = InIntensity;
	if (InIESTexture)
	{
		// When using EV100 unit, do conversion back and force so that IES brigthness can be computed on linear value
		const bool bEVUnit = InUnits == ELightUnits::EV;
		if (bEVUnit)
		{
			LightBrightness = EV100ToLuminance(InIntensity);
		}

		if (bInUseIESBrightness)
		{
			LightBrightness = InIESTexture->Brightness * InIESBrightnessScale;
		}
		LightBrightness *= InIESTexture->TextureMultiplier;

		if (bEVUnit)
		{
			LightBrightness = LuminanceToEV100(LightBrightness);
		}
	}

	return LightBrightness;
}

FLinearColor ComputeColoredLightBrightness(const float InBrightness, const FLinearColor& InLightColor, const bool bInUseTemperature, const float InTemperature)
{
	// Brightness in Lumens
	FLinearColor Energy = InLightColor * InBrightness;
	if (bInUseTemperature)
	{
		Energy *= ColorTemperatureToLinear(InTemperature);
	}

	return Energy;
}

FLinearColor ColorTemperatureToLinear(const float InTemperature)
{
	return UE::Color::FColorSpace::GetWorking().MakeFromColorTemperature(InTemperature);
}

float PointLightIntensityToBrightness(const float InBrightness
	, const ELightUnits InUnits
	, const bool bInUseInverseSquaredFalloff
	, const float InSourceRadius
	, const float InSourceLength)
{
	float LightBrightness = InBrightness;

	if (bInUseInverseSquaredFalloff)
	{
		if (InUnits == ELightUnits::Candelas)
		{
			LightBrightness *= (100.f * 100.f); // Conversion from cm2 to m2
		}
		else if (InUnits == ELightUnits::Nits)
		{
			// Capsule area (sphere+cylinder)
			float AreaInCm2 = (4 * UE_PI) * InSourceRadius * (InSourceRadius + 0.5f * InSourceLength);
			LightBrightness *= AreaInCm2;
		}
		else if (InUnits == ELightUnits::Lumens)
		{
			LightBrightness *= (100.f * 100.f / 4 / UE_PI); // Conversion from cm2 to m2 and 4PI from the sphere area in the 1/r2 attenuation
		}
		else if (InUnits == ELightUnits::EV)
		{
			LightBrightness = EV100ToLuminance(LightBrightness) * (100.f * 100.f);
		}
		else
		{
			LightBrightness *= 16; // Legacy scale of 16
		}
	}
	return LightBrightness;
}

float SpotLightIntensityToBrightness(const float InBrightness
	, const ELightUnits InUnits
	, const bool bInUseInverseSquaredFalloff
	, const float InSourceRadius
	, const float InSourceLength
	, const float InCosHalfConeAngle)
{
	float LightBrightness = InBrightness;

	if (bInUseInverseSquaredFalloff)
	{
		if (InUnits == ELightUnits::Candelas)
		{
			LightBrightness *= (100.f * 100.f); // Conversion from cm2 to m2
		}
		else if (InUnits == ELightUnits::Nits)
		{
			// Capsule area (sphere+cylinder)
			float AreaInCm2 = (4 * UE_PI) * InSourceRadius * (InSourceRadius + 0.5f * InSourceLength);
			LightBrightness *= AreaInCm2;
		}
		else if (InUnits == ELightUnits::Lumens)
		{
			LightBrightness *= (100.f * 100.f / 2.f / UE_PI / (1.f - InCosHalfConeAngle)); // Conversion from cm2 to m2 and cone remapping.
		}
		else if (InUnits == ELightUnits::EV)
		{
			LightBrightness = EV100ToLuminance(LightBrightness) * (100.f * 100.f);
		}
		else
		{
			LightBrightness *= 16; // Legacy scale of 16
		}
	}
	return LightBrightness;
}

float RectLightIntensityToBrightness(const float InBrightness
	, const ELightUnits InUnits
	, const float InSourceWidth
	, const float InSourceHeight
	, const bool bInLightRequiresBrokenEVMath)
{
	float LightBrightness = InBrightness;

	if (InUnits == ELightUnits::Candelas)
	{
		LightBrightness *= (100.f * 100.f); // Conversion from m2 to cm2
	}
	else if (InUnits == ELightUnits::Nits)
	{
		const float AreaInCm2 = InSourceWidth * InSourceHeight;
		LightBrightness *= AreaInCm2;
	}
	else if (InUnits == ELightUnits::Lumens)
	{
		LightBrightness *= (100.f * 100.f / UE_PI); // Conversion from cm2 to m2 and PI from the cosine distribution
	}
	else if (InUnits == ELightUnits::EV)
	{
		if (bInLightRequiresBrokenEVMath)
		{
			// The code below is a typo, but to preserve legacy content, we need to maintain it so that old scenes
			// keep working even in cases with blueprint logic, sequencer animations, etc ... which cannot be fixed
			// trivially via serialization.
			LightBrightness *= EV100ToLuminance(LightBrightness) * (100.f * 100.f);
		}
		else
		{
			// This is the correct formula
			LightBrightness = EV100ToLuminance(LightBrightness) * (100.f * 100.f);
		}
	}
	else
	{
		LightBrightness *= 16; // Legacy scale of 16
	}

	return LightBrightness;
}

FVector2f ClampSpotConeAngles(const float InInnerConeAngle, const float InOuterConeAngle)
{
	FVector2f ConeAngles;
	ConeAngles.X = FMath::Clamp(InInnerConeAngle, 0.0f, 88.9f) * (float)UE_PI / 180.0f;
	ConeAngles.Y = FMath::Clamp(InOuterConeAngle * (float)UE_PI / 180.0f, ConeAngles.X + 0.001f, 88.9f * (float)UE_PI / 180.0f + 0.001f);
	return ConeAngles;
}

TEnumAsByte<ECastRayTracedShadow::Type> ResolveCastRaytracedShadow(const bool bInCastShadows, const TEnumAsByte<ECastRayTracedShadow::Type> InSetting)
{
	return bInCastShadows ? InSetting : TEnumAsByte<ECastRayTracedShadow::Type>(ECastRayTracedShadow::Disabled);
}
} // namespace UE::Lights

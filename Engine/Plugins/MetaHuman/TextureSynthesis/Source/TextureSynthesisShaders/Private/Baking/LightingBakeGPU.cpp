// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Baking/LightingBakeGPU.h"
#include "Baking/LightingBakeGPUPrivate.h"

namespace UE::TextureSynthesis::Baking::Private
{
// The filter's power law and the sky band colors of Painter's Baked Lighting Stylized filter. Painter does not document
// them; they were measured from Painter's own filter output and reproduce it within one 8-bit level.
constexpr double FilterGamma = 2.2;
constexpr double SkyLowerHorizonWeight = 0.016782;
constexpr double SkyUpperNearSkyShare = 0.091165;
constexpr double SkyUpperNearSkyWeight = 0.828001;
constexpr double SkyTopSkyWeight = 0.992205;
constexpr double SkyTopHorizonWeight = 0.007828;
constexpr double SunGlowPerIntensity = 0.25;

double ToFilterLinear(double Value)
{
	return FMath::Pow(FMath::Clamp(Value, 0.0, 1.0), FilterGamma);
}

double SRGBToLinear(double Value)
{
	return Value <= 0.04045 ? Value / 12.92 : FMath::Pow((Value + 0.055) / 1.055, 2.4);
}

/** Direction toward the light. Painter's Y-up world (x, y, z) is Unreal (x, z, y) for the head mesh in Unreal axes. */
FVector4f LightDirection(const FBakedLight& Light)
{
	const double Horizontal = UE_DOUBLE_TWO_PI * Light.HorizontalAngle;
	const double Vertical = UE_DOUBLE_TWO_PI * Light.VerticalAngle;
	return FVector4f(FMath::Sin(Horizontal) * FMath::Cos(Vertical), FMath::Cos(Horizontal) * FMath::Cos(Vertical), FMath::Sin(Vertical), 0.0f);
}

FVector4f LightColor(const FBakedLight& Light)
{
	FVector4f Color(0.0f);
	for (int32 Channel = 0; Channel < 3; ++Channel)
	{
		Color[Channel] = static_cast<float>(Light.Intensity * FMath::Pow(FMath::Max(static_cast<double>(Light.Color[Channel]), 0.0), FilterGamma));
	}
	return Color;
}

/** Linear radiance of the four 45-degree sky bands from the nadir up, times the sky intensity. */
void SkyBands(const FLightingBakeSettings& Settings, FVector4f OutBands[4])
{
	const double Glow = FMath::Min(1.0, SunGlowPerIntensity * Settings.Sun.Intensity);
	for (int32 Band = 0; Band < 4; ++Band)
	{
		OutBands[Band] = FVector4f(0.0f);
	}
	for (int32 Channel = 0; Channel < 3; ++Channel)
	{
		const double Sky = Settings.SkyColor[Channel];
		const double Horizon = Settings.HorizonColor[Channel];
		const double Ground = Settings.GroundColor[Channel];
		const double Sun = Settings.Sun.Color[Channel];
		// The filter mixes the sun color into every color of the two upper bands, in display values.
		const auto WithSun = [Glow, Sun](double Color)
		{
			Color = FMath::Clamp(Color, 0.0, 1.0);
			return ToFilterLinear(Color + Glow * (Sun - Color));
		};
		const double Bands[4] = {
			ToFilterLinear(Ground),
			ToFilterLinear(Ground + SkyLowerHorizonWeight * Horizon),
			SkyUpperNearSkyShare * WithSun(Sky) + (1.0 - SkyUpperNearSkyShare) * WithSun(SkyUpperNearSkyWeight * Sky + (1.0 - SkyUpperNearSkyWeight) * Horizon),
			WithSun(SkyTopSkyWeight * Sky + SkyTopHorizonWeight * Horizon),
		};
		for (int32 Band = 0; Band < 4; ++Band)
		{
			OutBands[Band][Channel] = static_cast<float>(Settings.SkyIntensity * Bands[Band]);
		}
	}
}
}

namespace UE::TextureSynthesis::Baking
{
void ComputeLightingFilterConstants(const FLightingBakeSettings& Settings, FLightingFilterConstants& OutConstants)
{
	using namespace Private;
	const FBakedLight* Lights[3] = {&Settings.Sun, &Settings.Lights[0], &Settings.Lights[1]};
	for (int32 Light = 0; Light < 3; ++Light)
	{
		OutConstants.LightDirections[Light] = LightDirection(*Lights[Light]);
		OutConstants.LightColors[Light] = LightColor(*Lights[Light]);
	}
	SkyBands(Settings, OutConstants.SkyBands);
	OutConstants.DiffuseAO = Settings.DiffuseAO;
}

double SRGBDisplayToLinear(double Value)
{
	return Private::SRGBToLinear(Value);
}
}

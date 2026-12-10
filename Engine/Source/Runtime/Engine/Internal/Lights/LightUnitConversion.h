// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/EnumAsByte.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"

#define UE_API ENGINE_API

class UTextureLightProfile;
enum class ELightUnits : uint8;
namespace ECastRayTracedShadow { enum Type : int; }

/**
 * The light component brightness, unit and colour temperature conversions over explicit values.
 * The U*LightComponent members and the paths that build a light scene proxy desc without a component both call these.
 * That keeps a component light and a component-free light with the same authored values on one conversion chain.
 * Internal: cross-module engine API that licensee modules should not depend on.
 */
namespace UE::Lights
{
	/**
	 * The IES stage of ULightComponent::ComputeLightBrightness.
	 * Without a profile the intensity passes through unchanged.
	 * With a profile the intensity is replaced by the profile brightness when bInUseIESBrightness is set, then scaled by the profile texture multiplier.
	 * EV units convert to luminance around the profile math and back, so the profile applies to a linear value.
	 * @param InIESTexture the light's IES profile, or null without one.
	 */
	UE_API float ApplyIESBrightness(float InIntensity, ELightUnits InUnits, const UTextureLightProfile* InIESTexture, bool bInUseIESBrightness, float InIESBrightnessScale);

	/**
	 * The linear colour a light scene proxy receives: ULightComponent::GetColoredLightBrightness over explicit values.
	 * Multiplies the light colour by an already unit-converted brightness, then by the colour temperature when bInUseTemperature is set.
	 */
	UE_API FLinearColor ComputeColoredLightBrightness(float InBrightness, const FLinearColor& InLightColor, bool bInUseTemperature, float InTemperature);

	/**
	 * The working colour space conversion of a correlated colour temperature in Kelvin.
	 * ULightComponent::GetColorTemperature and ComputeColoredLightBrightness share it.
	 */
	UE_API FLinearColor ColorTemperatureToLinear(float InTemperature);

	/**
	 * The unit conversion of UPointLightComponent::ComputeLightBrightness, applied to an already IES-adjusted brightness.
	 * Without inverse squared falloff the brightness passes through unchanged.
	 * Nits scale by the capsule area built from the source radius and length.
	 */
	UE_API float PointLightIntensityToBrightness(float InBrightness, ELightUnits InUnits, bool bInUseInverseSquaredFalloff, float InSourceRadius, float InSourceLength);

	/**
	 * The unit conversion of USpotLightComponent::ComputeLightBrightness, applied to an already IES-adjusted brightness.
	 * Same as the point light conversion except that lumens remap onto the cone through InCosHalfConeAngle.
	 * @param InCosHalfConeAngle the cosine of the clamped outer cone half angle, as ClampSpotConeAngles returns it.
	 */
	UE_API float SpotLightIntensityToBrightness(float InBrightness
		, ELightUnits InUnits
		, bool bInUseInverseSquaredFalloff
		, float InSourceRadius
		, float InSourceLength
		, float InCosHalfConeAngle);

	/**
	 * The unit conversion of URectLightComponent::ComputeLightBrightness, applied to an already IES-adjusted brightness.
	 * Nits scale by the source rectangle area.
	 * @param bInLightRequiresBrokenEVMath keeps the legacy EV conversion for content saved before the EV fix, false for new lights.
	 */
	UE_API float RectLightIntensityToBrightness(float InBrightness, ELightUnits InUnits, float InSourceWidth, float InSourceHeight, bool bInLightRequiresBrokenEVMath);

	/**
	 * The spot cone half angles in radians as the renderer clamps them: USpotLightComponent::GetClampedConeAngles over explicit values.
	 * X is the inner half angle clamped to [0, 88.9] degrees.
	 * Y is the outer half angle, at least a hair wider than the inner one and capped just past 88.9 degrees.
	 * @param InInnerConeAngle inner cone half angle in degrees.
	 * @param InOuterConeAngle outer cone half angle in degrees.
	 */
	UE_API FVector2f ClampSpotConeAngles(float InInnerConeAngle, float InOuterConeAngle);

	/**
	 * The ray traced shadow setting a light scene proxy receives.
	 * A light that casts no shadows casts no ray traced ones either, whatever the setting says.
	 */
	UE_API TEnumAsByte<ECastRayTracedShadow::Type> ResolveCastRaytracedShadow(bool bInCastShadows, TEnumAsByte<ECastRayTracedShadow::Type> InSetting);
}

#undef UE_API

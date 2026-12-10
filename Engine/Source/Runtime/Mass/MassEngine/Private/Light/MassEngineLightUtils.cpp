// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Light/MassEngineLightUtils.h"

#include "Engine/EngineTypes.h"
#include "Light/MassEngineLightFragments.h"
#include "Lights/LightUnitConversion.h"
#include "LocalLightSceneProxyDesc.h"
#include "PointLightSceneProxyDesc.h"
#include "RectLightSceneProxyDesc.h"
#include "SpotLightSceneProxyDesc.h"

namespace UE::MassEngine::Light
{
bool TryGetLightComponentType(const EMassLightType LightType, ELightComponentType& OutLightComponentType)
{
	switch (LightType)
	{
	case EMassLightType::Point:
		OutLightComponentType = LightType_Point;
		return true;
	case EMassLightType::Spot:
		OutLightComponentType = LightType_Spot;
		return true;
	case EMassLightType::Rect:
		OutLightComponentType = LightType_Rect;
		return true;
	default:
		return false;
	}
}

ELightComponentType ToLightComponentType(const EMassLightType LightType)
{
	ELightComponentType LightComponentType = LightType_Point;
	const bool bKnown = TryGetLightComponentType(LightType, LightComponentType);
	checkf(bKnown, TEXT("Unhandled EMassLightType %d"), static_cast<int32>(LightType));
	return LightComponentType;
}

FLinearColor ComputeLightBrightness(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment, const UTextureLightProfile* IESTexture)
{
	// The component-free forms of the ULightComponent conversions, so this path and a placed light compute the same brightness.
	const float BaseBrightness = UE::Lights::ApplyIESBrightness(RadianceFragment.Intensity, RadianceFragment.IntensityUnits
		, IESTexture, LightFragment.bUseIESBrightness, LightFragment.IESBrightnessScale);

	float LightBrightness = BaseBrightness;
	switch (LightFragment.LightType)
	{
	case EMassLightType::Point:
		LightBrightness = UE::Lights::PointLightIntensityToBrightness(BaseBrightness, RadianceFragment.IntensityUnits
			, LightFragment.bUseInverseSquaredFalloff, LightFragment.SourceRadius, LightFragment.SourceLength);
		break;
	case EMassLightType::Spot:
	{
		const float CosHalfConeAngle = FMath::Cos(UE::Lights::ClampSpotConeAngles(LightFragment.InnerConeAngle, LightFragment.OuterConeAngle).Y);
		LightBrightness = UE::Lights::SpotLightIntensityToBrightness(BaseBrightness, RadianceFragment.IntensityUnits
			, LightFragment.bUseInverseSquaredFalloff, LightFragment.SourceRadius, LightFragment.SourceLength, CosHalfConeAngle);
		break;
	}
	case EMassLightType::Rect:
		// The broken-EV path is a legacy content flag on the component and has no fragment equivalent.
		LightBrightness = UE::Lights::RectLightIntensityToBrightness(BaseBrightness, RadianceFragment.IntensityUnits
			, LightFragment.SourceWidth, LightFragment.SourceHeight, /*bInLightRequiresBrokenEVMath*/ false);
		break;
	default:
		checkf(false, TEXT("Unhandled EMassLightType %d"), static_cast<int32>(LightFragment.LightType));
		break;
	}

	return UE::Lights::ComputeColoredLightBrightness(LightBrightness, RadianceFragment.LightColor, RadianceFragment.bUseTemperature, RadianceFragment.Temperature);
}

void ApplyLightFragments(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
	, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment, FLocalLightSceneProxyDesc& InOutDesc)
{
	// Mass lights are dynamic by construction: there is no build step that could bake them.
	// Anything static-lighting related therefore stays off and no shadow depth map is initialized.
	InOutDesc.bMovable = true;
	InOutDesc.bStaticLighting = false;
	InOutDesc.bStaticShadowing = false;
	InOutDesc.bIsPrecomputedLightingValid = false;
	InOutDesc.MapBuildDataShadowMapChannel = INDEX_NONE;
	InOutDesc.PreviewShadowMapChannel = INDEX_NONE;

	// FMassLightFragment.
	InOutDesc.LightType = static_cast<uint8>(ToLightComponentType(LightFragment.LightType));
	InOutDesc.bCastDynamicShadow = LightFragment.bCastDynamicShadow;
	// ULightComponent::CastsStaticShadow reports the shadow switch regardless of mobility; the renderer ignores it for a movable light, and the descs stay identical.
	InOutDesc.bCastStaticShadow = LightFragment.bCastDynamicShadow;
	InOutDesc.bCastTranslucentShadows = LightFragment.bCastTranslucentShadows;
	InOutDesc.bCastVolumetricShadow = LightFragment.bCastVolumetricShadow;
	// Same gate as ULightComponent::TransmitsThroughSurfaces.
	InOutDesc.bTransmission = LightFragment.bTransmission && LightFragment.bCastDynamicShadow;
	InOutDesc.bAffectTranslucentLighting = LightFragment.bAffectTranslucentLighting;
	InOutDesc.bAffectReflection = LightFragment.bAffectReflection;
	InOutDesc.bAffectGlobalIllumination = LightFragment.bAffectGlobalIllumination;
	InOutDesc.bAllowMegaLights = LightFragment.bAllowMegaLights;
	InOutDesc.bUseRayTracedDistanceFieldShadows = LightFragment.bUseRayTracedDistanceFieldShadows;
	InOutDesc.CastRaytracedShadow = UE::Lights::ResolveCastRaytracedShadow(LightFragment.bCastDynamicShadow, LightFragment.CastRaytracedShadow);
	InOutDesc.bContactShadowLengthInWS = LightFragment.bContactShadowLengthInWS;
	InOutDesc.ShadowBias = LightFragment.ShadowBias;
	InOutDesc.ShadowSlopeBias = LightFragment.ShadowSlopeBias;
	InOutDesc.ShadowSharpen = LightFragment.ShadowSharpen;
	InOutDesc.ShadowResolutionScale = LightFragment.ShadowResolutionScale;
	InOutDesc.ContactShadowLength = LightFragment.ContactShadowLength;
	InOutDesc.ContactShadowCastingIntensity = LightFragment.ContactShadowCastingIntensity;
	InOutDesc.ContactShadowNonCastingIntensity = LightFragment.ContactShadowNonCastingIntensity;
	InOutDesc.LightingChannelMask = GetLightingChannelMaskForStruct(LightFragment.LightingChannels);
	InOutDesc.LightFunctionScale = LightFragment.LightFunctionScale;
	InOutDesc.LightFunctionFadeDistance = LightFragment.LightFunctionFadeDistance;
	InOutDesc.LightFunctionDisabledBrightness = LightFragment.LightFunctionDisabledBrightness;
	InOutDesc.bEnableLightShaftBloom = LightFragment.bEnableLightShaftBloom;
	InOutDesc.BloomScale = LightFragment.BloomScale;
	InOutDesc.BloomThreshold = LightFragment.BloomThreshold;
	InOutDesc.BloomMaxBrightness = LightFragment.BloomMaxBrightness;
	InOutDesc.BloomTint = LightFragment.BloomTint;
	InOutDesc.LightRenderingQuality = LightFragment.LightRenderingQuality;

	// FMassLightRadianceFragment.
	InOutDesc.Color = ComputeLightBrightness(LightFragment, RadianceFragment, AssetsFragment ? AssetsFragment->IESTexture.Get() : nullptr);
	InOutDesc.IndirectLightingScale = RadianceFragment.IndirectLightingScale;
	InOutDesc.VolumetricScatteringIntensity = FMath::Max(RadianceFragment.VolumetricScatteringIntensity, 0.0f);
	InOutDesc.SpecularScale = RadianceFragment.SpecularScale;
	InOutDesc.DiffuseScale = RadianceFragment.DiffuseScale;

	// FMassLightInfluenceFragment.
	InOutDesc.AttenuationRadius = InfluenceFragment.AttenuationRadius;
	InOutDesc.MaxDrawDistance = InfluenceFragment.MaxDrawDistance;
	InOutDesc.MaxDistanceFadeRange = InfluenceFragment.MaxDistanceFadeRange;
	InOutDesc.ShadowMaxDrawDistance = InfluenceFragment.ShadowMaxDrawDistance;

	// FMassLightAssetsFragment.
	InOutDesc.IESTexture = AssetsFragment ? AssetsFragment->IESTexture : nullptr;
	InOutDesc.LightFunctionMaterial = AssetsFragment ? AssetsFragment->LightFunctionMaterial : nullptr;
}

void ApplyLightFragments(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
	, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment, FPointLightSceneProxyDesc& InOutDesc)
{
	ApplyLightFragments(LightFragment, RadianceFragment, InfluenceFragment, AssetsFragment, static_cast<FLocalLightSceneProxyDesc&>(InOutDesc));

	InOutDesc.LightFalloffExponent = LightFragment.LightFalloffExponent;
	InOutDesc.SourceRadius = LightFragment.SourceRadius;
	InOutDesc.SoftSourceRadius = LightFragment.SoftSourceRadius;
	InOutDesc.SourceLength = LightFragment.SourceLength;
	InOutDesc.bUseInverseSquaredFalloff = LightFragment.bUseInverseSquaredFalloff;
}

void ApplyLightFragments(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
	, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment, FSpotLightSceneProxyDesc& InOutDesc)
{
	ApplyLightFragments(LightFragment, RadianceFragment, InfluenceFragment, AssetsFragment, static_cast<FPointLightSceneProxyDesc&>(InOutDesc));

	// Passed through unclamped like USpotLightComponent::BuildSceneProxyDesc does, since FSpotLightSceneProxy clamps.
	InOutDesc.InnerConeAngle = LightFragment.InnerConeAngle;
	InOutDesc.OuterConeAngle = LightFragment.OuterConeAngle;
}

void ApplyLightFragments(const FMassLightFragment& LightFragment, const FMassLightRadianceFragment& RadianceFragment
	, const FMassLightInfluenceFragment& InfluenceFragment, const FMassLightAssetsFragment* AssetsFragment, FRectLightSceneProxyDesc& InOutDesc)
{
	ApplyLightFragments(LightFragment, RadianceFragment, InfluenceFragment, AssetsFragment, static_cast<FLocalLightSceneProxyDesc&>(InOutDesc));

	InOutDesc.SourceWidth = LightFragment.SourceWidth;
	InOutDesc.SourceHeight = LightFragment.SourceHeight;
	InOutDesc.BarnDoorAngle = LightFragment.BarnDoorAngle;
	InOutDesc.BarnDoorLength = LightFragment.BarnDoorLength;
	InOutDesc.SourceTexture = AssetsFragment ? AssetsFragment->SourceTexture : nullptr;
}

} // namespace UE::MassEngine::Light

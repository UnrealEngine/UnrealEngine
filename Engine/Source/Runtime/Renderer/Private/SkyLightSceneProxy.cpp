// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SkyLightSceneProxy.h"

#include "Components/SkyLightComponent.h"
#include "HAL/IConsoleManager.h"

static float GSkylightIntensityMultiplier = 1.0f;
static FAutoConsoleVariableRef CVarSkylightIntensityMultiplier(
	TEXT("r.SkylightIntensityMultiplier"),
	GSkylightIntensityMultiplier,
	TEXT("Intensity scale on Stationary and Movable skylights.  This is useful to control overall lighting contrast in dynamically lit games with scalability levels which disable Ambient Occlusion.  For example, if medium quality disables SSAO and DFAO, reduce skylight intensity."),
	ECVF_Scalability | ECVF_RenderThreadSafe
	);

static FTexture* GetProcessedTexture(const FSkyLightCaptureResult* Result)
{
	return Result ? Result->ProcessedTexture.GetReference() : nullptr;
}

FSkyLightSceneProxy::FSkyLightSceneProxy(
	const UE::StateStream::SkyLight::FSettingsComponent& Settings, 
	const UE::StateStream::SkyLight::FColorComponent& Color,
	const UE::StateStream::SkyLight::FOcclusionComponent& Occlusion, 
	const UE::StateStream::SkyLight::FTransformComponent& Transform)
	: CaptureResult(Settings.CaptureResult)
	, BlendDestinationCaptureResult(Settings.BlendDestinationCaptureResult)
	, ColorScale(Settings.ColorScale)
	, ProcessedTexture(GetProcessedTexture(CaptureResult))
	, SkyDistanceThreshold(FMath::Max(Settings.SkyDistanceThreshold, 5.0f))
	, BlendDestinationProcessedTexture(GetProcessedTexture(BlendDestinationCaptureResult))
	, bCastShadows(Settings.bCastShadows)
	, bWantsStaticShadowing(Settings.bWantsStaticShadowing)
	, bHasStaticLighting(Settings.bHasStaticLighting)
	, bCastVolumetricShadow(Settings.bCastVolumetricShadow)
	, CastRayTracedShadow(static_cast<ECastRayTracedShadow::Type>(Settings.CastRayTracedShadow))
	, bAffectReflection(Settings.bAffectReflection)
	, bAffectGlobalIllumination(Settings.bAffectGlobalIllumination)
	, bTransmission(Settings.bTransmission)
	, OcclusionCombineMode(static_cast<EOcclusionCombineMode>(Settings.OcclusionCombineMode))
	, IndirectLightingIntensity(Color.IndirectLightingIntensity)
	, VolumetricScatteringIntensity(Color.VolumetricScatteringIntensity)
	, OcclusionMaxDistance(Settings.OcclusionMaxDistance)
	, Contrast(Occlusion.Contrast)
	, OcclusionExponent(Occlusion.OcclusionExponent)
	, MinOcclusion(Occlusion.MinOcclusion)
	, OcclusionTint(Occlusion.OcclusionTint)
	, bCloudAmbientOcclusion(Settings.bCloudAmbientOcclusion)
	, CloudAmbientOcclusionExtent(Settings.CloudAmbientOcclusionExtent)
	, CloudAmbientOcclusionStrength(Settings.CloudAmbientOcclusionStrength)
	, CloudAmbientOcclusionMapResolutionScale(Settings.CloudAmbientOcclusionMapResolutionScale)
	, CloudAmbientOcclusionApertureScale(Settings.CloudAmbientOcclusionApertureScale)
	, SamplesPerPixel(Settings.SamplesPerPixel)
	, bRealTimeCaptureEnabled(Settings.bRealTimeCaptureEnabled)
	, CapturePosition(Transform.CapturePosition)
	, CaptureCubeMapResolution(Settings.CaptureCubeMapResolution)
	, LowerHemisphereColor(Color.LowerHemisphereColor)
	, bLowerHemisphereIsSolidColor(Settings.bLowerHemisphereIsSolidColor)
	, LightColor(Color.LightColor)
	, bMovable(Settings.bMovable)
{
}

FSkyLightSceneProxy::~FSkyLightSceneProxy() = default;

void FSkyLightSceneProxy::Initialize(float InBlendFraction)
{
	static const FSkyLightCaptureResult NoCapture;
	const FSkyLightCaptureResult& Source = CaptureResult ? *CaptureResult : NoCapture;
	SpecifiedCubemapColorScale = ColorScale ? ColorScale->Value : FLinearColor::White;
	BlendFraction = FMath::Clamp(InBlendFraction, 0.0f, 1.0f);
	if (BlendFraction > 0 && BlendDestinationProcessedTexture != NULL)
	{
		const FSkyLightCaptureResult& Destination = *BlendDestinationCaptureResult;
		if (BlendFraction < 1)
		{
			IrradianceEnvironmentMap = Source.IrradianceEnvironmentMap * (1 - BlendFraction) + Destination.IrradianceEnvironmentMap * BlendFraction;
			AverageBrightness = Source.AverageBrightness * (1 - BlendFraction) + Destination.AverageBrightness * BlendFraction;
		}
		else
		{
			// Blend is full destination, treat as source to avoid blend overhead in shaders
			IrradianceEnvironmentMap = Destination.IrradianceEnvironmentMap;
			AverageBrightness = Destination.AverageBrightness;
		}
	}
	else
	{
		// Blend is full source
		IrradianceEnvironmentMap = Source.IrradianceEnvironmentMap;
		AverageBrightness = Source.AverageBrightness;
		BlendFraction = 0;
	}
}

FLinearColor FSkyLightSceneProxy::GetEffectiveLightColor() const
{
	return LightColor * GSkylightIntensityMultiplier * SpecifiedCubemapColorScale;
}

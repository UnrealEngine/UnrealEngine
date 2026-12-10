// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*=============================================================================
	SceneCore.cpp: Core scene implementation.
=============================================================================*/

#include "SceneCore.h"
#include "SceneInterface.h"
#include "PrimitiveDrawingUtils.h"
#include "Misc/ConfigCacheIni.h"
#include "DepthRendering.h"
#include "SceneHitProxyRendering.h"
#include "VelocityRendering.h"
#include "BasePassRendering.h"
#include "MobileBasePassRendering.h"
#include "RendererModule.h"
#include "ScenePrivate.h"
#include "MaterialShared.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "HAL/LowLevelMemTracker.h"

int32 GUnbuiltPreviewShadowsInGame = 1;
FAutoConsoleVariableRef CVarUnbuiltPreviewShadowsInGame(
	TEXT("r.Shadow.UnbuiltPreviewInGame"),
	GUnbuiltPreviewShadowsInGame,
	TEXT("Whether to render unbuilt preview shadows in game.  When enabled and lighting is not built, expensive preview shadows will be rendered in game.  When disabled, lighting in game and editor won't match which can appear to be a bug."),
	ECVF_Scalability | ECVF_RenderThreadSafe
	);

// Mobile deferred shades opaque in the deferred pass, but translucency is forward shaded, so cached translucency commands bake the light dependent shaders
bool MobileCachedMeshDrawCommandsDependOnForwardLights(const FStaticShaderPlatform Platform)
{
	return !IsMobileDeferredShadingEnabled(Platform)
		|| EnumHasAnyFlags(FPassProcessorManager::GetPassFlags(EShadingPath::Mobile, EMeshPass::TranslucencyStandard), EMeshPassFlags::CachedMeshCommands);
}

// Only forward opaque picks the local light permutation per primitive
bool MobileRequiresStaticMeshUpdateOnLocalLightChange(const FStaticShaderPlatform Platform)
{
	return MobileForwardEnableLocalLights(Platform) && !MobileForwardEnableParticleLights(Platform) && !IsMobileDeferredShadingEnabled(Platform);
}

/** Initialization constructor. */
FExponentialHeightFogSceneInfo::FExponentialHeightFogSceneInfo(uint64 InId, const FExponentialHeightFogDynamicState& State) :
	Id(InId),
	FogMaxOpacity(State.FogMaxOpacity),
	StartDistance(State.StartDistance),
	EndDistance(State.EndDistance),
	FogCutoffDistance(State.FogCutoffDistance),
	DirectionalInscatteringExponent(State.DirectionalInscatteringExponent),
	DirectionalInscatteringStartDistance(State.DirectionalInscatteringStartDistance),
	DirectionalInscatteringColor(State.DirectionalInscatteringLuminance)
{
	FogData[0].Height = State.Height;
	FogData[1].Height = State.Height + State.SecondFogData.FogHeightOffset;

	// Scale the densities back down to their real scale
	// Artists edit the densities scaled up so they aren't entering in minuscule floating point numbers
	FogData[0].Density = State.FogDensity / 1000.0f;	
	FogData[0].HeightFalloff = State.FogHeightFalloff / 1000.0f;
	FogData[1].Density = State.SecondFogData.FogDensity / 1000.0f;
	FogData[1].HeightFalloff = State.SecondFogData.FogHeightFalloff / 1000.0f;

	FogColor = State.InscatteringColorCubemap ? State.InscatteringTextureTint : State.FogInscatteringLuminance;
	InscatteringColorCubemap = State.InscatteringColorCubemap;
	SkyLightCaptureAffectsHeightFogRoughness = State.SkyLightCaptureAffectsHeightFogRoughness;
	SkyLightCaptureAffectsHeightFogStrength = State.SkyLightCaptureAffectsHeightFogStrength;
	InscatteringColorCubemapAngle = State.InscatteringColorCubemapAngle * (PI / 180.f);
	FullyDirectionalInscatteringColorDistance = State.FullyDirectionalInscatteringColorDistance;
	NonDirectionalInscatteringColorDistance = State.NonDirectionalInscatteringColorDistance;

	bEnableVolumetricFog = State.bEnableVolumetricFog;
	VolumetricFogScatteringDistribution = FMath::Clamp(State.VolumetricFogScatteringDistribution, -.99f, .99f);
	VolumetricFogAlbedo = FLinearColor(State.VolumetricFogAlbedo);
	VolumetricFogEmissive = State.VolumetricFogEmissive;

	// Apply a scale so artists don't have to work with tiny numbers.
	// The is only needed because emissive is by default not weighted by the height fog density distribution. 
	// When we run "HeightFog matches FVog" that is no longer needed.
	const float EmissiveUnitScale = DoesProjectSupportExpFogMatchesVolumetricFog() ? 1.0f : 1.0f / 10000.0f;
	VolumetricFogEmissive.R = FMath::Max(VolumetricFogEmissive.R * EmissiveUnitScale, 0.0f);
	VolumetricFogEmissive.G = FMath::Max(VolumetricFogEmissive.G * EmissiveUnitScale, 0.0f);
	VolumetricFogEmissive.B = FMath::Max(VolumetricFogEmissive.B * EmissiveUnitScale, 0.0f);
	VolumetricFogExtinctionScale = FMath::Max(State.VolumetricFogExtinctionScale, 0.0f);
	VolumetricFogDistance = FMath::Max(State.VolumetricFogStartDistance + State.VolumetricFogDistance, 0.0f);
	VolumetricFogStaticLightingScatteringIntensity = FMath::Max(State.VolumetricFogStaticLightingScatteringIntensity, 0.0f);
	bOverrideLightColorsWithFogInscatteringColors = State.bOverrideLightColorsWithFogInscatteringColors;
	bHoldout = State.bHoldout;
	bRenderInMainPass = State.bRenderInMainPass;
	bVisibleInReflectionCaptures = State.bVisibleInReflectionCaptures;
	bVisibleInRealTimeSkyCaptures = State.bVisibleInRealTimeSkyCaptures;
	bVisibleInReflections = State.bVisibleInReflections;

	VolumetricFogStartDistance = State.VolumetricFogStartDistance;
	VolumetricFogNearFadeInDistance = State.VolumetricFogNearFadeInDistance;

	bEnableFSSS = State.bEnableFSSS;
	FSSSSceneColorScatteringAmountScale = State.FSSSSceneColorScatteringAmountScale;
	FSSSSceneColorScatteringAmountPower = State.FSSSSceneColorScatteringAmountPower;
	FSSSSpreadScale = State.FSSSSpreadScale;
	FSSSBlurControl = State.FSSSBlurControl;

	SkyAtmosphereAmbientContributionColorScale = State.SkyAtmosphereAmbientContributionColorScale;
}

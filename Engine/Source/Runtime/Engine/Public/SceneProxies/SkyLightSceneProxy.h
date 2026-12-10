// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/EnumAsByte.h"
#include "Math/Color.h"
#include "Math/SHMath.h"
#include "Templates/RefCounting.h"

class FSkyLightCaptureResult;
class FSkyLightColorScale;
class FTexture;
class USkyLightComponent;
enum EOcclusionCombineMode : int;
namespace ECastRayTracedShadow { enum Type : int; };


////////////////////////////////////////////////////////////////////////////////////////////////////

class FSkyLightSceneProxy
{
public:

	/** Game thread: takes the component's values. The blended capture values are derived when the renderer adds the proxy. */
	ENGINE_API FSkyLightSceneProxy(const class USkyLightComponent* InLightComponent);
	ENGINE_API ~FSkyLightSceneProxy();

	const TRefCountPtr<FSkyLightCaptureResult> CaptureResult;
	const TRefCountPtr<FSkyLightCaptureResult> BlendDestinationCaptureResult;
	const TRefCountPtr<FSkyLightColorScale> ColorScale;
	FTexture* ProcessedTexture;
	float BlendFraction;
	float SkyDistanceThreshold;
	FTexture* BlendDestinationProcessedTexture;
	uint8 bCastShadows:1;
	uint8 bWantsStaticShadowing:1;
	uint8 bHasStaticLighting:1;
	uint8 bCastVolumetricShadow:1;
	TEnumAsByte<ECastRayTracedShadow::Type> CastRayTracedShadow;
	uint8 bAffectReflection:1;
	uint8 bAffectGlobalIllumination:1;
	uint8 bTransmission:1;
	TEnumAsByte<EOcclusionCombineMode> OcclusionCombineMode;
	float AverageBrightness;
	float IndirectLightingIntensity;
	float VolumetricScatteringIntensity;
	FSHVectorRGB3 IrradianceEnvironmentMap;
	float OcclusionMaxDistance;
	float Contrast;
	float OcclusionExponent;
	float MinOcclusion;
	FLinearColor OcclusionTint;
	bool bCloudAmbientOcclusion;
	float CloudAmbientOcclusionExtent;
	float CloudAmbientOcclusionStrength;
	float CloudAmbientOcclusionMapResolutionScale;
	float CloudAmbientOcclusionApertureScale;
	int32 SamplesPerPixel;
	bool bRealTimeCaptureEnabled;
	FVector CapturePosition;
	uint32 CaptureCubeMapResolution;
	FLinearColor LowerHemisphereColor;
	bool bLowerHemisphereIsSolidColor;
	FLinearColor SpecifiedCubemapColorScale;

	bool IsMovable() const { return bMovable; }

	ENGINE_API FLinearColor GetEffectiveLightColor() const;

#if WITH_EDITOR
	float SecondsToNextIncompleteCapture;
	bool bCubemapSkyLightWaitingForCubeMapTexture;
	bool bCaptureSkyLightWaitingForShaders;
	bool bCaptureSkyLightWaitingForMeshesOrTextures;
#endif

private:
	friend class FSkyLightSceneExtension;

	/** Render thread: derives the blended values from the capture results, which the capture render commands write. */
	ENGINE_API void Initialize(float InBlendFraction);

	FLinearColor LightColor;
	const uint8 bMovable : 1;
};

////////////////////////////////////////////////////////////////////////////////////////////////////

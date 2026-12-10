// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "SkyLightCaptureResult.h"
#include "StateStreamGameInterface.h"
#include "Templates/RefCounting.h"

/**
 * The sky light state stream: its entity and the components USkyLightComponent publishes on it, all written at creation.
 * FSkyLightSceneExtension builds the sky light's proxy from them, and writes a component's later changes onto it.
 */
namespace UE::StateStream::SkyLight
{
	/** A scene sky light: the renderer adds it to the scene when it consumes the entity. */
	struct FEntity
	{
		/** Registration order: the scene's sky light is the one with the highest serial. */
		uint64 Serial = 0;

		DECLARE_ENTITY_REGISTERED_NAME(SkyLightEntity);
	};

	/** Fixed for the render state: a change recreates it. */
	struct FSettingsComponent
	{
		/** Shared with the component; the capture render commands write them. */
		TRefCountPtr<FSkyLightCaptureResult> CaptureResult;
		TRefCountPtr<FSkyLightCaptureResult> BlendDestinationCaptureResult;
		TRefCountPtr<FSkyLightColorScale> ColorScale;
		float SkyDistanceThreshold = 0.0f;
		float OcclusionMaxDistance = 0.0f;
		float CloudAmbientOcclusionExtent = 0.0f;
		float CloudAmbientOcclusionStrength = 0.0f;
		float CloudAmbientOcclusionMapResolutionScale = 0.0f;
		float CloudAmbientOcclusionApertureScale = 0.0f;
		int32 SamplesPerPixel = 0;
		uint32 CaptureCubeMapResolution = 0;
		/** ECastRayTracedShadow::Type */
		uint8 CastRayTracedShadow = 0;
		/** EOcclusionCombineMode */
		uint8 OcclusionCombineMode = 0;
		bool bCastShadows = false;
		bool bWantsStaticShadowing = false;
		bool bHasStaticLighting = false;
		bool bCastVolumetricShadow = false;
		bool bAffectReflection = false;
		bool bAffectGlobalIllumination = false;
		bool bTransmission = false;
		bool bCloudAmbientOcclusion = false;
		bool bRealTimeCaptureEnabled = false;
		bool bLowerHemisphereIsSolidColor = false;
		bool bMovable = false;
	};

	struct FColorComponent
	{
		/** Pre-multiplied by the intensity. */
		FLinearColor LightColor = FLinearColor::Black;
		float IndirectLightingIntensity = 1.0f;
		float VolumetricScatteringIntensity = 1.0f;
		FLinearColor LowerHemisphereColor = FLinearColor::Black;
	};

	struct FOcclusionComponent
	{
		float Contrast = 0.0f;
		float OcclusionExponent = 1.0f;
		float MinOcclusion = 0.0f;
		FLinearColor OcclusionTint = FLinearColor::Black;
	};

	struct FTransformComponent
	{
		FVector CapturePosition = FVector::ZeroVector;
	};

	struct FBlendComponent
	{
		/** 0 renders the source capture only, 1 the blend destination only. */
		float BlendFraction = 0.0f;
	};

#if WITH_EDITOR
	/** What the editor reports about an incomplete capture. */
	struct FEditorStatusComponent
	{
		float SecondsToNextIncompleteCapture = 0.0f;
		bool bCubemapSkyLightWaitingForCubeMapTexture = false;
		bool bCaptureSkyLightWaitingForShaders = false;
		bool bCaptureSkyLightWaitingForMeshesOrTextures = false;
	};
#endif // WITH_EDITOR
}

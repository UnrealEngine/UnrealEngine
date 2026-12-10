// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Color.h"
#include "Math/Vector.h"
#include "StateStreamGameInterface.h"

class FSkyLightSceneProxy;

/**
 * The sky light state stream: its entity and the components USkyLightComponent publishes on it.
 * Each component carries what FSkyLightSceneExtension writes onto the sky light's proxy when the component changes.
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

	/** The proxy the component built; the scene owns it once the renderer consumes the entity. */
	struct FProxyComponent
	{
		FSkyLightSceneProxy* SceneProxy = nullptr;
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

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "LightSceneProxyDesc.h"

struct FLocalLightSceneProxyDesc : public FLightSceneProxyDesc
{
	typedef FLightSceneProxyDesc Super;

	FLocalLightSceneProxyDesc() = default;
	virtual ~FLocalLightSceneProxyDesc() = default;
	ENGINE_API virtual void Serialize(FArchive& Ar) override;

	/** World distance to where the light stops rendering (lighting & shadows). 0.0 or less means no max draw distance. */
	float MaxDrawDistance = 0.0f;

	/** Fade the light out as it approaches MaxDrawDistance. */
	float MaxDistanceFadeRange = 0.0f;

	/** World distance beyond which the light stops casting shadows. 0.0 or less means no limit. */
	float ShadowMaxDrawDistance = 0.0f;

	/** Blend Factor used to blend between Intensity and Intensity/Exposure. */
	float InverseExposureBlend = 0.0f;

	/** Bounds the light's visible influence. */
	float AttenuationRadius = 0.0f;

	/** Clip box in light local space, as a fraction of the attenuation radius. -1 to 1 keeps the whole volume. */
	FVector3f ClipMin = FVector3f(-1.0f, -1.0f, -1.0f);
	FVector3f ClipMax = FVector3f(1.0f, 1.0f, 1.0f);
};
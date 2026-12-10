// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AmbientLightingVolumeCaptureId.h"
#include "Math/Color.h"
#include "Rendering/AmbientLightingVolumeState.h"
#include "SceneProxies/ReflectionCaptureProxy.h"
#include "Templates/RefCounting.h"

/** Represents a UAmbientLightingVolumeComponent to the rendering thread, built by the renderer from its ambient lighting volume entity. */
class FAmbientLightingVolumeSceneProxy : public FReflectionCaptureProxyBase
{
public:
	FAmbientLightingVolumeSceneProxy(
		const FAmbientLightingVolumeBuildSettings& InSettings,
		const FAmbientLightingVolumeRenderData& InData,
		const FMatrix& InTransform,
		FAmbientLightingVolumeCaptureId InId,
		TRefCountPtr<FAmbientLightingVolumeViewFeedback> InViewFeedback);
	~FAmbientLightingVolumeSceneProxy();

	/**
	 * Applies an updated transform, deriving InfluenceRadius from the provided transform and current volume shape.
	 * If the volume shape is updated via ApplyRenderData, this must be called afterwards to rederive InfluenceRadius.
	 */
	void SetTransform(const FMatrix& InTransform) override;

	/**
	 * Applies a render data snapshot, deriving the reflection-capture Shape from the new volume shape.
	 * If the shape changes, SetTransform must run afterwards to rederive InfluenceRadius.
	 */
	void ApplyRenderData(const FAmbientLightingVolumeRenderData& InData);

public:
	FAmbientLightingVolumeCaptureId Id;

	FTransform VolumeTransform;
	EAmbientLightingVolumeShape VolumeShape;

	/* Skylight tint info */
	bool bTintEnabled;
	FLinearColor DiffuseTint;
	FLinearColor SpecularTint;
	uint8 BlendMode;
	int8 VolumeSortPriority;

	/** Distance culling data. */
	float CullDistance;
	float CullDistanceFadeRange;

	/** Scene capture info */
	bool bSceneCaptureContributesSpecular;
	bool bSceneCaptureContributesDiffuse;

	TRefCountPtr<FAmbientLightingVolumeViewFeedback> ViewFeedback;
};

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Math/Color.h"
#include "SceneProxies/ReflectionCaptureProxy.h"

class UAmbientLightingVolumeComponent;

enum class EAmbientLightingVolumeShape : uint8
{
	Box = 0,			
	Sphere = 1,
};

/** Represents a UAmbientLightingVolumeComponent to the rendering thread, created game side from the component. */
class FAmbientLightingVolumeSceneProxy : public FReflectionCaptureProxyBase
{
public:
	// Initialization constructor.
	ENGINE_API FAmbientLightingVolumeSceneProxy(UAmbientLightingVolumeComponent* InComponent);
	ENGINE_API ~FAmbientLightingVolumeSceneProxy();

	ENGINE_API void SetTransform(const FMatrix& InTransform) override;

public:
	class UAmbientLightingVolumeComponent* ComponentGT;

	FTransform VolumeTransform;

	EAmbientLightingVolumeShape VolumeShape;
	FLinearColor Tint;
	float SoftTransitionDistance;

	uint8 VolumeSortPriority;

	/** Which of this volume's features are active.  A single proxy may service tint, runtime capture, or both. */
	bool bTintEnabled;
	bool bRuntimeCaptureEnabled;
	bool bRuntimeCaptureContributesDiffuse;
};

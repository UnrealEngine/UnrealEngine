// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Color.h"
#include "Math/Transform.h"
#include "StateStream/LocalFogVolumeStateStream.h"

/** The renderer's local fog volume, built from its entity's components. */
class FLocalFogVolumeSceneProxy
{
public:
	FLocalFogVolumeSceneProxy(const UE::StateStream::LocalFogVolume::FParametersComponent& InParameters, const FTransform& InTransform);

	void SetParameters(const UE::StateStream::LocalFogVolume::FParametersComponent& InParameters);
	void SetTransform(const FTransform& InTransform);

	/** Scaled uniformly by FogUniformScale. */
	FTransform FogTransform;

	float RadialFogExtinction = 0.0f;
	float HeightFogExtinction = 0.0f;
	float HeightFogFalloff = 0.0f;
	float HeightFogOffset = 0.0f;
	float FogUniformScale = 1.0f;

	/** 127 minus ULocalFogVolumeComponent::FogSortPriority, in the sort key's order. */
	uint8 FogSortPriority = 127;
	float FogStartDistance = 0.0f;

	float FogPhaseG = 0.0f;
	FLinearColor FogAlbedo = FLinearColor::White;
	FLinearColor FogEmissive = FLinearColor::Black;
};

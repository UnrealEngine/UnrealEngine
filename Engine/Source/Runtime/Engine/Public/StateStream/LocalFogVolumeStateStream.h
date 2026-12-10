// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Color.h"
#include "Math/Transform.h"
#include "StateStreamGameInterface.h"

/** The local fog volume state stream: its entity and the components ULocalFogVolumeComponent publishes on it. */
namespace UE::StateStream::LocalFogVolume
{
	/** A scene local fog volume: the renderer adds it to the scene when it consumes the entity. */
	struct FEntity
	{
		DECLARE_ENTITY_REGISTERED_NAME(LocalFogVolumeEntity);
	};

	/** ULocalFogVolumeComponent's settings. */
	struct FParametersComponent
	{
		float RadialFogExtinction = 0.0f;
		float HeightFogExtinction = 0.0f;
		float HeightFogFalloff = 0.0f;
		float HeightFogOffset = 0.0f;
		float FogPhaseG = 0.0f;
		float FogStartDistance = 0.0f;
		FLinearColor FogAlbedo = FLinearColor::White;
		FLinearColor FogEmissive = FLinearColor::Black;
		/** ULocalFogVolumeComponent::FogSortPriority, in [-127, 127]. */
		int32 FogSortPriority = 0;

		DECLARE_COMPONENT_INTERPOLATED_MEMBERS(RadialFogExtinction, HeightFogExtinction, HeightFogFalloff, HeightFogOffset, FogPhaseG, FogStartDistance, FogAlbedo, FogEmissive);
	};

	struct FTransformComponent
	{
		FTransform Transform;

		DECLARE_COMPONENT_INTERPOLATED_MEMBERS(Transform);
	};
}

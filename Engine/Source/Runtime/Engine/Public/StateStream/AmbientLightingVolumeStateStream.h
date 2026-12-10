// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Transform.h"
#include "Rendering/AmbientLightingVolumeState.h"
#include "StateStreamGameInterface.h"
#include "Templates/RefCounting.h"

/** The ambient lighting volume state stream: its entity and the components UAmbientLightingVolumeComponent publishes on it. */
namespace UE::StateStream::AmbientLightingVolume
{
	/** A scene ambient lighting volume: the renderer builds its proxy when it consumes the entity. */
	struct FEntity
	{
		/** Keys the volume's capture state on the render thread. Never reused, never 0. */
		uint64 Serial = 0;

		DECLARE_ENTITY_REGISTERED_NAME(AmbientLightingVolumeEntity);
	};

	/** Fixed for the render state: a change recreates it. */
	struct FBuildComponent
	{
		FAmbientLightingVolumeBuildSettings Settings;
		TRefCountPtr<FAmbientLightingVolumeViewFeedback> ViewFeedback;
	};

	/** Snaps: an interpolated transform would rebuild the capture uniform buffer each render frame. */
	struct FTransformComponent
	{
		FTransform Transform;
	};

	struct FDataComponent
	{
		FAmbientLightingVolumeRenderData Data;

		DECLARE_COMPONENT_INTERPOLATED_MEMBERS(Data.DiffuseTint, Data.SpecularTint);
	};
}

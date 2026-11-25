// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Math/Transform.h"
#include "StateStreamGameInterface.h"

class FLocalFogVolumeSceneProxy;

/** The local fog volume state stream: its entity and the components ULocalFogVolumeComponent publishes on it. */
namespace UE::StateStream::LocalFogVolume
{
	/** A scene local fog volume: the renderer adds it to the scene when it consumes the entity. */
	struct FEntity
	{
		DECLARE_ENTITY_REGISTERED_NAME(LocalFogVolumeEntity);
	};

	/** The proxy the component built; the scene owns it once the renderer consumes the entity. */
	struct FProxyComponent
	{
		FLocalFogVolumeSceneProxy* SceneProxy = nullptr;
	};

	struct FTransformComponent
	{
		FTransform Transform;
	};
}

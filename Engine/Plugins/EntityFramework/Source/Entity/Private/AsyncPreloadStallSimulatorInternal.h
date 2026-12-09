// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AsyncPreloadStallSimulator.h"

#if WITH_REPLICATION_COMPONENT_ASYNC_STALL_DEBUG

#include "Assets/AssetTypes.h"
#include "Containers/ArrayView.h"
#include "Misc/NotNull.h"
#include "Templates/Function.h"

namespace verse
{
	class component;
	class entity;
}

namespace UE::SceneGraphUtil::Private
{

/** True when the ForceStall cvar is set and the entity is registered to stall. */
bool ShouldStallPreload(const verse::entity* Entity);

/** True when the ForceStall cvar is set and the entity, or any of the batch's component classes, is registered to stall. */
bool ShouldStallPreload(const verse::entity* Entity, TArrayView<const TNotNull<verse::component*>> BatchComponents);

/**
 * Run a preload request with its completion held by FAsyncPreloadStallSimulator.
 * StartPreload receives the held completion delegate to start the real async load with, and returns whether a load was started;
 * when it wasn't, a success is parked so releasing the request still fires FinishedLoadingCallback.
 */
void RunStalledPreload(verse::entity* Entity, TArrayView<const TNotNull<verse::component*>> BatchComponents, const verse::Assets::FPreloadAssetsAsyncDelegate& FinishedLoadingCallback, TFunctionRef<bool(const verse::Assets::FPreloadAssetsAsyncDelegate&)> StartPreload);

} // end namespace UE::SceneGraphUtil::Private

#endif // WITH_REPLICATION_COMPONENT_ASYNC_STALL_DEBUG

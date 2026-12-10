// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

class UMaterialInstance;

namespace UE::MaterialInstance::Private
{

/** Queues the game-thread completion (InitResources plus the dependent flush) of a proxy made off the game thread for the next drain. */
void QueueDeferredRenderProxyInitialization(UMaterialInstance& Instance);

/** Queues only the dependent flush of an instance whose proxy was already wired off the game thread. */
void QueueDeferredFallbackDependentFlush(UMaterialInstance& Instance);

} // namespace UE::MaterialInstance::Private

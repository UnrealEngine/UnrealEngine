// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"

class UActorComponent;

namespace UE::Engine
{
	DECLARE_MULTICAST_DELEGATE_OneParam(FGameThreadComponentDestructionStarted, UActorComponent&);

	/**
	 * Game-thread notification after OnComponentDestroyed clears a component's creation state. BeginDestroy also
	 * notifies when it has no OnComponentDestroyed call to make, including never-created components.
	 * This is not a completed-destruction event and may repeat during later GC.
	 * The supplied object still has its identity, but weak Get() may already fail; do not require a valid weak lookup.
	 * Destruction on other threads is outside this event's scope. Subscription and removal are game-thread-only.
	 */
	ENGINE_API FGameThreadComponentDestructionStarted& OnGameThreadComponentDestructionStarted();
}


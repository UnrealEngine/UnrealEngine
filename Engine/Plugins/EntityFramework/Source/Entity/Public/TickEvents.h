// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "SceneGraph.tick_events.gen.h"

#include "Engine/EngineBaseTypes.h"

// Forward declarations
class UWorld;
class UWorldExecutionSubsystem;

namespace verse {

class execution_listenable;

class tick_events : public UObject
{
	TICK_EVENTS_DEF();

public:
	// World's tick events, null without an execution subsystem or outside the window between its Initialize and Deinitialize
	ENTITY_API static tick_events* FindForWorld(const UWorld* World);

	void Init(TNotNull<const UWorldExecutionSubsystem*> ForWorld) const;
	ENTITY_API void DeInit();

	// The phase listenable keyed by Group, null for a group with no phase
	ENTITY_API execution_listenable* GetPhaseListenable(ETickingGroup Group) const;

	// Verse API
	TVal<TNonNullPtr<execution_listenable>> PrePhysics{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<execution_listenable>> StartPhysics{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<execution_listenable>> DuringPhysics{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<execution_listenable>> EndPhysics{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<execution_listenable>> PostPhysics{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<execution_listenable>> EndFrame{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
};

}

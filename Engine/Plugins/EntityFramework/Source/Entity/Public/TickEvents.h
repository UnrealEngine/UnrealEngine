// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SceneGraph.tick_events.gen.h"

// Forward declarations
class UWorldExecutionSubsystem;

namespace verse {

class execution_listenable;

class tick_events : public UObject
{
	TICK_EVENTS_DEF();

public:
	void Init(TNotNull<const UWorldExecutionSubsystem*> ForWorld) const;
	void DeInit();

	// Verse API
	TVal<TNonNullPtr<execution_listenable>> PrePhysics{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<execution_listenable>> StartPhysics{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<execution_listenable>> DuringPhysics{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<execution_listenable>> EndPhysics{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<execution_listenable>> PostPhysics{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	TVal<TNonNullPtr<execution_listenable>> EndFrame{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
};

}

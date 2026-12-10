// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Math/Box.h"
#include "Math/Vector.h"

class UWorld;

#if WITH_GAMEPLAY_DEBUGGER

namespace UE::Mass::Debug
{
	/** Agent source for the AdaptiveNavigation gameplay debugger category: appends the location of every entity with a transform inside
	 *  WorldBounds, except entities whose actor is a pawn, which the category draws itself. Game thread; World is non-null. */
	void GatherMassEntityLocations(const UWorld* World, const FBox& WorldBounds, TArray<FVector>& OutLocations);
}

#endif // WITH_GAMEPLAY_DEBUGGER

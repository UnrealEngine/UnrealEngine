// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NavigationSystem.h"
#include "NavigationPathfindingTestNavigationSystem.generated.h"

/** Isolates asynchronous pathfinding fixture progress from other worlds. */
UCLASS(Transient)
class UNavigationPathfindingTestNavigationSystem : public UNavigationSystemV1
{
	GENERATED_BODY()

public:
	void WaitForAsyncQueriesForTests()
	{
		PostponeAsyncQueries();
	}
};

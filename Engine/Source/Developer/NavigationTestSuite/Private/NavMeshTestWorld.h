// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "NavigationSystem.h"
#include "NavMesh/RecastNavMesh.h"

namespace UE::Navigation::NavMeshTestUtils
{

// Creates a blank editor world with floor geometry, obstacles, and a built navmesh.
// Config changes are reverted when the struct goes out of scope.
struct FNavMeshTestEnvironment
{
	UWorld* World = nullptr;
	UNavigationSystemV1* NavSys = nullptr;
	ARecastNavMesh* NavMesh = nullptr;
	FVector NavMeshOrigin = FVector::ZeroVector;
	FVector FloorHalfExtent = FVector(2000.f, 2000.f, 10.f);

	struct FSavedConfigEntry
	{
		FString Section;
		FString Key;
		FString OldValue;
		bool bExisted;
	};
	TArray<FSavedConfigEntry> SavedConfigValues;

	/** Optional callback spawning test specific actors after the default test geometry and before the navmesh is built. */
	TFunction<bool(FNavMeshTestEnvironment&, FAutomationTestBase&)> OnPreBuild;

	~FNavMeshTestEnvironment();

	void SaveAndSetConfig(const FString& Section, const FString& Key, const FString& NewValue);
	bool SpawnTestGeometry(FAutomationTestBase& Test);
	bool Setup(FAutomationTestBase& Test);
	bool IsPointOnNavMesh(const FVector& Point) const;

	/** Advances the frame counter and ticks NavSys once; deferred nav data registration and pending bounds updates run on that tick. */
	void TickNavigationSystem();

	/** Puts NavSys in invoker mode after the full build, the way UNavigationSystemV1 applies it to a registered navmesh,
	 *  so tiles exist to activate. */
	void EnableInvokerMode();

	/** Ticks NavSys once after moving world time past ActiveTilesUpdateInterval, so UpdateInvokers passes its interval gate. */
	void TickPastActiveTilesUpdateInterval();
};

} // namespace UE::Navigation::NavMeshTestUtils

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

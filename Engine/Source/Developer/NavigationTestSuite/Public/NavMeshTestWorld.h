// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "AI/Navigation/NavigationDirtyArea.h"
#include "NavigationSystem.h"
#include "NavMesh/RecastNavMesh.h"

class ANavMeshBoundsVolume;

namespace UE::Navigation::NavMeshTestUtils
{

// Creates a blank editor world with floor geometry, obstacles, and a built navmesh.
// Config changes are reverted when the struct goes out of scope.
// FloorHalfExtent sizes the default floor and bounds volume, and Setup probes for a walkable point at the origin, just above FloorHalfExtent.Z.
struct FNavMeshTestEnvironment
{
	// Owned by the editor: Setup's CreateNewMap makes World the current editor map, which the editor's world context
	// references, and NavSys and NavMesh live in it. Valid from a successful Setup until the next map load; the
	// destructor restores config only.
	UWorld* World = nullptr;
	UNavigationSystemV1* NavSys = nullptr;
	ARecastNavMesh* NavMesh = nullptr;
	FVector NavMeshOrigin = FVector::ZeroVector;
	FVector FloorHalfExtent = FVector(2000.f, 2000.f, 10.f);

	/** Optional callback that Setup runs after the three Spawn hooks and before the tick that spawns the navmesh, so NavMesh is still null;
	 *  return false to fail Setup. */
	TFunction<bool(FNavMeshTestEnvironment&, FAutomationTestBase&)> OnPreBuild;

	NAVIGATIONTESTSUITE_API virtual ~FNavMeshTestEnvironment();

	NAVIGATIONTESTSUITE_API bool Setup(FAutomationTestBase& Test);
	NAVIGATIONTESTSUITE_API bool IsPointOnNavMesh(const FVector& Point) const;

	/** Advances the frame counter and ticks NavSys once; deferred nav data registration and pending bounds updates run on that tick. */
	NAVIGATIONTESTSUITE_API void TickNavigationSystem();

	/** Puts NavSys in invoker mode after the full build, the way UNavigationSystemV1 applies it to a registered navmesh,
	 *  so tiles exist to activate. */
	NAVIGATIONTESTSUITE_API void EnableInvokerMode();

	/** Ticks NavSys once after moving world time past ActiveTilesUpdateInterval, so UpdateInvokers passes its interval gate. */
	NAVIGATIONTESTSUITE_API void TickPastActiveTilesUpdateInterval();

	/** Spawns a navigation bounds volume, a box of SizeUU centered on Center, in World. Returns null after reporting an error on Test. */
	NAVIGATIONTESTSUITE_API ANavMeshBoundsVolume* SpawnBoundsVolume(FAutomationTestBase& Test, const FVector& Center, const FVector& SizeUU);

	/** Spawns an actor at Location in World and registers it as a navigation invoker with the two radii. Returns null after reporting an
	 *  error on Test. The caller unregisters the invoker. */
	NAVIGATIONTESTSUITE_API AActor* SpawnActorInvoker(FAutomationTestBase& Test, const FVector& Location, float GenerationRadiusUU
		, float RemovalRadiusUU);

	/** Reads the current value of each config key this environment set, in the order they were set.
	 *  A key with several values reads as its values joined by newlines. */
	NAVIGATIONTESTSUITE_API TArray<FString> ReadSetConfigValues() const;

protected:
	NAVIGATIONTESTSUITE_API void SaveAndSetConfig(const FString& Section, const FString& Key, const FString& NewValue);

	// Setup calls the three Spawn hooks in this order with World and NavSys valid and NavMesh still null, and stops at the first one that
	// returns false.
	// An override replaces the default geometry and reports its own failure with Test.AddError before returning false.

	/** Spawns the generation volume: a box of twice FloorHalfExtent in X and Y, 400 tall, at the origin. */
	NAVIGATIONTESTSUITE_API virtual bool SpawnNavMeshBounds(FAutomationTestBase& Test);
	/** Spawns a flat floor of FloorHalfExtent at the origin. */
	NAVIGATIONTESTSUITE_API virtual bool SpawnFloor(FAutomationTestBase& Test);
	/** Spawns five boxes and five capsules at fixed positions near the origin; FloorHalfExtent does not move or scale them. */
	NAVIGATIONTESTSUITE_API virtual bool SpawnObstacles(FAutomationTestBase& Test);

	/** Runs after the first tick has registered NavMesh and before Build, which recreates the generator that reads the instance's generation
	 *  properties. An override sets them on NavMesh itself; a GConfig write during a test reaches neither the class default object nor it. */
	virtual void SetNavMeshGenerationProperties()
	{
	}

private:
	struct FSavedConfigEntry
	{
		FString Section;
		FString Key;
		FString OldValue;
		bool bExisted;
	};

	bool SpawnTestGeometry(FAutomationTestBase& Test);

	TArray<FSavedConfigEntry> SavedConfigValues;
};

namespace Private
{
	// The parts of the shared environment that FSharedNavMeshTestEnvironmentScope compares at the end of a test.
	struct FSharedNavMeshTestSnapshot
	{
		int32 ActorCount = 0;
		// Detour changes a tile's salt each time the tile is removed or replaced; 0 marks an empty tile slot.
		TArray<uint32> TileSalts;
		// Catches polygon and vertex edits, which Detour applies in place without a new salt.
		TArray<uint32> TileGeometryCrcs;
		TArray<FNavigationDirtyArea> DirtyAreas;
		bool bIsBuildInProgress = false;
		TArray<FString> ConfigValues;
	};
} // namespace Private

// Gives a read-only NavMesh test the environment shared by the suite, for the lifetime of the scope.
// Building a world costs seconds, so it is built on first use and rebuilt only when the editor world, the
// navigation system, or the navmesh it holds changed since. Tests using it must not change the world, the
// navmesh, or the navigation config; such a test sets up its own FNavMeshTestEnvironment instead.
// When the scope ends, it reports an error on the test if the world's actor count, the navmesh tiles, the
// queued dirty areas or navmesh build, or the config values set by Setup changed, and drops the environment
// so the next test builds a new one. Changes that leave all of these the same, such as query filter edits,
// are not detected.
// The config values set by Setup stay set until a test outside System.Navigation.NavMesh starts or the
// automation session ends.
class FSharedNavMeshTestEnvironmentScope
{
public:
	explicit FSharedNavMeshTestEnvironmentScope(FAutomationTestBase& InTest);
	~FSharedNavMeshTestEnvironmentScope();

	FSharedNavMeshTestEnvironmentScope(const FSharedNavMeshTestEnvironmentScope&) = delete;
	FSharedNavMeshTestEnvironmentScope& operator=(const FSharedNavMeshTestEnvironmentScope&) = delete;

	// Null after the environment failed to build; the error is already reported on the test.
	const FNavMeshTestEnvironment* Get() const
	{
		return Environment;
	}

private:
	FAutomationTestBase& Test;
	const FNavMeshTestEnvironment* Environment = nullptr;
	Private::FSharedNavMeshTestSnapshot SnapshotAtStart;
};

// Destroys the shared environment and restores the config values it set.
void ResetSharedNavMeshTestEnvironment();

} // namespace UE::Navigation::NavMeshTestUtils

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "AI/NavDataGenerator.h"
#include "AI/Navigation/NavigationDirtyArea.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CString.h"
#include "Misc/CoreMiscDefines.h"
#include "NavMesh/NavMeshBoundsVolume.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavMesh/RecastNavMeshGenerator.h"
#include "NavMeshTestWorld.h"
#include "NavigationSystem.h"

namespace UE::Navigation::MaxDirtyTilesPerMarkingTest
{
	using UE::Navigation::NavMeshTestUtils::FNavMeshTestEnvironment;

	/** Holds the ai.nav.MaxDirtyTilesPerMarking the tests set, so that a bounds volume of a few hundred tiles is over the limit. */
	constexpr int32 SmallMaxDirtyTilesPerMarking = 256;

	/** Hold the tile counts of a spawned bounds volume, over and under SmallMaxDirtyTilesPerMarking. */
	constexpr int64 NumTilesOverLimit = 4 * SmallMaxDirtyTilesPerMarking;
	constexpr int64 NumTilesUnderLimit = SmallMaxDirtyTilesPerMarking / 4;

	/** Hold the parts of the two errors of MarkDirtyTiles that the tests expect: an area skipped whole, and tiles dropped past the limit. */
	const TCHAR* const SkippedAreaError = TEXT("more than one marking collects");
	const TCHAR* const DroppedTilesError = TEXT("dropped the tiles past it");

	/** Returns the console variable ai.nav.MaxDirtyTilesPerMarking, or null when the generator did not register it. */
	IConsoleVariable* FindMaxDirtyTilesPerMarkingVariable()
	{
		return IConsoleManager::Get().FindConsoleVariable(TEXT("ai.nav.MaxDirtyTilesPerMarking"));
	}

	/** Names the two values the tests give ai.nav.MaxDirtyTilesPerMarking. */
	enum class EMaxDirtyTilesPerMarking : uint8
	{
		/** Sets the value the generator registered the variable with. */
		Default,
		/** Sets SmallMaxDirtyTilesPerMarking. */
		Small
	};

	/** Gives ai.nav.MaxDirtyTilesPerMarking one of the two values for its lifetime, then restores the previous value: the variable is global,
	 *  so a value left behind would reach the tests that run next. Both writes replace the value in place, with its priority and its tag. */
	struct FScopedMaxDirtyTilesPerMarking
	{
		FScopedMaxDirtyTilesPerMarking(FAutomationTestBase& Test, const EMaxDirtyTilesPerMarking NewValue)
			: Variable(FindMaxDirtyTilesPerMarkingVariable())
		{
			if (Test.TestNotNull(TEXT("ai.nav.MaxDirtyTilesPerMarking is registered"), Variable))
			{
				PreviousMaxDirtyTiles = Variable->GetInt();
				const int32 MaxDirtyTiles = NewValue == EMaxDirtyTilesPerMarking::Small ? SmallMaxDirtyTilesPerMarking
					: FCString::Atoi(*Variable->GetDefaultValue());

				// A write of the value the variable already has would only add a line to the log.
				if (MaxDirtyTiles != PreviousMaxDirtyTiles)
				{
					Variable->ReplaceCurrentPriorityAndTag(MaxDirtyTiles);
					bHasChangedValue = true;
				}
			}
		}

		~FScopedMaxDirtyTilesPerMarking()
		{
			if (bHasChangedValue)
			{
				Variable->ReplaceCurrentPriorityAndTag(PreviousMaxDirtyTiles);
			}
		}

		UE_NONCOPYABLE(FScopedMaxDirtyTilesPerMarking);

	private:
		IConsoleVariable* Variable = nullptr;
		int32 PreviousMaxDirtyTiles = 0;
		bool bHasChangedValue = false;
	};

	/** Turns the automatic navigation update of the editor on for its lifetime, then restores the state the process had: with this user
	 *  preference off, the navigation system discards the dirty areas a tick would mark. Reports an error on Test when the update stays off. */
	struct FScopedNavigationAutoUpdateEnabled
	{
		FScopedNavigationAutoUpdateEnabled(FAutomationTestBase& Test, UNavigationSystemV1* InNavigationSystem)
			: NavigationSystem(InNavigationSystem)
			, bWasEnabledForProcess(InNavigationSystem->UNavigationSystemV1::GetIsAutoUpdateEnabled())
		{
			UNavigationSystemV1::SetNavigationAutoUpdateEnabled(true, NavigationSystem);

			// A navigation system class can override GetIsAutoUpdateEnabled, so the setter does not always turn the update on.
			Test.TestTrue(TEXT("The automatic navigation update is on"), NavigationSystem->GetIsAutoUpdateEnabled());
		}

		~FScopedNavigationAutoUpdateEnabled()
		{
			UNavigationSystemV1::SetNavigationAutoUpdateEnabled(bWasEnabledForProcess, NavigationSystem);
		}

		UE_NONCOPYABLE(FScopedNavigationAutoUpdateEnabled);

	private:
		/** Belongs to the test world, which outlives the scope: a test makes the scope after Setup and makes no new map. */
		UNavigationSystemV1* NavigationSystem = nullptr;

		/** Holds the state the setter writes for the whole process. The call qualified with the base class reads it past any override. */
		bool bWasEnabledForProcess = false;
	};

	/** Destroys every navigation bounds volume in the world, so the volumes spawned next are the only navigation bounds. The navigation
	 *  system still marks the box of each destroyed volume dirty on its next tick. */
	void DestroyAllBoundsVolumes(FNavMeshTestEnvironment& Environment)
	{
		for (TActorIterator<ANavMeshBoundsVolume> It(Environment.World); It; ++It)
		{
			It->Destroy();
		}
	}

	/** Gives every recast navmesh of the world a fixed tile pool of TilePoolSize, or of its tile hard limit when that is lower. A project can
	 *  add navmeshes to the test world, and the generator of one with a pool sized from the bounds logs an error for an oversized volume.
	 *  A pool over the hard limit of a navmesh logs the same error. */
	void FixTilePoolSizeOfAllNavMeshes(FNavMeshTestEnvironment& Environment, const int32 TilePoolSize)
	{
		for (TActorIterator<ARecastNavMesh> It(Environment.World); It; ++It)
		{
			It->bFixedTilePoolSize = true;
			It->TilePoolSize = FMath::Min(TilePoolSize, It->GetTileNumberHardLimit());
		}
	}

	/** Spawns a square navigation bounds volume centered on Location that covers at least NumTiles tiles, whatever the tile size. */
	ANavMeshBoundsVolume* SpawnBoundsVolumeCoveringTiles(FNavMeshTestEnvironment& Environment, FAutomationTestBase& Test, const int64 NumTiles
		, const FVector& Location = FVector::ZeroVector)
	{
		constexpr double BoundsHeightUU = 400.;
		const double BoundsSideUU = FMath::Sqrt(static_cast<double>(NumTiles)) * Environment.NavMesh->GetTileSizeUU();
		return Environment.SpawnBoundsVolume(Test, Location, FVector(BoundsSideUU, BoundsSideUU, BoundsHeightUU));
	}

	/** Replaces the default bounds with one volume at the origin that covers NumTiles tiles, then runs a full build with the small limit set.
	 *  The build must log ExpectedBuildError when one is given. Returns false when the volume could not be spawned. */
	bool BuildSingleVolumeWithSmallLimit(FNavMeshTestEnvironment& Environment, FAutomationTestBase& Test, const int64 NumTiles
		, const TCHAR* ExpectedBuildError = nullptr)
	{
		DestroyAllBoundsVolumes(Environment);
		if (!SpawnBoundsVolumeCoveringTiles(Environment, Test, NumTiles))
		{
			return false;
		}

		// The tick registers the bounds change under the default limit, because the box of the destroyed default volume holds more tiles
		// than the small limit when the tiles are small. The full build is then the only marking the small limit applies to.
		Environment.TickNavigationSystem();

		// The error is expected from here on, so the same error logged by the tick above fails the test.
		if (ExpectedBuildError)
		{
			Test.AddExpectedMessagePlain(ExpectedBuildError, ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 0);
		}

		const FScopedMaxDirtyTilesPerMarking ScopedSmallLimit(Test, EMaxDirtyTilesPerMarking::Small);
		Environment.NavSys->Build();
		return true;
	}
} // namespace UE::Navigation::MaxDirtyTilesPerMarkingTest

/** A navigation bounds volume that covers more tiles than ai.nav.MaxDirtyTilesPerMarking is skipped with an error and builds nothing. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshMaxDirtyTilesPerMarking_SkipsAreaOverLimit
	, "System.Navigation.NavMesh.MaxDirtyTilesPerMarking.SkipsAreaOverLimit"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshMaxDirtyTilesPerMarking_SkipsAreaOverLimit::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::MaxDirtyTilesPerMarkingTest;

	const FScopedMaxDirtyTilesPerMarking ScopedDefaultLimit(*this, EMaxDirtyTilesPerMarking::Default);
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	if (!BuildSingleVolumeWithSmallLimit(Environment, *this, NumTilesOverLimit, SkippedAreaError))
	{
		return false;
	}

	TestEqual(TEXT("The skipped area builds no tile"), Environment.NavMesh->GetNumActiveTiles(), 0);
	TestFalse(TEXT("The origin is no longer on the navmesh"), Environment.IsPointOnNavMesh(Environment.NavMeshOrigin));

	return !HasAnyErrors();
}

/** A navigation bounds volume that covers fewer tiles than ai.nav.MaxDirtyTilesPerMarking is marked, so the tiles with geometry are built. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshMaxDirtyTilesPerMarking_MarksAreaUnderLimit
	, "System.Navigation.NavMesh.MaxDirtyTilesPerMarking.MarksAreaUnderLimit"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshMaxDirtyTilesPerMarking_MarksAreaUnderLimit::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::MaxDirtyTilesPerMarkingTest;

	const FScopedMaxDirtyTilesPerMarking ScopedDefaultLimit(*this, EMaxDirtyTilesPerMarking::Default);
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	// A dirty area error is not expected, so a skipped area would fail the test.
	if (!BuildSingleVolumeWithSmallLimit(Environment, *this, NumTilesUnderLimit))
	{
		return false;
	}

	TestTrue(TEXT("The tiles with geometry are built"), Environment.NavMesh->GetNumActiveTiles() > 0);
	TestTrue(TEXT("The origin is on the navmesh"), Environment.IsPointOnNavMesh(Environment.NavMeshOrigin));

	return !HasAnyErrors();
}

/** With building restricted to active tiles, a bounds volume over ai.nav.MaxDirtyTilesPerMarking marks the active tiles it covers. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshMaxDirtyTilesPerMarking_MarksActiveTilesOfAreaOverLimit
	, "System.Navigation.NavMesh.MaxDirtyTilesPerMarking.MarksActiveTilesOfAreaOverLimit"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshMaxDirtyTilesPerMarking_MarksActiveTilesOfAreaOverLimit::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::MaxDirtyTilesPerMarkingTest;

	const FScopedMaxDirtyTilesPerMarking ScopedDefaultLimit(*this, EMaxDirtyTilesPerMarking::Default);
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	FNavDataGenerator* Generator = Environment.NavMesh->GetGenerator();
	if (!Generator)
	{
		AddError(TEXT("The navmesh has no generator"));
		return false;
	}

	// The bounds changes below reach the generator as dirty areas on a tick.
	const FScopedNavigationAutoUpdateEnabled ScopedAutoUpdate(*this, Environment.NavSys);
	Environment.EnableInvokerMode();

	// An invoker on the origin tile keeps the tiles built at Setup active through the invoker updates.
	const float TileSizeUU = Environment.NavMesh->GetTileSizeUU();
	constexpr float RemovalRadiusInTiles = 2.f;
	AActor* ActorInvoker = Environment.SpawnActorInvoker(*this, Environment.NavMeshOrigin, TileSizeUU, RemovalRadiusInTiles * TileSizeUU);
	if (!ActorInvoker)
	{
		return false;
	}

	Environment.TickPastActiveTilesUpdateInterval();
	const int32 NumActiveTilesBeforeNewBounds = Environment.NavMesh->GetActiveTileSet().Num();
	TestTrue(TEXT("The invoker keeps tiles active"), NumActiveTilesBeforeNewBounds > 0);

	// The tick marks the boxes of the destroyed volumes dirty and, with no bounds left, the generator removes every tile. The new volume is
	// added after it, so the area of the new volume is the only one that can build the active tiles again.
	DestroyAllBoundsVolumes(Environment);
	Environment.TickNavigationSystem();
	Generator->EnsureBuildCompletion();
	TestFalse(TEXT("Without bounds the origin is off the navmesh"), Environment.IsPointOnNavMesh(Environment.NavMeshOrigin));

	// A dirty area error is not expected, so a skipped area or a dropped tile would fail the test.
	const FScopedMaxDirtyTilesPerMarking ScopedSmallLimit(*this, EMaxDirtyTilesPerMarking::Small);
	if (SpawnBoundsVolumeCoveringTiles(Environment, *this, NumTilesOverLimit))
	{
		Environment.TickNavigationSystem();
		Generator->EnsureBuildCompletion();
		TestTrue(TEXT("The active tiles under the new bounds are built again"), Environment.NavMesh->GetNumActiveTiles() > 0);
		TestTrue(TEXT("The origin is on the navmesh again"), Environment.IsPointOnNavMesh(Environment.NavMeshOrigin));
		TestEqual(TEXT("The active tile set is unchanged"), Environment.NavMesh->GetActiveTileSet().Num(), NumActiveTilesBeforeNewBounds);
	}

	UNavigationSystemV1::UnregisterNavigationInvoker(*ActorInvoker);
	return !HasAnyErrors();
}

/** A dirty area that spans two bounds volumes with more tiles than ai.nav.MaxDirtyTilesPerMarking between them marks tiles up to the limit
 *  and drops the rest with an error. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshMaxDirtyTilesPerMarking_DropsTilesPastLimit
	, "System.Navigation.NavMesh.MaxDirtyTilesPerMarking.DropsTilesPastLimit"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshMaxDirtyTilesPerMarking_DropsTilesPastLimit::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::MaxDirtyTilesPerMarkingTest;

	const FScopedMaxDirtyTilesPerMarking ScopedDefaultLimit(*this, EMaxDirtyTilesPerMarking::Default);
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	// Each volume holds fewer tiles than the small limit, and the two together hold more.
	constexpr int64 NumTilesPerVolume = 3 * SmallMaxDirtyTilesPerMarking / 4;
	const double TileSizeUU = Environment.NavMesh->GetTileSizeUU();
	const double VolumeSideUU = FMath::Sqrt(static_cast<double>(NumTilesPerVolume)) * TileSizeUU;

	// The second volume sits two sides from the first, which leaves a gap of one side between them.
	constexpr double SecondVolumeOffsetInSides = 2.;
	const FVector SecondVolumeCenter(SecondVolumeOffsetInSides * VolumeSideUU, 0., 0.);
	DestroyAllBoundsVolumes(Environment);
	if (!SpawnBoundsVolumeCoveringTiles(Environment, *this, NumTilesPerVolume)
		|| !SpawnBoundsVolumeCoveringTiles(Environment, *this, NumTilesPerVolume, SecondVolumeCenter))
	{
		return false;
	}

	// The tick registers the two volumes and marks them under the default limit.
	Environment.TickNavigationSystem();
	FNavDataGenerator* Generator = Environment.NavMesh->GetGenerator();
	if (!Generator)
	{
		AddError(TEXT("The navmesh has no generator"));
		return false;
	}

	Generator->EnsureBuildCompletion();
	TestEqual(TEXT("No tile is left to build before the area is added"), Generator->GetNumRemaningBuildTasks(), 0);

	// No single volume holds the area, so it takes the tile inclusion test: it is not skipped whole, and only the tiles on the volumes count.
	AddExpectedMessagePlain(DroppedTilesError, ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 0);
	const FScopedMaxDirtyTilesPerMarking ScopedSmallLimit(*this, EMaxDirtyTilesPerMarking::Small);
	const FVector AreaExtentPastVolumeCenterUU(VolumeSideUU, VolumeSideUU, TileSizeUU);
	const FBox AreaAroundBothVolumes(-AreaExtentPastVolumeCenterUU, SecondVolumeCenter + AreaExtentPastVolumeCenterUU);

	// The generator marks the area without a tick, so no build task starts and the remaining tasks are the tiles the marking collected.
	Generator->RebuildDirtyAreas({FNavigationDirtyArea(AreaAroundBothVolumes, ENavigationDirtyFlag::All)});
	TestEqual(TEXT("The area marks as many tiles as the limit"), Generator->GetNumRemaningBuildTasks(), SmallMaxDirtyTilesPerMarking);

	Generator->EnsureBuildCompletion();
	return !HasAnyErrors();
}

/** A navigation bounds volume the size of the one in UE-415904 is skipped under the default limit, on a navmesh with a fixed tile pool. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshMaxDirtyTilesPerMarking_SkipsOversizedVolumeAtDefaultLimit
	, "System.Navigation.NavMesh.MaxDirtyTilesPerMarking.SkipsOversizedVolumeAtDefaultLimit"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshMaxDirtyTilesPerMarking_SkipsOversizedVolumeAtDefaultLimit::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation::MaxDirtyTilesPerMarkingTest;

	const FScopedMaxDirtyTilesPerMarking ScopedDefaultLimit(*this, EMaxDirtyTilesPerMarking::Default);
	FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	// A fixed pool is not sized from the bounds, so the oversized bounds reach the generator without any other error.
	constexpr int32 FixedTilePoolSize = 1024;
	FixTilePoolSizeOfAllNavMeshes(Environment, FixedTilePoolSize);

	// The volume is 41 million units on a side, as in UE-415904: about 1.7 billion tiles of 1000 units.
	// It is never under 8192 tiles on a side, so with any tile size it holds four times the most tiles the limit can be (2^24).
	constexpr double OversizedBoundsSideUU = 41000000.;
	constexpr double MinOversizedBoundsSideInTiles = 8192.;
	constexpr double BoundsHeightUU = 400.;
	const double BoundsSideUU = FMath::Max(OversizedBoundsSideUU, MinOversizedBoundsSideInTiles * Environment.NavMesh->GetTileSizeUU());

	AddExpectedMessagePlain(SkippedAreaError, ELogVerbosity::Error, EAutomationExpectedMessageFlags::Contains, 0);
	DestroyAllBoundsVolumes(Environment);
	if (!Environment.SpawnBoundsVolume(*this, FVector::ZeroVector, FVector(BoundsSideUU, BoundsSideUU, BoundsHeightUU)))
	{
		return false;
	}

	Environment.TickNavigationSystem();
	Environment.NavSys->Build();

	TestEqual(TEXT("The skipped area builds no tile"), Environment.NavMesh->GetNumActiveTiles(), 0);
	TestFalse(TEXT("The origin is no longer on the navmesh"), Environment.IsPointOnNavMesh(Environment.NavMeshOrigin));

	return !HasAnyErrors();
}

/** FRcTileBox::HasMoreTilesThan is exact at a limit and one under it, and for a box clamped to the int32 range, whose tile count
 *  overflows int64. */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshMaxDirtyTilesPerMarking_TileBoxCountsTiles
	, "System.Navigation.NavMesh.MaxDirtyTilesPerMarking.TileBoxCountsTiles"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshMaxDirtyTilesPerMarking_TileBoxCountsTiles::RunTest(const FString& Parameters)
{
	// The box covers 4 x 4 tiles and ends inside its outer tiles, so no side of it lies on a tile border.
	constexpr double TileSizeUU = 100.;
	constexpr double MarginInsideTileUU = 10.;
	constexpr int64 NumTilesPerSide = 4;
	constexpr int64 NumTiles = NumTilesPerSide * NumTilesPerSide;
	constexpr double BoxEndUU = NumTilesPerSide * TileSizeUU - MarginInsideTileUU;
	const FBox Bounds(FVector(MarginInsideTileUU, MarginInsideTileUU, 0.), FVector(BoxEndUU, BoxEndUU, TileSizeUU));
	FRcTileBox TileBox(Bounds, FVector::ZeroVector, TileSizeUU);

	TestEqual(TEXT("The box counts its tiles along X"), TileBox.GetNumTilesX(), NumTilesPerSide);
	TestEqual(TEXT("The box counts its tiles along Y"), TileBox.GetNumTilesY(), NumTilesPerSide);
	TestFalse(TEXT("The box does not hold more tiles than its tile count"), TileBox.HasMoreTilesThan(NumTiles));
	TestTrue(TEXT("The box holds more tiles than its tile count less one"), TileBox.HasMoreTilesThan(NumTiles - 1));
	TestTrue(TEXT("A box with tiles holds more than 0 tiles"), TileBox.HasMoreTilesThan(0));

	// A box clamped on both axes spans 2^32 tiles a side, so it holds 2^64 tiles.
	TileBox.XMin = MIN_int32;
	TileBox.XMax = MAX_int32;
	TileBox.YMin = MIN_int32;
	TileBox.YMax = MAX_int32;
	constexpr int64 NumTilesPerClampedSide = static_cast<int64>(MAX_uint32) + 1;
	TestEqual(TEXT("A clamped box counts 2^32 tiles along X"), TileBox.GetNumTilesX(), NumTilesPerClampedSide);
	TestEqual(TEXT("A clamped box counts 2^32 tiles along Y"), TileBox.GetNumTilesY(), NumTilesPerClampedSide);
	TestTrue(TEXT("A clamped box holds more tiles than an int64 can count"), TileBox.HasMoreTilesThan(MAX_int64));

	// An empty range has its maximum under its minimum.
	TileBox.XMin = 0;
	TileBox.XMax = -1;
	TestEqual(TEXT("An empty range counts no tile"), TileBox.GetNumTilesX(), static_cast<int64>(0));
	TestFalse(TEXT("An empty box does not hold more than 0 tiles"), TileBox.HasMoreTilesThan(0));

	return !HasAnyErrors();
}

#endif // WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

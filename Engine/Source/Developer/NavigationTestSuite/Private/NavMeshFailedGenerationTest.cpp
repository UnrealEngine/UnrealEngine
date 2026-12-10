// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_AUTOMATION_TESTS && WITH_RECAST && WITH_EDITOR

#include "Containers/Array.h"
#include "Containers/StringConv.h"
#include "Containers/UnrealString.h"
#include "Detour/DetourNavMesh.h"
#include "HAL/IConsoleManager.h"
#include "Math/NumericLimits.h"
#include "Misc/ScopeExit.h"
#include "Misc/ScopedCVar.h"
#include "NavMesh/RecastNavMesh.h"
#include "NavMesh/RecastNavMeshGenerator.h"
#include "NavMeshTestWorld.h"
#include "NavigationSystem.h"
#include "Recast/Recast.h"

namespace UE::Navigation::FailedGenerationTest
{

struct FGeneratorTestAccess
{
	static void StoreCompressedLayers(FRecastNavMeshGenerator& Generator, const FRecastTileGenerator& Tile, const FIntPoint& Coord)
	{
		Generator.StoreCompressedTileCacheLayers(Tile, Coord.X, Coord.Y);
	}
};

constexpr double PendingTileCreationTime = 0.;

/**
 * A heightfield whose last column starts past the span index rcCompactCell::index can address. Counting only traverses columns, so every column
 * shares one read-only span chain to cross the limit without allocating millions of spans.
 */
struct FOversizedSpanHeightfield
{
	static constexpr int32 ColumnCount = 4097;
	static constexpr int32 SpansPerColumn = 4097;

	TArray<rcSpan> Spans;
	TArray<rcSpan*> Columns;
	rcHeightfield Heightfield{};

	FOversizedSpanHeightfield()
	{
		Spans.SetNumZeroed(SpansPerColumn);
		for (int32 Index = 0; Index < SpansPerColumn; ++Index)
		{
			Spans[Index].data.area = RC_WALKABLE_AREA;
			Spans[Index].next = Index + 1 < SpansPerColumn ? &Spans[Index + 1] : nullptr;
		}
		Columns.Init(Spans.GetData(), ColumnCount);
		Heightfield.width = ColumnCount;
		Heightfield.height = 1;
		Heightfield.spans = Columns.GetData();
	}

	UE_NONCOPYABLE(FOversizedSpanHeightfield);
};

class FTestTileGenerator : public FRecastTileGenerator
{
public:
	FTestTileGenerator(FRecastNavMeshGenerator& Generator, const FIntPoint& Coord, const TArray<FBox>& DirtyAreas)
		: FRecastTileGenerator(Generator, Coord, PendingTileCreationTime)
	{
		Setup(Generator, DirtyAreas);
		DumpAsyncData();
		DumpSyncData();
		InclusionBounds.Reset();
	}

	void UseInvalidGeometryHeightfield()
	{
		TileConfig.tileSize = -TileConfig.borderSize.low - TileConfig.borderSize.high;
	}

	void UseOversizedModifierHeightfield()
	{
		// Keep this a modifier-only update. The tile cache supplies the live geometry for link generation.
		TileConfig.bGenerateLinks = true;
		TileConfig.width = 0;
		TileConfig.tileSize = 32768;
		bKeepNavLinksBlockedByModifiers = false;
		Modifiers.AddDefaulted();
	}

	/** A full rebuild then compacts a heightfield past the compact span limit, which only a huge tile reaches in a real build. */
	void UseOversizedCompactHeightfield()
	{
		bUseOversizedCompactHeightfield = true;
	}

	/** Builds at a resolution the live layers do not use, as after a resolution modifier change. */
	void UseOtherResolution()
	{
		TileConfig.TileResolution = TileConfig.TileResolution == ENavigationDataResolution::High ? ENavigationDataResolution::Low : ENavigationDataResolution::High;
	}

protected:
	virtual bool GenerateCompressedLayers(FNavMeshBuildContext& BuildContext, const dtLinkBuilderData& InLinkBuilderData) override
	{
		if (!bUseOversizedCompactHeightfield)
		{
			return FRecastTileGenerator::GenerateCompressedLayers(BuildContext, InLinkBuilderData);
		}
		return BuildOversizedCompactHeightField(BuildContext);
	}

	virtual ETimeSliceWorkResult GenerateCompressedLayersTimeSliced(FNavMeshBuildContext& BuildContext) override
	{
		if (!bUseOversizedCompactHeightfield)
		{
			return FRecastTileGenerator::GenerateCompressedLayersTimeSliced(BuildContext);
		}

		// Each slice gets a new build context, so the rejection must surface in a later slice than the one that started the tile.
		if (!bDeferredCompressedLayersSlice)
		{
			bDeferredCompressedLayersSlice = true;
			return ETimeSliceWorkResult::CallAgainNextTimeSlice;
		}
		return BuildOversizedCompactHeightField(BuildContext) ? ETimeSliceWorkResult::Succeeded : ETimeSliceWorkResult::Failed;
	}

private:
	bool BuildOversizedCompactHeightField(FNavMeshBuildContext& BuildContext)
	{
		FOversizedSpanHeightfield Oversized;
		rcHeightfield* const PreviousHeightfield = SolidHF;
		SolidHF = &Oversized.Heightfield;
		ON_SCOPE_EXIT
		{
			SolidHF = PreviousHeightfield;
		};
		return BuildCompactHeightField(BuildContext);
	}

	bool bUseOversizedCompactHeightfield = false;
	bool bDeferredCompressedLayersSlice = false;
};

class FCaptureRecastErrors : public rcContext
{
public:
	FString Error;

protected:
	virtual void doLog(const rcLogCategory Category, const char* Message, const int Length) override
	{
		if (Category == RC_LOG_ERROR)
		{
			const FUTF8ToTCHAR Converted(Message, Length);
			Error.AppendChars(Converted.Get(), Converted.Length());
		}
	}
};

/**
 * Runs a modifier-only update past the modifier heightfield size limit, with ai.nav.UseModifiersHeightfieldForNavlinks enabled for the build.
 * Checks that the update is rejected at the size limit and that the setting and its priority are restored. Returns false if the CVar is missing.
 */
bool BuildOversizedModifierUpdate(FAutomationTestBase& Test, FTestTileGenerator& Tile)
{
	Tile.UseOversizedModifierHeightfield();
	const TCHAR* const ModifierHeightfieldName = TEXT("ai.nav.UseModifiersHeightfieldForNavlinks");
	IConsoleVariable* const ModifierHeightfield = IConsoleManager::Get().FindConsoleVariable(ModifierHeightfieldName);
	if (!Test.TestNotNull(TEXT("The modifier heightfield CVar is registered"), ModifierHeightfield))
	{
		return false;
	}
	const bool bOriginalModifierHeightfield = ModifierHeightfield->GetBool();
	const uint32 OriginalPriority = ModifierHeightfield->GetFlags() & ECVF_SetByMask;
	const auto BuildRejectedTile = [&Test, &Tile]()
	{
		constexpr int32 ExpectedErrorCount = 1;
		Test.AddExpectedError(TEXT("CreateModifiersHeightField: Heightfield size"), EAutomationExpectedErrorFlags::Contains, ExpectedErrorCount);
		Test.TestFalse(TEXT("The modifier heightfield guard rejects the update"), Tile.DoWork());
	};
	// FScopedCVar sets ECVF_SetByTemp, which a console or command line value outranks. Such a value is overridden and restored at its own
	// priority instead, which leaves the priority as it was.
	if (OriginalPriority > static_cast<uint32>(ECVF_SetByTemp))
	{
		const EConsoleVariableFlags SetBy = static_cast<EConsoleVariableFlags>(OriginalPriority);
		ModifierHeightfield->Set(true, SetBy);
		BuildRejectedTile();
		ModifierHeightfield->Set(bOriginalModifierHeightfield, SetBy);
	}
	else
	{
		const FScopedCVar<bool> TaggedSetting(ModifierHeightfieldName, false, TEXT("NavMeshFailedGeneration.TaggedSetting"));
		{
			const FScopedCVar<bool> EnableModifierHeightfield(ModifierHeightfieldName, true, TEXT("NavMeshFailedGeneration.Build"));
			BuildRejectedTile();
		}
		Test.TestFalse(TEXT("The tagged modifier-heightfield setting survives the build override"), ModifierHeightfield->GetBool());
	}
	Test.TestEqual(TEXT("The modifier-heightfield priority resets after both scopes"), static_cast<uint32>(ModifierHeightfield->GetFlags() & ECVF_SetByMask), OriginalPriority);
	Test.TestEqual(TEXT("The original modifier-heightfield value survives both scopes"), ModifierHeightfield->GetBool(), bOriginalModifierHeightfield);
	Test.TestTrue(TEXT("The modifier heightfield guard reports a size limit rejection"), Tile.WasRejectedAtSizeLimit());
	return true;
}

} // namespace UE::Navigation::FailedGenerationTest

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshFailedGenerationPreservesTileTest,
	"System.Navigation.NavMesh.FailedGeneration.PreservesExistingTile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshFailedGenerationPreservesTileTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	NavMeshTestUtils::FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	const FVector Query(0., 0., Environment.FloorHalfExtent.Z + 1.);
	FIntPoint Coord;
	if (!TestTrue(TEXT("Query lies in a navmesh tile"), Environment.NavMesh->GetNavMeshTileXY(Query, Coord.X, Coord.Y)))
	{
		return false;
	}
	TArray<FNavTileRef> OriginalTiles;
	Environment.NavMesh->GetNavMeshTilesAt(Coord.X, Coord.Y, OriginalTiles);
	if (!TestTrue(TEXT("The coordinate has a live tile before the rebuild"), !OriginalTiles.IsEmpty()))
	{
		return false;
	}
	FRecastNavMeshGenerator& Generator = static_cast<FRecastNavMeshGenerator&>(*Environment.NavMesh->GetGenerator());
	const TArray<FBox> DirtyAreas{FBox(-Environment.FloorHalfExtent, Environment.FloorHalfExtent).ExpandBy(100.)};
	FailedGenerationTest::FTestTileGenerator RejectedTile(Generator, Coord, DirtyAreas);
	if (!TestFalse(TEXT("The update reuses compressed geometry"), RejectedTile.IsFullyRegenerated())
		|| !TestTrue(TEXT("The update marks a live layer dirty"), RejectedTile.GetDirtyLayersMask().Find(true) != INDEX_NONE))
	{
		return false;
	}

	if (!FailedGenerationTest::BuildOversizedModifierUpdate(*this, RejectedTile))
	{
		return false;
	}
	const TArray<FNavTileRef> ChangedTiles = Generator.AddGeneratedTilesAndGetUpdatedTiles(RejectedTile);
	FailedGenerationTest::FGeneratorTestAccess::StoreCompressedLayers(Generator, RejectedTile, Coord);
	TArray<FNavTileRef> RemainingTiles;
	Environment.NavMesh->GetNavMeshTilesAt(Coord.X, Coord.Y, RemainingTiles);
	TestTrue(TEXT("A rejected update reports no updated tiles"), ChangedTiles.IsEmpty());
	TestTrue(TEXT("All existing tile references survive a rejected update"), RemainingTiles == OriginalTiles);

	const FailedGenerationTest::FTestTileGenerator AfterRejection(Generator, Coord, DirtyAreas);
	TestFalse(TEXT("The rejected update preserves compressed geometry"), AfterRejection.IsFullyRegenerated());

	FailedGenerationTest::FTestTileGenerator RejectedFullBuild(Generator, Coord, {});
	RejectedFullBuild.UseOversizedCompactHeightfield();
	// Both rejected full rebuilds below log the compact span errors.
	constexpr int32 CompactRejectionCount = 2;
	AddExpectedError(TEXT("past the 16777215 a compact cell can index"), EAutomationExpectedErrorFlags::Contains, CompactRejectionCount);
	AddExpectedError(TEXT("BuildCompactHeightField: Could not build compact data."), EAutomationExpectedErrorFlags::Contains, CompactRejectionCount);
	TestTrue(TEXT("The rejected rebuild regenerates compressed layers"), RejectedFullBuild.IsFullyRegenerated());
	TestFalse(TEXT("The compact span limit rejects the full rebuild"), RejectedFullBuild.DoWork());
	TestTrue(TEXT("The compact span limit reports a size limit rejection"), RejectedFullBuild.WasRejectedAtSizeLimit());
	TestTrue(TEXT("A rejected full rebuild changes no tile references"), Generator.AddGeneratedTilesAndGetUpdatedTiles(RejectedFullBuild).IsEmpty());
	FailedGenerationTest::FGeneratorTestAccess::StoreCompressedLayers(Generator, RejectedFullBuild, Coord);
	RemainingTiles.Reset();
	Environment.NavMesh->GetNavMeshTilesAt(Coord.X, Coord.Y, RemainingTiles);
	TestTrue(TEXT("A rejected full rebuild preserves all live layers"), RemainingTiles == OriginalTiles);
	const FailedGenerationTest::FTestTileGenerator AfterFullRejection(Generator, Coord, DirtyAreas);
	TestFalse(TEXT("A rejected full rebuild preserves compressed geometry"), AfterFullRejection.IsFullyRegenerated());

	// Modifier-only updates would rebuild a cache of another resolution with the new cell size, so the rejection drops it.
	FailedGenerationTest::FTestTileGenerator RejectedResolutionChange(Generator, Coord, {});
	RejectedResolutionChange.UseOversizedCompactHeightfield();
	RejectedResolutionChange.UseOtherResolution();
	TestFalse(TEXT("The compact span limit rejects the rebuild at another resolution"), RejectedResolutionChange.DoWork());
	TestTrue(TEXT("The rebuild at another resolution reports a size limit rejection"), RejectedResolutionChange.WasRejectedAtSizeLimit());
	TestTrue(TEXT("A rejected rebuild at another resolution changes no tile references"), Generator.AddGeneratedTilesAndGetUpdatedTiles(RejectedResolutionChange).IsEmpty());
	FailedGenerationTest::FGeneratorTestAccess::StoreCompressedLayers(Generator, RejectedResolutionChange, Coord);
	RemainingTiles.Reset();
	Environment.NavMesh->GetNavMeshTilesAt(Coord.X, Coord.Y, RemainingTiles);
	TestTrue(TEXT("A rejected rebuild at another resolution preserves all live layers"), RemainingTiles == OriginalTiles);
	const FailedGenerationTest::FTestTileGenerator AfterResolutionRejection(Generator, Coord, DirtyAreas);
	TestTrue(TEXT("A rejected rebuild at another resolution drops the compressed geometry"), AfterResolutionRejection.IsFullyRegenerated());

	// The geometry heightfield guard predates the size limit rejections, so its failure still removes the old layers.
	FailedGenerationTest::FTestTileGenerator FailedFullBuild(Generator, Coord, {});
	FailedFullBuild.UseInvalidGeometryHeightfield();
	constexpr int32 ExpectedErrorCount = 1;
	AddExpectedError(TEXT("CreateHeightField: Heightfield size"), EAutomationExpectedErrorFlags::Contains, ExpectedErrorCount);
	TestTrue(TEXT("The failed rebuild regenerates compressed layers"), FailedFullBuild.IsFullyRegenerated());
	TestFalse(TEXT("The heightfield guard fails the full rebuild"), FailedFullBuild.DoWork());
	TestFalse(TEXT("The heightfield guard is not a size limit rejection"), FailedFullBuild.WasRejectedAtSizeLimit());
	const TArray<FNavTileRef> RemovedTiles = Generator.AddGeneratedTilesAndGetUpdatedTiles(FailedFullBuild);
	FailedGenerationTest::FGeneratorTestAccess::StoreCompressedLayers(Generator, FailedFullBuild, Coord);
	RemainingTiles.Reset();
	Environment.NavMesh->GetNavMeshTilesAt(Coord.X, Coord.Y, RemainingTiles);
	TestTrue(TEXT("The failed rebuild reports removal of the old tiles"), RemovedTiles == OriginalTiles);
	TestTrue(TEXT("The failed rebuild removes every old layer"), RemainingTiles.IsEmpty());
	const FailedGenerationTest::FTestTileGenerator AfterFailedRebuild(Generator, Coord, DirtyAreas);
	TestTrue(TEXT("The failed rebuild no longer has compressed geometry"), AfterFailedRebuild.IsFullyRegenerated());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshFailedGenerationTimeSlicedRejectionTest,
	"System.Navigation.NavMesh.FailedGeneration.TimeSlicedRejectionPreservesTile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshFailedGenerationTimeSlicedRejectionTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	NavMeshTestUtils::FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	const FVector Query(0., 0., Environment.FloorHalfExtent.Z + 1.);
	FIntPoint Coord;
	if (!TestTrue(TEXT("Query lies in a navmesh tile"), Environment.NavMesh->GetNavMeshTileXY(Query, Coord.X, Coord.Y)))
	{
		return false;
	}
	TArray<FNavTileRef> OriginalTiles;
	Environment.NavMesh->GetNavMeshTilesAt(Coord.X, Coord.Y, OriginalTiles);
	if (!TestTrue(TEXT("The coordinate has a live tile before the rebuild"), !OriginalTiles.IsEmpty()))
	{
		return false;
	}
	FRecastNavMeshGenerator& Generator = static_cast<FRecastNavMeshGenerator&>(*Environment.NavMesh->GetGenerator());
	FNavRegenTimeSliceManager& TimeSliceManager = Environment.NavSys->GetMutableNavRegenTimeSliceManager();
	if (!TestTrue(TEXT("Tile generators use the navigation system time slicer"), Generator.GetTimeSliceManager() == &TimeSliceManager))
	{
		return false;
	}

	FNavRegenTimeSlicer& TimeSlicer = TimeSliceManager.GetTimeSlicer();
	const double OriginalRemainingDuration = TimeSlicer.GetRemainingDuration();
	ON_SCOPE_EXIT
	{
		TimeSlicer.SetupTimeSlice(OriginalRemainingDuration);
#if ALLOW_TIME_SLICE_DEBUG
		TimeSlicer.DebugResetLongTimeSliceFunction();
#endif // ALLOW_TIME_SLICE_DEBUG
	};
#if ALLOW_TIME_SLICE_DEBUG
	// TestTimeSliceFinished reports slow sections through this function, which only the generator's own tick sets up.
	TimeSlicer.DebugSetLongTimeSliceData([](FName, double) {}, TNumericLimits<double>::Max());
#endif // ALLOW_TIME_SLICE_DEBUG

	FailedGenerationTest::FTestTileGenerator RejectedTile(Generator, Coord, {});
	RejectedTile.UseOversizedCompactHeightfield();
	TestTrue(TEXT("The rejected rebuild regenerates compressed layers"), RejectedTile.IsFullyRegenerated());

	// Wait out a short slice so the tile stops after its first step, as a tile does when its frame budget runs out.
	constexpr double ShortSliceDuration = 0.000001;
	TimeSlicer.SetupTimeSlice(ShortSliceDuration);
	TimeSlicer.StartTimeSlice();
	while (!TimeSlicer.TestTimeSliceFinished())
	{
	}
	TestTrue(TEXT("The first slice stops before the compact step"), RejectedTile.DoWorkTimeSliced() == ETimeSliceWorkResult::CallAgainNextTimeSlice);
	TestFalse(TEXT("An unfinished tile reports no size limit rejection"), RejectedTile.WasRejectedAtSizeLimit());

	constexpr int32 ExpectedErrorCount = 1;
	AddExpectedError(TEXT("past the 16777215 a compact cell can index"), EAutomationExpectedErrorFlags::Contains, ExpectedErrorCount);
	AddExpectedError(TEXT("BuildCompactHeightField: Could not build compact data."), EAutomationExpectedErrorFlags::Contains, ExpectedErrorCount);
	TimeSlicer.SetupTimeSlice(TNumericLimits<double>::Max());
	TimeSlicer.StartTimeSlice();
	TestTrue(TEXT("The compact span limit fails the next slice"), RejectedTile.DoWorkTimeSliced() == ETimeSliceWorkResult::Failed);
	TestTrue(TEXT("The slice that hits the limit reports a size limit rejection"), RejectedTile.WasRejectedAtSizeLimit());

	TArray<FNavTileRef> CommittedTiles;
	TestTrue(TEXT("The time-sliced commit skips the rejected rebuild"), Generator.AddGeneratedTilesTimeSliced(RejectedTile, CommittedTiles) == ETimeSliceWorkResult::Failed);
	TestTrue(TEXT("A rejected time-sliced rebuild changes no tile references"), CommittedTiles.IsEmpty());
	FailedGenerationTest::FGeneratorTestAccess::StoreCompressedLayers(Generator, RejectedTile, Coord);
	TArray<FNavTileRef> RemainingTiles;
	Environment.NavMesh->GetNavMeshTilesAt(Coord.X, Coord.Y, RemainingTiles);
	TestTrue(TEXT("A rejected time-sliced rebuild preserves all live layers"), RemainingTiles == OriginalTiles);
	const TArray<FBox> DirtyAreas{FBox(-Environment.FloorHalfExtent, Environment.FloorHalfExtent).ExpandBy(100.)};
	const FailedGenerationTest::FTestTileGenerator AfterRejection(Generator, Coord, DirtyAreas);
	TestFalse(TEXT("A rejected time-sliced rebuild preserves compressed geometry"), AfterRejection.IsFullyRegenerated());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshFailedGenerationRejectionKeepsEmptyTileTest,
	"System.Navigation.NavMesh.FailedGeneration.RejectionKeepsEmptyTile",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshFailedGenerationRejectionKeepsEmptyTileTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	NavMeshTestUtils::FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	const FVector Query(0., 0., Environment.FloorHalfExtent.Z + 1.);
	FIntPoint Coord;
	if (!TestTrue(TEXT("Query lies in a navmesh tile"), Environment.NavMesh->GetNavMeshTileXY(Query, Coord.X, Coord.Y)))
	{
		return false;
	}

	// With empty tile layers stored, a coordinate built with no navmesh keeps an empty cache entry and counts as complete.
	ARecastNavMesh& NavMesh = *Environment.NavMesh;
	const bool bOriginalStoreEmptyTileLayers = NavMesh.bStoreEmptyTileLayers != 0;
	NavMesh.bStoreEmptyTileLayers = true;
	ON_SCOPE_EXIT
	{
		NavMesh.bStoreEmptyTileLayers = bOriginalStoreEmptyTileLayers;
	};

	// The heightfield guard predates the size limit rejections: its failure removes the tile and leaves the coordinate built with no layers.
	FRecastNavMeshGenerator& Generator = static_cast<FRecastNavMeshGenerator&>(*NavMesh.GetGenerator());
	FailedGenerationTest::FTestTileGenerator FailedFullBuild(Generator, Coord, {});
	FailedFullBuild.UseInvalidGeometryHeightfield();
	constexpr int32 ExpectedErrorCount = 1;
	AddExpectedError(TEXT("CreateHeightField: Heightfield size"), EAutomationExpectedErrorFlags::Contains, ExpectedErrorCount);
	TestFalse(TEXT("The heightfield guard fails the full rebuild"), FailedFullBuild.DoWork());
	Generator.AddGeneratedTilesAndGetUpdatedTiles(FailedFullBuild);
	FailedGenerationTest::FGeneratorTestAccess::StoreCompressedLayers(Generator, FailedFullBuild, Coord);
	TArray<FNavTileRef> RemainingTiles;
	NavMesh.GetNavMeshTilesAt(Coord.X, Coord.Y, RemainingTiles);
	constexpr FVector::FReal ProbeRadius = 1.;
	if (!TestTrue(TEXT("The failed build leaves no live tile"), RemainingTiles.IsEmpty())
		|| !TestTrue(TEXT("A coordinate built with no navmesh has complete data"), NavMesh.HasCompleteDataInRadius(Query, ProbeRadius)))
	{
		return false;
	}

	FailedGenerationTest::FTestTileGenerator RejectedFullBuild(Generator, Coord, {});
	RejectedFullBuild.UseOversizedCompactHeightfield();
	AddExpectedError(TEXT("past the 16777215 a compact cell can index"), EAutomationExpectedErrorFlags::Contains, ExpectedErrorCount);
	AddExpectedError(TEXT("BuildCompactHeightField: Could not build compact data."), EAutomationExpectedErrorFlags::Contains, ExpectedErrorCount);
	TestFalse(TEXT("The compact span limit rejects the rebuild"), RejectedFullBuild.DoWork());
	TestTrue(TEXT("The rebuild reports a size limit rejection"), RejectedFullBuild.WasRejectedAtSizeLimit());
	TestTrue(TEXT("A rejected rebuild adds no tile"), Generator.AddGeneratedTilesAndGetUpdatedTiles(RejectedFullBuild).IsEmpty());
	FailedGenerationTest::FGeneratorTestAccess::StoreCompressedLayers(Generator, RejectedFullBuild, Coord);
	RemainingTiles.Reset();
	NavMesh.GetNavMeshTilesAt(Coord.X, Coord.Y, RemainingTiles);
	TestTrue(TEXT("A rejected rebuild leaves the coordinate without a live tile"), RemainingTiles.IsEmpty());
	TestTrue(TEXT("A rejected rebuild keeps the coordinate built with no navmesh"), NavMesh.HasCompleteDataInRadius(Query, ProbeRadius));

	const TArray<FBox> DirtyAreas{FBox(-Environment.FloorHalfExtent, Environment.FloorHalfExtent).ExpandBy(100.)};
	const FailedGenerationTest::FTestTileGenerator AfterRejection(Generator, Coord, DirtyAreas);
	TestTrue(TEXT("A modifier-only update after the rejection rebuilds from geometry"), AfterRejection.IsFullyRegenerated());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshFailedGenerationRejectedModifierUpdateKeepsCacheTest,
	"System.Navigation.NavMesh.FailedGeneration.RejectedModifierUpdateKeepsCache",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshFailedGenerationRejectedModifierUpdateKeepsCacheTest::RunTest(const FString& Parameters)
{
	using namespace UE::Navigation;
	NavMeshTestUtils::FNavMeshTestEnvironment Environment;
	if (!Environment.Setup(*this))
	{
		return false;
	}

	const FVector Query(0., 0., Environment.FloorHalfExtent.Z + 1.);
	FIntPoint Coord;
	if (!TestTrue(TEXT("Query lies in a navmesh tile"), Environment.NavMesh->GetNavMeshTileXY(Query, Coord.X, Coord.Y)))
	{
		return false;
	}

	// Modifiers that block every layer leave the coordinate with no live tile while the cache stays. Remove the live layers in Detour to reach
	// that state, since a test modifier volume dirties only the layers it overlaps.
	dtNavMesh* DetourMesh = Environment.NavMesh->GetRecastMesh();
	if (!TestNotNull(TEXT("Detour navmesh exists"), DetourMesh))
	{
		return false;
	}
	TArray<FNavTileRef> LiveTiles;
	Environment.NavMesh->GetNavMeshTilesAt(Coord.X, Coord.Y, LiveTiles);
	if (!TestFalse(TEXT("The coordinate has live layers"), LiveTiles.IsEmpty()))
	{
		return false;
	}
	for (const FNavTileRef LiveTile : LiveTiles)
	{
		TestTrue(TEXT("A live layer is removed"), dtStatusSucceed(DetourMesh->removeTile(static_cast<dtTileRef>(LiveTile), nullptr, nullptr)));
	}
	FRecastNavMeshGenerator& Generator = static_cast<FRecastNavMeshGenerator&>(*Environment.NavMesh->GetGenerator());
	const TArray<FBox> DirtyAreas{FBox(-Environment.FloorHalfExtent, Environment.FloorHalfExtent).ExpandBy(100.)};
	TArray<FNavTileRef> RemainingTiles;
	Environment.NavMesh->GetNavMeshTilesAt(Coord.X, Coord.Y, RemainingTiles);
	const FailedGenerationTest::FTestTileGenerator AfterBlocking(Generator, Coord, DirtyAreas);
	if (!TestTrue(TEXT("The coordinate has no live tile"), RemainingTiles.IsEmpty())
		|| !TestFalse(TEXT("A modifier-only update with no live tile reuses compressed geometry"), AfterBlocking.IsFullyRegenerated()))
	{
		return false;
	}

	// A navmesh that only applies modifiers at runtime cannot rebuild the cache from geometry, so a rejected update must keep it.
	FailedGenerationTest::FTestTileGenerator RejectedUpdate(Generator, Coord, DirtyAreas);
	if (!TestFalse(TEXT("The rejected update reuses compressed geometry"), RejectedUpdate.IsFullyRegenerated())
		|| !FailedGenerationTest::BuildOversizedModifierUpdate(*this, RejectedUpdate))
	{
		return false;
	}
	TestTrue(TEXT("A rejected update adds no tile"), Generator.AddGeneratedTilesAndGetUpdatedTiles(RejectedUpdate).IsEmpty());
	FailedGenerationTest::FGeneratorTestAccess::StoreCompressedLayers(Generator, RejectedUpdate, Coord);
	const FailedGenerationTest::FTestTileGenerator AfterRejection(Generator, Coord, DirtyAreas);
	TestFalse(TEXT("A rejected modifier-only update keeps the compressed geometry"), AfterRejection.IsFullyRegenerated());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNavMeshCompactSpanLimitLogTest,
	"System.Navigation.NavMesh.FailedGeneration.CompactSpanLimitLog",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FNavMeshCompactSpanLimitLogTest::RunTest(const FString& Parameters)
{
	UE::Navigation::FailedGenerationTest::FOversizedSpanHeightfield Oversized;
	rcCompactHeightfield CompactHeightfield{};
	constexpr int32 WalkableHeight = 1;
	constexpr int32 WalkableClimb = 1;
	UE::Navigation::FailedGenerationTest::FCaptureRecastErrors Context;
	TestFalse(TEXT("The compact heightfield rejects a span count above its index range"),
		rcBuildCompactHeightfield(&Context, WalkableHeight, WalkableClimb, Oversized.Heightfield, CompactHeightfield));
	TestTrue(TEXT("The context receives the span overflow error"), Context.Error.Contains(TEXT("past the 16777215")));
	TestTrue(TEXT("The context records a size limit rejection"), Context.isSizeLimitExceeded());
	return !HasAnyErrors();
}

#endif

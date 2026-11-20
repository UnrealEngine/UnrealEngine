// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/StringBuilder.h"
#include "Insights/ObjectProfiler/Common/ObjectOwnership.h"
#include "Insights/Tests/InsightsTestUtils.h"
#include "Insights/TimingProfiler/ViewModels/VerseTimerName.h"

namespace UE::Insights::Automation
{

FString GetTraceInsightsUnitTestBaseName()
{
	return FString(TestNames::UnitTests) + TEXT("TraceInsights.");
}

//This test is a stub for Unreal Insights Automation Unit Tests.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTraceInsightsUnitTest, GetTraceInsightsUnitTestBaseName() + TEXT("Example"), EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FTraceInsightsUnitTest::RunTest(const FString& Parameters)
{
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVerseTimerNameTest, GetTraceInsightsUnitTestBaseName() + TEXT("VerseTimerName"), EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FVerseTimerNameTest::RunTest(const FString& Parameters)
{
	using namespace UE::Insights::TimingProfiler;

	auto Describe = [](FStringView Name) { return FString::Printf(TEXT("\"%.*s\""), Name.Len(), Name.GetData()); };

	auto TestSplits = [this, &Describe](FStringView QualifiedName, FStringView ExpectedScopePath, FStringView ExpectedFunction, FStringView ExpectedShortName)
	{
		const FString Description = Describe(QualifiedName);

		FVerseNameParts Parts;
		if (!TestTrue(Description + TEXT(" is a qualified Verse name"), SplitQualifiedVerseName(QualifiedName, Parts)))
		{
			return;
		}
		TestEqual(Description + TEXT(" scope path"), FString(Parts.ScopePath), FString(ExpectedScopePath));
		TestEqual(Description + TEXT(" function"), FString(Parts.Function), FString(ExpectedFunction));
		TestEqual(Description + TEXT(" short name"), FString(Parts.ShortName), FString(ExpectedShortName));
	};

	auto TestDoesNotSplit = [this, &Describe](FStringView Name)
	{
		const FString Description = Describe(Name);

		FVerseNameParts Parts;
		TestFalse(Description + TEXT(" is not a qualified Verse name"), SplitQualifiedVerseName(Name, Parts));
		TestEqual(Description + TEXT(" is displayed unchanged"), FString(GetVerseTimerDisplayName(Name, EVerseTimerNameDisplayMode::FunctionOnly)), FString(Name));
	};

	TestSplits(TEXTVIEW("(/Verse.org/Tests/Lib:)f(:int)"), TEXTVIEW("/Verse.org/Tests/Lib"), TEXTVIEW("f"), TEXTVIEW("f(:int)"));
	TestSplits(TEXTVIEW("(/invaliddomain/MyProject/verse_profiler_load_device:)ChurnIntegers(:int)"), TEXTVIEW("/invaliddomain/MyProject/verse_profiler_load_device"), TEXTVIEW("ChurnIntegers"), TEXTVIEW("ChurnIntegers(:int)"));
	TestSplits(TEXTVIEW("(/A:)f(:int,:?int)"), TEXTVIEW("/A"), TEXTVIEW("f"), TEXTVIEW("f(:int,:?int)"));
	TestSplits(TEXTVIEW("(/A:)f"), TEXTVIEW("/A"), TEXTVIEW("f"), TEXTVIEW("f"));

	// A qualified parameter type puts further parentheses after the leading qualifier.
	TestSplits(TEXTVIEW("(/A:)f(:(/B:)t)"), TEXTVIEW("/A"), TEXTVIEW("f"), TEXTVIEW("f(:(/B:)t)"));

	// Undecorated names, which is how <suspends> functions and all non-Verse timers are traced.
	TestDoesNotSplit(TEXTVIEW("OnBegin"));
	TestDoesNotSplit(TEXTVIEW(">bytecode"));
	TestDoesNotSplit(TEXTVIEW("__SpawnReturnImpl__"));
	TestDoesNotSplit(TEXTVIEW("FEngineLoop::Tick"));
	TestDoesNotSplit(TEXTVIEW("f(:int)"));

	TestDoesNotSplit(TEXTVIEW(""));
	TestDoesNotSplit(TEXTVIEW("("));
	TestDoesNotSplit(TEXTVIEW(")"));
	TestDoesNotSplit(TEXTVIEW("()f"));
	TestDoesNotSplit(TEXTVIEW("(:)"));
	TestDoesNotSplit(TEXTVIEW("(:)f"));
	TestDoesNotSplit(TEXTVIEW("(/A)f"));
	TestDoesNotSplit(TEXTVIEW("(/A:)"));

	const FStringView Name = TEXTVIEW("(/A/B:)Func(:int)");
	TestEqual(TEXT("Full keeps the qualifier"), FString(GetVerseTimerDisplayName(Name, EVerseTimerNameDisplayMode::Full)), FString(Name));
	TestEqual(TEXT("FunctionAndSignature drops the qualifier"), FString(GetVerseTimerDisplayName(Name, EVerseTimerNameDisplayMode::FunctionAndSignature)), FString(TEXTVIEW("Func(:int)")));
	TestEqual(TEXT("FunctionOnly drops the signature too"), FString(GetVerseTimerDisplayName(Name, EVerseTimerNameDisplayMode::FunctionOnly)), FString(TEXTVIEW("Func")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FObjectOwnershipStreamingCellTest, GetTraceInsightsUnitTestBaseName() + TEXT("ObjectOwnershipStreamingCell"), EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FObjectOwnershipStreamingCellTest::RunTest(const FString& Parameters)
{
	using namespace UE::Insights::ObjectProfiler::ObjectOwnership;

	TStringBuilder<512> SourceWorldPath;

	TestTrue(TEXT("A cell world maps to its map"), TryGetStreamingCellSourceWorldPath(TEXTVIEW("/cfeaa8f9-6837-49ed-a3ea-16dbeb06e2c9/MyProject2026_10_14_21/_Generated_/C4VFZZZDNXN578GRKDL5HZUMB.MyProject2026_10_14_21"), TEXTVIEW("MyProject2026_10_14_21"), SourceWorldPath));
	TestEqual(TEXT("Cell source world path"), FString(SourceWorldPath.ToView()), FString(TEXTVIEW("/cfeaa8f9-6837-49ed-a3ea-16dbeb06e2c9/MyProject2026_10_14_21.MyProject2026_10_14_21")));

	TestTrue(TEXT("An instanced cell package still maps to its map"), TryGetStreamingCellSourceWorldPath(TEXTVIEW("/MyProject/Maps/Island/_Generated_/CELL_LevelInstance_1.Island"), TEXTVIEW("Island"), SourceWorldPath));
	TestEqual(TEXT("Instanced cell source world path"), FString(SourceWorldPath.ToView()), FString(TEXTVIEW("/MyProject/Maps/Island.Island")));

	TestFalse(TEXT("A generated package not named like its folder is not a cell"), TryGetStreamingCellSourceWorldPath(TEXTVIEW("/ToolsetRegistry/ToolsetManifestSeed/_Generated_/GameplayCaptureCore.ToolsetManifest"), TEXTVIEW("ToolsetManifest"), SourceWorldPath));
	TestFalse(TEXT("An actor in a cell is not a cell world"), TryGetStreamingCellSourceWorldPath(TEXTVIEW("/MyProject/Island/_Generated_/CELL.Island:PersistentLevel.Prop_1"), TEXTVIEW("Prop_1"), SourceWorldPath));
	TestFalse(TEXT("A cell subobject path is not a cell world even with the map's name"), TryGetStreamingCellSourceWorldPath(TEXTVIEW("/MyProject/Island/_Generated_/CELL.Island:PersistentLevel"), TEXTVIEW("Island"), SourceWorldPath));
	TestFalse(TEXT("A world outside _Generated_ is not a cell"), TryGetStreamingCellSourceWorldPath(TEXTVIEW("/MyProject/Island.Island"), TEXTVIEW("Island"), SourceWorldPath));
	TestFalse(TEXT("An empty cell name is not a cell"), TryGetStreamingCellSourceWorldPath(TEXTVIEW("/MyProject/Island/_Generated_/.Island"), TEXTVIEW("Island"), SourceWorldPath));
	TestFalse(TEXT("A world named unlike the map is not a cell"), TryGetStreamingCellSourceWorldPath(TEXTVIEW("/MyProject/Island/_Generated_/CELL.Other"), TEXTVIEW("Other"), SourceWorldPath));

	TestEqual(TEXT("Cell name of a cell world"), FString(GetStreamingCellName(TEXTVIEW("/MyProject/Island/_Generated_/C4VFZZZ.Island"))), FString(TEXTVIEW("C4VFZZZ")));
	TestEqual(TEXT("Cell name of a cell package"), FString(GetStreamingCellName(TEXTVIEW("/MyProject/Island/_Generated_/C4VFZZZ_LevelInstance_1"))), FString(TEXTVIEW("C4VFZZZ_LevelInstance_1")));
	TestTrue(TEXT("No cell name outside _Generated_"), GetStreamingCellName(TEXTVIEW("/MyProject/Island.Island")).IsEmpty());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FObjectOwnershipPackageCacheTest, GetTraceInsightsUnitTestBaseName() + TEXT("ObjectOwnershipPackageCache"), EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FObjectOwnershipPackageCacheTest::RunTest(const FString& Parameters)
{
	using namespace UE::Insights::ObjectProfiler::ObjectOwnership;

	TestEqual(TEXT("Mount of a project package"), FString(GetOwnershipMountName(TEXTVIEW("/MyProject/Maps/Island"))), FString(TEXTVIEW("MyProject")));
	TestEqual(TEXT("Mount of a script package"), FString(GetOwnershipMountName(TEXTVIEW("/Script/Engine"))), FString(TEXTVIEW("Script")));
	TestEqual(TEXT("Mount of the engine transient package"), FString(GetOwnershipMountName(TEXTVIEW("/Engine/Transient"))), FString(TEXTVIEW("Engine")));

	TArray<FString> AskedPaths;
	auto AskProvider = [&AskedPaths](FStringView PackagePath) -> bool
	{
		AskedPaths.Emplace(PackagePath);
		return GetOwnershipMountName(PackagePath) == TEXTVIEW("MyProject");
	};

	FPackageOwnershipCache Cache;
	TestTrue(TEXT("A project package is owned"), Cache.IsOwned(TEXTVIEW("/MyProject/GameFeatureData"), AskProvider));
	TestTrue(TEXT("A project cell package is owned"), Cache.IsOwned(TEXTVIEW("/MyProject/Maps/Island/_Generated_/CELL"), AskProvider));
	TestTrue(TEXT("A project map package (converted source name) is owned"), Cache.IsOwned(TEXTVIEW("/MyProject/Maps/Island"), AskProvider));
	TestFalse(TEXT("A script package is not owned"), Cache.IsOwned(TEXTVIEW("/Script/Engine"), AskProvider));
	TestFalse(TEXT("The engine transient package is not owned"), Cache.IsOwned(TEXTVIEW("/Engine/Transient"), AskProvider));
	TestFalse(TEXT("A Fortnite package is not owned"), Cache.IsOwned(TEXTVIEW("/Game/Athena/Props/Wall"), AskProvider));
	TestFalse(TEXT("A second engine package reuses the engine answer"), Cache.IsOwned(TEXTVIEW("/Engine/EngineMaterials/Default"), AskProvider));

	TestEqual(TEXT("The provider is asked once per mount"), AskedPaths.Num(), 4);
	TestEqual(TEXT("Mounts asked"), Cache.GetNumMountsAsked(), 4);
	TestEqual(TEXT("Mounts owned"), Cache.GetNumMountsOwned(), 1);
	TestTrue(TEXT("The provider gets the first project package path, not the bare mount"), AskedPaths.Num() > 0 && AskedPaths[0] == TEXT("/MyProject/GameFeatureData"));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FObjectOwnershipRuntimePackageTest, GetTraceInsightsUnitTestBaseName() + TEXT("ObjectOwnershipRuntimePackage"), EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FObjectOwnershipRuntimePackageTest::RunTest(const FString& Parameters)
{
	using namespace UE::Insights::ObjectProfiler::ObjectOwnership;

	TestTrue(TEXT("/Engine/Transient"), IsRuntimeOnlyPackageName(TEXTVIEW("/Engine/Transient")));
	TestTrue(TEXT("/Transient"), IsRuntimeOnlyPackageName(TEXTVIEW("/Transient")));
	TestTrue(TEXT("/Transient/ThumbnailPreviewWorld"), IsRuntimeOnlyPackageName(TEXTVIEW("/Transient/ThumbnailPreviewWorld")));
	TestTrue(TEXT("/Temp/Untitled_1"), IsRuntimeOnlyPackageName(TEXTVIEW("/Temp/Untitled_1")));
	TestTrue(TEXT("/Memory/MainGrid_L0"), IsRuntimeOnlyPackageName(TEXTVIEW("/Memory/MainGrid_L0")));

	TestFalse(TEXT("/Engine/TransientX"), IsRuntimeOnlyPackageName(TEXTVIEW("/Engine/TransientX")));
	TestFalse(TEXT("/TransientX"), IsRuntimeOnlyPackageName(TEXTVIEW("/TransientX")));
	TestFalse(TEXT("/Game/Transient"), IsRuntimeOnlyPackageName(TEXTVIEW("/Game/Transient")));
	TestFalse(TEXT("/Engine/EngineMaterials"), IsRuntimeOnlyPackageName(TEXTVIEW("/Engine/EngineMaterials")));
	TestFalse(TEXT("/MyProject/Maps/Island"), IsRuntimeOnlyPackageName(TEXTVIEW("/MyProject/Maps/Island")));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FObjectOwnershipClassifyTest, GetTraceInsightsUnitTestBaseName() + TEXT("ObjectOwnershipClassify"), EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FObjectOwnershipClassifyTest::RunTest(const FString& Parameters)
{
	using namespace UE::Insights::ObjectProfiler::ObjectOwnership;

	// Shaped like a UEFN island snapshot: the island map (by its converted source name) and a streaming cell under the
	// project mount, the host Fortnite map, runtime-only packages, a script package, a gap and two broken outer chains.
	TArray<FObjectOwnershipInput> Objects;
	auto AddObject = [&Objects](uint32 OuterId, FStringView PackagePath, uint64 SummaryBytes, bool bIsValid = true)
	{
		FObjectOwnershipInput& Input = Objects.AddDefaulted_GetRef();
		Input.OuterId = OuterId;
		Input.PackagePath = PackagePath;
		Input.SummaryBytes = SummaryBytes;
		Input.bIsValid = bIsValid;
	};
	constexpr uint32 NoOuter = FObjectOwnershipInput::InvalidObjectId;
	AddObject(NoOuter, TEXTVIEW("/MyProject/MyProject2026"), 100);                // 0 island map package
	AddObject(0, FStringView(), 10);                                              // 1 World
	AddObject(1, FStringView(), 20);                                              // 2 PersistentLevel
	AddObject(2, FStringView(), 30);                                              // 3 actor
	AddObject(3, FStringView(), 40);                                              // 4 component
	AddObject(NoOuter, TEXTVIEW("/MyProject/MyProject2026/_Generated_/CELL1"), 5); // 5 cell package
	AddObject(5, FStringView(), 1000);                                            // 6 cell World
	AddObject(NoOuter, TEXTVIEW("/MyProject/GameFeatureData"), 0);                // 7
	AddObject(7, FStringView(), 1);                                               // 8
	AddObject(NoOuter, TEXTVIEW("/Engine/Transient"), 0);                         // 9
	AddObject(9, FStringView(), 200);                                             // 10 dynamic material
	AddObject(NoOuter, TEXTVIEW("/Transient/ThumbnailPreviewWorld"), 2);          // 11
	AddObject(11, FStringView(), 3);                                              // 12
	AddObject(NoOuter, TEXTVIEW("/Script/Engine"), 7);                            // 13
	AddObject(13, FStringView(), 8);                                              // 14 class
	AddObject(NoOuter, TEXTVIEW("/VKEdit/Maps/VKEdit_EmptyOcean"), 9);            // 15 host world package
	AddObject(15, FStringView(), 11);                                             // 16 player pawn
	AddObject(NoOuter, FStringView(), 999, false);                                // 17 gap
	AddObject(17, FStringView(), 13);                                             // 18 outer is the gap
	AddObject(1000, FStringView(), 17);                                           // 19 outer out of range

	TArray<FString> AskedPaths;
	const FObjectOwnershipResult Result = ClassifyObjects(Objects, [&AskedPaths](FStringView PackagePath) -> bool
		{
			AskedPaths.Emplace(PackagePath);
			return GetOwnershipMountName(PackagePath) == TEXTVIEW("MyProject");
		});

	if (!TestEqual(TEXT("One flag per object id"), Result.IsOwned.Num(), Objects.Num()))
	{
		return false;
	}
	for (int32 ObjectId = 0; ObjectId < Objects.Num(); ++ObjectId)
	{
		const bool bExpectedOwned = ObjectId <= 8;
		TestEqual(FString::Printf(TEXT("Object %d owned"), ObjectId), Result.IsOwned[ObjectId], bExpectedOwned);
	}

	TestEqual(TEXT("Owned packages"), Result.NumOwnedPackages, 3);
	TestEqual(TEXT("Owned objects"), Result.NumOwnedObjects, 9);
	TestEqual(TEXT("Mounts asked"), Result.NumMountsAsked, 5);
	TestEqual(TEXT("Mounts owned"), Result.NumMountsOwned, 1);
	TestEqual(TEXT("Provider calls"), AskedPaths.Num(), 5);
	TestTrue(TEXT("The provider gets the island map package path"), AskedPaths.Num() > 0 && AskedPaths[0] == TEXT("/MyProject/MyProject2026"));

	TestEqual(TEXT("Owned bytes"), int64(Result.OwnedBytes), int64(100 + 10 + 20 + 30 + 40 + 5 + 1000 + 0 + 1));
	TestEqual(TEXT("Runtime bytes"), int64(Result.RuntimeBytes), int64(0 + 200 + 2 + 3));
	TestEqual(TEXT("Other bytes"), int64(Result.OtherBytes), int64(7 + 8 + 9 + 11 + 13 + 17));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FObjectOwnershipSummaryBytesTest, GetTraceInsightsUnitTestBaseName() + TEXT("ObjectOwnershipSummaryBytes"), EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FObjectOwnershipSummaryBytesTest::RunTest(const FString& Parameters)
{
	using namespace UE::Insights::ObjectProfiler::ObjectOwnership;

	TestEqual(TEXT("Quick: a package counts its exclusive size"), int64(GetSummaryBytes(ESummarySize::Exclusive, false, 80, 0)), int64(80));
	TestEqual(TEXT("Quick: a top-level object counts its exclusive size"), int64(GetSummaryBytes(ESummarySize::Exclusive, true, 10, 100)), int64(10));
	TestEqual(TEXT("Detailed: a top-level object counts its total"), int64(GetSummaryBytes(ESummarySize::TopLevelTotal, true, 10, 100)), int64(100));
	TestEqual(TEXT("Detailed: a package counts nothing"), int64(GetSummaryBytes(ESummarySize::TopLevelTotal, false, 80, 0)), int64(0));
	TestEqual(TEXT("Detailed: a sub-object counts nothing"), int64(GetSummaryBytes(ESummarySize::TopLevelTotal, false, 20, 90)), int64(0));

	// A Detailed snapshot fed the way the widget feeds it: each bucket must be the sum of the top-level Totals, which is
	// what the Assets preset's All row adds, even where a Total doesn't match the sizes under it.
	struct FTestObject
	{
		uint32 OuterId;
		FStringView PackagePath;
		uint64 ExclusiveBytes;
		uint64 TotalBytes;
	};
	constexpr uint32 NoOuter = FObjectOwnershipInput::InvalidObjectId;
	const FTestObject TestObjects[] =
	{
		{ NoOuter, TEXTVIEW("/MyProject/MyProject2026"), 80, 0 },  // 0 island map package
		{ 0, FStringView(), 10, 150 },                             // 1 World, Total above its subtree (garbage children)
		{ 1, FStringView(), 20, 90 },                              // 2 PersistentLevel
		{ 2, FStringView(), 70, 70 },                              // 3 actor
		{ NoOuter, TEXTVIEW("/Engine/Transient"), 80, 0 },         // 4
		{ 4, FStringView(), 200, 200 },                            // 5 dynamic material
		{ NoOuter, TEXTVIEW("/Script/ReplicationGraph"), 80, 0 },  // 6
		{ 6, FStringView(), 0, 0 },                                // 7 class default object, Total below its subtree
		{ 7, FStringView(), 5, 5 },                                // 8 its sub-object
	};

	TArray<FObjectOwnershipInput> Inputs;
	for (const FTestObject& TestObject : TestObjects)
	{
		const bool bIsTopLevel = TestObject.OuterId != NoOuter && TestObjects[TestObject.OuterId].OuterId == NoOuter;
		FObjectOwnershipInput& Input = Inputs.AddDefaulted_GetRef();
		Input.bIsValid = true;
		Input.OuterId = TestObject.OuterId;
		Input.PackagePath = TestObject.PackagePath;
		Input.SummaryBytes = GetSummaryBytes(ESummarySize::TopLevelTotal, bIsTopLevel, TestObject.ExclusiveBytes, TestObject.TotalBytes);
	}

	const FObjectOwnershipResult Result = ClassifyObjects(Inputs, [](FStringView PackagePath) -> bool
		{
			return GetOwnershipMountName(PackagePath) == TEXTVIEW("MyProject");
		});

	TestEqual(TEXT("Owned bytes are the island World's Total"), int64(Result.OwnedBytes), int64(150));
	TestEqual(TEXT("Runtime bytes"), int64(Result.RuntimeBytes), int64(200));
	TestEqual(TEXT("Other bytes are the class default object's Total"), int64(Result.OtherBytes), int64(0));
	TestEqual(TEXT("Ownership doesn't depend on the sizes"), Result.NumOwnedObjects, 4);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FObjectOwnershipShowOnlyTest, GetTraceInsightsUnitTestBaseName() + TEXT("ObjectOwnershipShowOnly"), EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FObjectOwnershipShowOnlyTest::RunTest(const FString& Parameters)
{
	using namespace UE::Insights::ObjectProfiler::ObjectOwnership;

	auto TestFlags = [this](const TCHAR* What, const FShowOnlyFilterFlags& Flags, bool bHideExternal, bool bHideNoReferencingActors, bool bHideSubObjects)
	{
		TestEqual(FString(What) + TEXT(": Hide External"), Flags.bHideObjectsExternalToProject, bHideExternal);
		TestEqual(FString(What) + TEXT(": Hide No Referencing Actors"), Flags.bHideObjectsWithZeroReferencingActors, bHideNoReferencingActors);
		TestEqual(FString(What) + TEXT(": Hide Sub-Objects"), Flags.bHideSubObjects, bHideSubObjects);
	};

	// Both filters on, then off in the order they were turned on: the UEFN defaults come back.
	{
		FShowOnlyFilterFlags Flags{ true, true, true };
		FSavedShowOnlyFilterFlags Saved;
		ApplyShowOnlyTransition(true, false, true, true, Flags, Saved);
		TestFlags(TEXT("Persistent on"), Flags, false, false, false);
		ApplyShowOnlyTransition(true, true, true, true, Flags, Saved);
		TestFlags(TEXT("Scene Graph on"), Flags, false, false, false);
		TestTrue(TEXT("The second filter doesn't overwrite the saved values"), Saved.bIsSaved && Saved.bHideObjectsExternalToProject && Saved.bHideObjectsWithZeroReferencingActors);
		ApplyShowOnlyTransition(false, true, true, true, Flags, Saved);
		TestFlags(TEXT("Persistent off, Scene Graph still on"), Flags, false, false, false);
		ApplyShowOnlyTransition(false, true, false, true, Flags, Saved);
		TestFlags(TEXT("Scene Graph off"), Flags, true, true, true);
		TestFalse(TEXT("The saved values are forgotten"), Saved.bIsSaved);
	}

	// The table writes a user's Hide No Referencing Actors change into the saved values while a Show-only filter is on.
	auto UserSetsHideNoReferencingActors = [](bool bHide, FShowOnlyFilterFlags& Flags, FSavedShowOnlyFilterFlags& Saved)
	{
		Flags.bHideObjectsWithZeroReferencingActors = bHide;
		if (Saved.bIsSaved)
		{
			Saved.bHideObjectsWithZeroReferencingActors = bHide;
		}
	};

	// Hide No Referencing Actors was off, the user turns it on while both filters are on: it stays on.
	{
		FShowOnlyFilterFlags Flags{ true, false, true };
		FSavedShowOnlyFilterFlags Saved;
		ApplyShowOnlyTransition(true, false, true, true, Flags, Saved);
		ApplyShowOnlyTransition(true, true, true, true, Flags, Saved);
		UserSetsHideNoReferencingActors(true, Flags, Saved);
		ApplyShowOnlyTransition(false, true, true, true, Flags, Saved);
		TestFlags(TEXT("One of two off keeps the user's choice"), Flags, false, true, false);
		ApplyShowOnlyTransition(false, true, false, false, Flags, Saved);
		TestFlags(TEXT("Last off after switching to a Quick snapshot"), Flags, true, true, false);
	}

	// The snapshot became Detailed while a filter was on: sub-objects are hidden again.
	{
		FShowOnlyFilterFlags Flags{ true, true, false };
		FSavedShowOnlyFilterFlags Saved;
		ApplyShowOnlyTransition(true, false, true, false, Flags, Saved);
		ApplyShowOnlyTransition(false, true, false, true, Flags, Saved);
		TestFlags(TEXT("Quick to Detailed"), Flags, true, true, true);
	}

	// Turned back on while the first filter was on, then a second filter clears it: it still comes back at the end.
	{
		FShowOnlyFilterFlags Flags{ true, false, true };
		FSavedShowOnlyFilterFlags Saved;
		ApplyShowOnlyTransition(true, false, true, true, Flags, Saved);
		UserSetsHideNoReferencingActors(true, Flags, Saved);
		ApplyShowOnlyTransition(true, true, true, true, Flags, Saved);
		TestFlags(TEXT("Second filter on clears it for now"), Flags, false, false, false);
		ApplyShowOnlyTransition(false, true, true, true, Flags, Saved);
		ApplyShowOnlyTransition(false, true, false, true, Flags, Saved);
		TestFlags(TEXT("Both off keeps the user's re-enable"), Flags, true, true, true);
	}

	// The user turns Hide No Referencing Actors on and off again while a filter is on: the last choice (off) wins.
	{
		FShowOnlyFilterFlags Flags{ true, true, true };
		FSavedShowOnlyFilterFlags Saved;
		ApplyShowOnlyTransition(true, false, true, true, Flags, Saved);
		UserSetsHideNoReferencingActors(true, Flags, Saved);
		UserSetsHideNoReferencingActors(false, Flags, Saved);
		ApplyShowOnlyTransition(false, true, false, true, Flags, Saved);
		TestFlags(TEXT("Explicit off during the filter"), Flags, true, false, true);
	}

	// Full Insights (no preset rule): the user's own "Hide sub-objects" choice survives.
	{
		FShowOnlyFilterFlags Flags{ false, false, true };
		FSavedShowOnlyFilterFlags Saved;
		ApplyShowOnlyTransition(true, false, true, TOptional<bool>(), Flags, Saved);
		Flags.bHideSubObjects = true;
		ApplyShowOnlyTransition(false, true, false, TOptional<bool>(), Flags, Saved);
		TestFlags(TEXT("Checked while the filter was on"), Flags, false, false, true);

		Flags.bHideSubObjects = false;
		ApplyShowOnlyTransition(true, false, true, TOptional<bool>(), Flags, Saved);
		ApplyShowOnlyTransition(false, true, false, TOptional<bool>(), Flags, Saved);
		TestFlags(TEXT("Unchecked before the filter"), Flags, false, false, false);
	}

	// Nothing was on and nothing is on: no change.
	{
		FShowOnlyFilterFlags Flags{ true, false, false };
		FSavedShowOnlyFilterFlags Saved;
		ApplyShowOnlyTransition(false, false, false, true, Flags, Saved);
		TestFlags(TEXT("Off to off"), Flags, true, false, false);
		TestFalse(TEXT("Off to off saves nothing"), Saved.bIsSaved);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FObjectOwnershipFiltersTest, GetTraceInsightsUnitTestBaseName() + TEXT("ObjectOwnershipFilters"), EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::SmokeFilter)

bool FObjectOwnershipFiltersTest::RunTest(const FString& Parameters)
{
	using namespace UE::Insights::ObjectProfiler::ObjectOwnership;

	TestTrue(TEXT("Owned objects skip the referencing-actor filter"), IsExemptFromReferencingActorsFilter(true, true));
	TestFalse(TEXT("External objects don't"), IsExemptFromReferencingActorsFilter(true, false));
	TestFalse(TEXT("Without package ownership nothing is exempt"), IsExemptFromReferencingActorsFilter(false, true));
	TestFalse(TEXT("Without package ownership, external objects aren't exempt either"), IsExemptFromReferencingActorsFilter(false, false));

	auto Banner = [](bool bAllRowsFilteredOut, bool bUsePackageOwnership, bool bHideExternal, bool bHideNoReferencingActors, bool bShowOnlySceneGraph, bool bShowOnlyPersistentLevel, int32 NumOwnedObjects)
	{
		FBannerInputs Inputs;
		Inputs.bAllRowsFilteredOut = bAllRowsFilteredOut;
		Inputs.bUsePackageOwnership = bUsePackageOwnership;
		Inputs.bHideObjectsExternalToProject = bHideExternal;
		Inputs.bHideObjectsWithZeroReferencingActors = bHideNoReferencingActors;
		Inputs.bShowOnlySceneGraphObjects = bShowOnlySceneGraph;
		Inputs.bShowOnlyPersistentLevelObjects = bShowOnlyPersistentLevel;
		Inputs.NumOwnedObjects = NumOwnedObjects;
		return int32(ChooseBanner(Inputs));
	};

	TestEqual(TEXT("Rows to show"), Banner(false, true, true, true, false, false, 0), int32(EObjectTableBanner::Default));
	TestEqual(TEXT("Nothing owned"), Banner(true, true, true, true, false, false, 0), int32(EObjectTableBanner::NoProjectObjects));
	TestEqual(TEXT("Owned objects filtered out"), Banner(true, true, true, true, false, false, 9), int32(EObjectTableBanner::ProjectObjectsFilteredOut));
	TestEqual(TEXT("Package ownership off keeps the old banner"), Banner(true, false, true, true, false, false, 0), int32(EObjectTableBanner::ExternalObjectsFilteredOut));
	TestEqual(TEXT("Scene Graph only"), Banner(true, true, false, false, true, false, 9), int32(EObjectTableBanner::NoSceneGraphObjects));
	TestEqual(TEXT("Persistent Level only"), Banner(true, true, false, false, false, true, 9), int32(EObjectTableBanner::NoPersistentLevelObjects));
	TestEqual(TEXT("Referencing actors filter emptied the view"), Banner(true, true, false, true, false, false, 0), int32(EObjectTableBanner::ReferencingActorsFilteredOut));
	TestEqual(TEXT("Owned objects are exempt, so another filter emptied the view"), Banner(true, true, false, true, false, false, 9), int32(EObjectTableBanner::ProjectObjectsFilteredOut));
	TestEqual(TEXT("Package ownership off, referencing actors filter on"), Banner(true, false, false, true, false, false, 0), int32(EObjectTableBanner::Default));

	return true;
}

} //namespace UE::Insights::Automation

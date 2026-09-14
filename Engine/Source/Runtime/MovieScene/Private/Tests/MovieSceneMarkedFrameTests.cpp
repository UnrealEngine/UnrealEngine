// Copyright Epic Games, Inc. All Rights Reserved.

#include "Containers/Array.h"
#include "EventHandlers/ISequenceDataEventHandler.h"
#include "EventHandlers/MovieSceneDataEventContainer.h"
#include "Math/Range.h"
#include "Misc/AutomationTest.h"
#include "Misc/FrameRate.h"
#include "MovieScene.h"
#include "MovieSceneMarkedFrame.h"
#include "Serialization/CustomVersion.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "Tests/MovieSceneTestObjects.h"
#include "UObject/Package.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "UObject/UnrealType.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneMarkedFrameRangeTest
	, "System.Engine.Sequencer.MarkedFrames.Range"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMovieSceneMarkedFrameRangeTest::RunTest(const FString& InParameters)
{
	UMovieScene* const MovieScene = NewObject<UMovieScene>(GetTransientPackage());
	const int32 RangeIndex = MovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(10, 20));

	TestEqual(TEXT("Range contains its start")
		, MovieScene->FindMarkedFrameRangeContainingFrame(10), RangeIndex);
	TestEqual(TEXT("Range contains its final included frame")
		, MovieScene->FindMarkedFrameRangeContainingFrame(19), RangeIndex);
	TestEqual(TEXT("Range excludes its end")
		, MovieScene->FindMarkedFrameRangeContainingFrame(20), INDEX_NONE);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneMarkedFrameLookupTest
	, "System.Engine.Sequencer.MarkedFrames.Lookup"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMovieSceneMarkedFrameLookupTest::RunTest(const FString& InParameters)
{
	UMovieScene* const RangeMovieScene = NewObject<UMovieScene>(GetTransientPackage());
	const int32 RangeIndex = RangeMovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(10, 20));

	TestEqual(TEXT("General lookup finds a range by its start frame")
		, RangeMovieScene->FindMarkedFrameByFrameNumber(10), RangeIndex);
	TestEqual(TEXT("Single-frame lookup does not return a range")
		, RangeMovieScene->FindSingleMarkedFrame(10), INDEX_NONE);
	TestEqual(TEXT("Range-start lookup finds a range by its start frame")
		, RangeMovieScene->FindMarkedFrameRangeByStartFrame(10), RangeIndex);
	TestEqual(TEXT("Range-start lookup misses a frame inside the range")
		, RangeMovieScene->FindMarkedFrameRangeByStartFrame(11), INDEX_NONE);

	UMovieScene* const SingleMovieScene = NewObject<UMovieScene>(GetTransientPackage());
	const int32 SingleIndex = SingleMovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(10));

	TestEqual(TEXT("General lookup finds a single-frame mark")
		, SingleMovieScene->FindMarkedFrameByFrameNumber(10), SingleIndex);
	TestEqual(TEXT("Single-frame lookup finds a single-frame mark")
		, SingleMovieScene->FindSingleMarkedFrame(10), SingleIndex);
	TestEqual(TEXT("Single-frame lookup misses a frame away from a single mark")
		, SingleMovieScene->FindSingleMarkedFrame(11), INDEX_NONE);
	TestEqual(TEXT("Range-start lookup does not return a single-frame mark")
		, SingleMovieScene->FindMarkedFrameRangeByStartFrame(10), INDEX_NONE);

	UMovieScene* const MixedMovieScene = NewObject<UMovieScene>(GetTransientPackage());
	// The single mark is added first because each add re-sorts (equal starts tie-break by end frame
	// ascending), which would move the range off its returned index
	const int32 MixedSingleIndex = MixedMovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(10));
	const int32 MixedRangeIndex = MixedMovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(10, 20));

	TestEqual(TEXT("Single-frame lookup finds the single mark when a range shares its start frame")
		, MixedMovieScene->FindSingleMarkedFrame(10), MixedSingleIndex);
	TestEqual(TEXT("Range-start lookup finds the range when a single mark shares its start frame")
		, MixedMovieScene->FindMarkedFrameRangeByStartFrame(10), MixedRangeIndex);

	UMovieScene* const TiedMovieScene = NewObject<UMovieScene>(GetTransientPackage());
	// The longer range is added first so the assertion genuinely pins the equal-start tie-break. With
	// insertion order matching the sort order, a lost end-frame tie-break would go undetected.
	TiedMovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(10, 40));
	const int32 ShortRangeIndex = TiedMovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(10, 20));

	TestEqual(TEXT("Range-start lookup resolves ranges sharing a start frame to the shortest")
		, TiedMovieScene->FindMarkedFrameRangeByStartFrame(10), ShortRangeIndex);

	UMovieScene* const FirstRangeMovieScene = NewObject<UMovieScene>(GetTransientPackage());
	const int32 LoneSingleIndex = FirstRangeMovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(5));
	const int32 EarlyRangeIndex = FirstRangeMovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(10, 20));
	const int32 LateRangeIndex = FirstRangeMovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(30, 40));

	FMovieSceneMarkedFrame FoundMarkedFrame;
	TestFalse(TEXT("First-range lookup misses when no given index is a range")
		, FirstRangeMovieScene->FindFirstMarkedFrameRange({ LoneSingleIndex }, FoundMarkedFrame));
	TestFalse(TEXT("First-range lookup misses on empty input")
		, FirstRangeMovieScene->FindFirstMarkedFrameRange({}, FoundMarkedFrame));

	TestTrue(TEXT("First-range lookup skips invalid indices and single marks")
		, FirstRangeMovieScene->FindFirstMarkedFrameRange({ 99, INDEX_NONE, LoneSingleIndex, EarlyRangeIndex }, FoundMarkedFrame));
	TestEqual(TEXT("First-range lookup returned the first range after the skips")
		, FoundMarkedFrame.GetStartFrame(), FFrameNumber(10));

	TestTrue(TEXT("First-range lookup follows the input order, not the array order")
		, FirstRangeMovieScene->FindFirstMarkedFrameRange({ LateRangeIndex, EarlyRangeIndex }, FoundMarkedFrame));
	TestEqual(TEXT("First-range lookup returned the range listed first")
		, FoundMarkedFrame.GetStartFrame(), FFrameNumber(30));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneMarkedFrameSortTest
	, "System.Engine.Sequencer.MarkedFrames.Sort"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMovieSceneMarkedFrameSortTest::RunTest(const FString& InParameters)
{
	UMovieScene* const RemapMovieScene = NewObject<UMovieScene>(GetTransientPackage());

	RemapMovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(10));
	RemapMovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(20));
	RemapMovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(30));

	TArray<int32> MarkedFrameIndices { 0, 2, INDEX_NONE };

	RemapMovieScene->SetMarkedFrame(0, 40, 40);
	RemapMovieScene->SortMarkedFramesAndRemapIndices(MarkedFrameIndices);

	TestEqual(TEXT("Moved mark index is remapped"), MarkedFrameIndices[0], 2);
	TestEqual(TEXT("Unchanged mark index is remapped"), MarkedFrameIndices[1], 1);
	TestEqual(TEXT("Invalid mark index remains invalid"), MarkedFrameIndices[2], INDEX_NONE);

	UMovieScene* const StableMovieScene = NewObject<UMovieScene>(GetTransientPackage());

	FMovieSceneMarkedFrame FirstMark(10);
	FirstMark.Label = TEXT("Same");

	FMovieSceneMarkedFrame SecondMark(10);
	SecondMark.Label = TEXT("Same");
	SecondMark.bIsDeterminismFence = true;

	FMovieSceneMarkedFrame ThirdMark(10);
	ThirdMark.Label = TEXT("Same");
	ThirdMark.bIsDeterminismFence = true;
	ThirdMark.bIsInclusiveTime = true;

	StableMovieScene->AddMarkedFrame(FirstMark);
	StableMovieScene->AddMarkedFrame(SecondMark);
	StableMovieScene->AddMarkedFrame(ThirdMark);

	StableMovieScene->DeleteMarkedFrame(2);
	StableMovieScene->DeleteMarkedFrame(0);

	const TArray<FMovieSceneMarkedFrame>& StableMarkedFrames = StableMovieScene->GetMarkedFrames();
	TestEqual(TEXT("One equivalent mark remains"), StableMarkedFrames.Num(), 1);
	if (StableMarkedFrames.Num() == 1)
	{
		const FMovieSceneMarkedFrame& RemainingMark = StableMarkedFrames[0];
		TestTrue(TEXT("Stable sorting preserves the expected equivalent mark"), RemainingMark.bIsDeterminismFence);
		TestFalse(TEXT("Stable sorting preserves equivalent-mark order"), RemainingMark.bIsInclusiveTime);
	}

	UMovieScene* const TiebreakMovieScene = NewObject<UMovieScene>(GetTransientPackage());
	TiebreakMovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(10, 40));
	TiebreakMovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(10, 20));
	TiebreakMovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(5));

	const TArray<FMovieSceneMarkedFrame>& TiebreakMarkedFrames = TiebreakMovieScene->GetMarkedFrames();
	TestEqual(TEXT("All tiebreak marks are present"), TiebreakMarkedFrames.Num(), 3);
	if (TiebreakMarkedFrames.Num() == 3)
	{
		TestEqual(TEXT("Marks sort by start frame first"), TiebreakMarkedFrames[0].GetStartFrame(), FFrameNumber(5));
		TestEqual(TEXT("Equal starts sort by end frame"), TiebreakMarkedFrames[1].GetEndFrame(), FFrameNumber(20));
		TestEqual(TEXT("Equal starts keep the later end last"), TiebreakMarkedFrames[2].GetEndFrame(), FFrameNumber(40));
	}
	TestTrue(TEXT("The sort checker accepts the tiebroken order"), TiebreakMovieScene->AreMarkedFramesSorted());

	TiebreakMovieScene->SetMarkedFrame(1, FFrameNumber(10), FFrameNumber(90));
	TestFalse(TEXT("The sort checker rejects an equal-start end-frame inversion"), TiebreakMovieScene->AreMarkedFramesSorted());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneMarkedFrameContainmentTest
	, "System.Engine.Sequencer.MarkedFrames.Containment"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMovieSceneMarkedFrameContainmentTest::RunTest(const FString& InParameters)
{
	const FMovieSceneMarkedFrame RangeMark(10, 20);

	TestTrue(TEXT("Range contains its start"), RangeMark.ContainsFrame(10));
	TestTrue(TEXT("Range contains its final included frame"), RangeMark.ContainsFrame(19));
	TestFalse(TEXT("Range excludes its end by default"), RangeMark.ContainsFrame(20));
	TestTrue(TEXT("Range includes its end when asked"), RangeMark.ContainsFrame(20, /*bInInclusiveEnd=*/true));
	TestFalse(TEXT("Range excludes frames before its start"), RangeMark.ContainsFrame(9));

	const FMovieSceneMarkedFrame SingleMark(10);
	TestFalse(TEXT("A single-frame mark contains no frames"), SingleMark.ContainsFrame(10));

	TestTrue(TEXT("Range overlaps a range crossing it"), RangeMark.OverlapsRange(TRange<FFrameNumber>(15, 25)));
	TestFalse(TEXT("Range does not overlap a range starting at its exclusive end"), RangeMark.OverlapsRange(TRange<FFrameNumber>(20, 30)));
	TestTrue(TEXT("Single-frame mark overlaps a range containing its frame"), SingleMark.OverlapsRange(TRange<FFrameNumber>(5, 15)));
	TestFalse(TEXT("Single-frame mark does not overlap a range ending exclusively at its frame"), SingleMark.OverlapsRange(TRange<FFrameNumber>(0, 10)));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneMarkedFrameRepairTest
	, "System.Engine.Sequencer.MarkedFrames.Repair"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMovieSceneMarkedFrameRepairTest::RunTest(const FString& InParameters)
{
	// Hostile bounds only arrive via serialization of hand-edited or externally generated assets, so
	// corrupt the private Range through the property system the way a serializer would
	const FStructProperty* const RangeProperty = CastFieldChecked<FStructProperty>(
		FMovieSceneMarkedFrame::StaticStruct()->FindPropertyByName(TEXT("Range")));

	FMovieSceneMarkedFrame OpenUpperMark(10, 20);
	RangeProperty->ContainerPtrToValuePtr<FMovieSceneFrameRange>(&OpenUpperMark)->Value = TRange<FFrameNumber>::AtLeast(10);
	OpenUpperMark.RepairRange();
	TestEqual(TEXT("Open upper bound keeps the lower bound's start frame"), OpenUpperMark.GetStartFrame(), FFrameNumber(10));
	TestEqual(TEXT("Open upper bound falls back to the lower bound's frame"), OpenUpperMark.GetEndFrame(), FFrameNumber(10));

	FMovieSceneMarkedFrame AllOpenMark(10, 20);
	RangeProperty->ContainerPtrToValuePtr<FMovieSceneFrameRange>(&AllOpenMark)->Value = TRange<FFrameNumber>::All();
	AllOpenMark.RepairRange();
	TestEqual(TEXT("Fully open bounds fall back to frame zero"), AllOpenMark.GetStartFrame(), FFrameNumber(0));
	TestEqual(TEXT("Fully open bounds fall back to a single mark at frame zero"), AllOpenMark.GetEndFrame(), FFrameNumber(0));
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	TestEqual(TEXT("RepairRange refreshes the legacy mirror to the repaired start frame"), AllOpenMark.FrameNumber, FFrameNumber(0));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	// PostSerialize repairs an inverted-but-closed range on load and must leave a legacy (unserialized)
	// range untouched so the migration sentinel still reports false
	// A loading archive with no versions set reports every currently registered version, so the pre-range
	// version has to be set explicitly to exercise the legacy path
	TArray<uint8> EmptyBytes;
	FMemoryReader LoadingArchive(EmptyBytes);
	LoadingArchive.SetCustomVersion(FUE5MainStreamObjectVersion::GUID
		, FUE5MainStreamObjectVersion::MarkedFrameRangeAdded - 1
		, TEXT("UE5-Main"));

	FMovieSceneMarkedFrame InvertedMark(10, 20);
	RangeProperty->ContainerPtrToValuePtr<FMovieSceneFrameRange>(&InvertedMark)->Value =
		TRange<FFrameNumber>(TRangeBound<FFrameNumber>::Inclusive(20), TRangeBound<FFrameNumber>::Exclusive(10));
	InvertedMark.PostSerialize(LoadingArchive);
	TestEqual(TEXT("Inverted serialized range start is repaired"), InvertedMark.GetStartFrame(), FFrameNumber(10));
	TestEqual(TEXT("Inverted serialized range end is repaired"), InvertedMark.GetEndFrame(), FFrameNumber(20));

	// In pre-range data, a diverged mirror is a legacy FrameNumber delta
	// applied over an archetype-inherited canonical range, so the saved FrameNumber wins and the
	// range translates rigidly onto it
	FMovieSceneMarkedFrame DivergedMirrorMark(10, 20);
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	DivergedMirrorMark.FrameNumber = 99;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	DivergedMirrorMark.PostSerialize(LoadingArchive);
	TestEqual(TEXT("Diverged mirror moves the range start to the saved FrameNumber"), DivergedMirrorMark.GetStartFrame(), FFrameNumber(99));
	TestEqual(TEXT("Diverged mirror preserves the range duration"), DivergedMirrorMark.GetEndFrame(), FFrameNumber(109));
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	TestEqual(TEXT("Diverged mirror keeps the saved FrameNumber"), DivergedMirrorMark.FrameNumber, FFrameNumber(99));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FMovieSceneMarkedFrame LegacyMark;
	LegacyMark.FrameNumber = 35;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	LegacyMark.PostSerialize(LoadingArchive);
	TestTrue(TEXT("PostSerialize migrates an unserialized legacy mark"), LegacyMark.HasSerializedRange());
	TestEqual(TEXT("PostSerialize places a legacy mark at its FrameNumber"), LegacyMark.GetStartFrame(), FFrameNumber(35));

	// In data saved since MarkedFrameRangeAdded, the serialized range is authoritative and a diverged
	// mirror is only a stale reflection-write artifact, so the range is kept and the mirror re-synced
	TArray<uint8> NewFormatBytes;
	FMemoryReader NewFormatArchive(NewFormatBytes);
	NewFormatArchive.SetCustomVersion(FUE5MainStreamObjectVersion::GUID, FUE5MainStreamObjectVersion::MarkedFrameRangeAdded, TEXT("UE5-Main"));

	FMovieSceneMarkedFrame ReflectionWrittenMark(10, 20);
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	ReflectionWrittenMark.FrameNumber = 99;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS
	ReflectionWrittenMark.PostSerialize(NewFormatArchive);
	TestEqual(TEXT("New-format diverged mirror keeps the serialized range start"), ReflectionWrittenMark.GetStartFrame(), FFrameNumber(10));
	TestEqual(TEXT("New-format diverged mirror keeps the serialized range end"), ReflectionWrittenMark.GetEndFrame(), FFrameNumber(20));
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	TestEqual(TEXT("New-format diverged mirror is re-synced to the range start"), ReflectionWrittenMark.FrameNumber, FFrameNumber(10));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	// A single-frame mark must store a NON-empty range (inclusive [S, S], not exclusive [S, S)). All
	// empty TRanges compare equal, so an empty shape would let per-member delta serialization against
	// an archetype skip the Range or its FrameNumber mirror independently and diverge the two on load.
	FMovieSceneMarkedFrame FirstSingleMark(10);
	FMovieSceneMarkedFrame SecondSingleMark(30);
	const FMovieSceneFrameRange* const FirstSingleRange = RangeProperty->ContainerPtrToValuePtr<FMovieSceneFrameRange>(&FirstSingleMark);
	const FMovieSceneFrameRange* const SecondSingleRange = RangeProperty->ContainerPtrToValuePtr<FMovieSceneFrameRange>(&SecondSingleMark);
	TestFalse(TEXT("A single-frame mark stores a non-empty range"), FirstSingleRange->Value.IsEmpty());
	TestNotEqual(TEXT("Distinct single-frame marks store unequal ranges"), FirstSingleRange->Value, SecondSingleRange->Value);

	FMovieSceneMarkedFrame TransformedMark(10, 20);
	TransformedMark.TransformFrames(FFrameRate(30, 1), FFrameRate(60, 1));
	TestEqual(TEXT("Transformed range start"), TransformedMark.GetStartFrame(), FFrameNumber(20));
	TestEqual(TEXT("Transformed range end"), TransformedMark.GetEndFrame(), FFrameNumber(40));

	FMovieSceneMarkedFrame RoundedMark(11, 21);
	RoundedMark.TransformFrames(FFrameRate(30, 1), FFrameRate(24, 1));
	TestEqual(TEXT("Transformed start rounds to nearest frame"), RoundedMark.GetStartFrame(), FFrameNumber(9));
	TestEqual(TEXT("Transformed end rounds to nearest frame"), RoundedMark.GetEndFrame(), FFrameNumber(17));

	// Both bounds round to frame 0 at 1 fps, which must not collapse the range
	FMovieSceneMarkedFrame CollapsingMark(10, 11);
	CollapsingMark.TransformFrames(FFrameRate(30, 1), FFrameRate(1, 1));
	TestEqual(TEXT("Collapsing transform keeps the rounded start"), CollapsingMark.GetStartFrame(), FFrameNumber(0));
	TestEqual(TEXT("Collapsing transform keeps the range one frame wide"), CollapsingMark.GetEndFrame(), FFrameNumber(1));

	FMovieSceneMarkedFrame CollapsingSingleMark(10);
	CollapsingSingleMark.TransformFrames(FFrameRate(30, 1), FFrameRate(1, 1));
	TestFalse(TEXT("A transformed single-frame mark never widens"), CollapsingSingleMark.IsRange());

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneMarkedFrameSerializationTest
	, "System.Engine.Sequencer.MarkedFrames.Serialization"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMovieSceneMarkedFrameSerializationTest::RunTest(const FString& InParameters)
{
	UScriptStruct* const MarkedFrameStruct = FMovieSceneMarkedFrame::StaticStruct();

	// A reflection write leaves the deprecated mirror stale, which only the custom version distinguishes
	// from a legacy FrameNumber delta
	FMovieSceneMarkedFrame SavedMark(10, 20);
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	SavedMark.FrameNumber = 99;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	TArray<uint8> SavedBytes;
	FMemoryWriter SavingArchive(SavedBytes);
	MarkedFrameStruct->SerializeItem(SavingArchive, &SavedMark, /*Defaults=*/nullptr);

	// Saving must record the version even with no UMovieScene in the archive, or a package holding only
	// marks (a Blueprint variable, a data asset) would load them through the legacy FrameNumber path
	const FCustomVersion* const SavedVersion = SavingArchive.GetCustomVersions().GetVersion(FUE5MainStreamObjectVersion::GUID);
	TestTrue(TEXT("Saving a mark records the marked frame range version")
		, SavedVersion && SavedVersion->Version >= FUE5MainStreamObjectVersion::MarkedFrameRangeAdded);

	// A package summary carries only the versions its save registered, which is what the load-time gate reads
	FMemoryReader LoadingArchive(SavedBytes);
	LoadingArchive.SetCustomVersions(SavingArchive.GetCustomVersions());

	FMovieSceneMarkedFrame LoadedMark;
	MarkedFrameStruct->SerializeItem(LoadingArchive, &LoadedMark, /*Defaults=*/nullptr);
	TestEqual(TEXT("Round-tripped range keeps its start frame"), LoadedMark.GetStartFrame(), FFrameNumber(10));
	TestEqual(TEXT("Round-tripped range keeps its end frame"), LoadedMark.GetEndFrame(), FFrameNumber(20));
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	TestEqual(TEXT("Round-tripped mark re-syncs the stale mirror"), LoadedMark.FrameNumber, FFrameNumber(10));
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneMarkedFrameMigrationTest
	, "System.Engine.Sequencer.MarkedFrames.Migration"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMovieSceneMarkedFrameMigrationTest::RunTest(const FString& InParameters)
{
	// A mark saved before marked frame ranges existed deserializes with FrameNumber set and Range never
	// written to the archive (TRange::Empty(), see HasSerializedRange), which is exactly the state a
	// default-constructed mark holds
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FMovieSceneMarkedFrame LateLegacyMark;
	LateLegacyMark.FrameNumber = 30;
	LateLegacyMark.Label = TEXT("A");

	FMovieSceneMarkedFrame EarlyLegacyMark;
	EarlyLegacyMark.FrameNumber = 15;
	EarlyLegacyMark.Label = TEXT("B");
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	TestFalse(TEXT("Legacy mark reads as not yet migrated"), LateLegacyMark.HasSerializedRange());

	UMovieScene* const MovieScene = NewObject<UMovieScene>(GetTransientPackage());

	// Inject directly because AddMarkedFrame now migrates legacy marks eagerly, and this test needs the
	// pre-PostLoad serialized state (Range never written) to reach the array intact
	const FArrayProperty* const MarkedFramesProperty = CastFieldChecked<FArrayProperty>(
		UMovieScene::StaticClass()->FindPropertyByName(TEXT("MarkedFrames")));
	TArray<FMovieSceneMarkedFrame>* const RawMarkedFrames =
		MarkedFramesProperty->ContainerPtrToValuePtr<TArray<FMovieSceneMarkedFrame>>(MovieScene);
	RawMarkedFrames->Add(LateLegacyMark);
	RawMarkedFrames->Add(EarlyLegacyMark);

	MovieScene->PostLoad();

	const TArray<FMovieSceneMarkedFrame>& MarkedFrames = MovieScene->GetMarkedFrames();
	TestEqual(TEXT("Both marks survive migration"), MarkedFrames.Num(), 2);
	if (MarkedFrames.Num() == 2)
	{
		const FMovieSceneMarkedFrame& FirstMark = MarkedFrames[0];
		TestTrue(TEXT("Migrated mark has a serialized range"), FirstMark.HasSerializedRange());
		TestEqual(TEXT("Marks are sorted by their migrated time, not label")
			, FirstMark.GetStartFrame(), FFrameNumber(15));
		TestEqual(TEXT("Migrated mark keeps its legacy frame as a single-frame mark")
			, FirstMark.GetEndFrame(), FFrameNumber(15));
		TestFalse(TEXT("Migrated single-frame mark is not a range"), FirstMark.IsRange());
	}

	// A mark whose Range was genuinely serialized must not be re-migrated from the FrameNumber mirror
	// by canonicalization or PostLoad - load-time divergence repair lives in PostSerialize instead
	FMovieSceneMarkedFrame RangedMark(10, 20);
	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	RangedMark.FrameNumber = 99;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	UMovieScene* const SentinelMovieScene = NewObject<UMovieScene>(GetTransientPackage());
	SentinelMovieScene->AddMarkedFrame(RangedMark);
	SentinelMovieScene->PostLoad();

	const TArray<FMovieSceneMarkedFrame>& SentinelMarkedFrames = SentinelMovieScene->GetMarkedFrames();
	TestEqual(TEXT("Ranged mark survives PostLoad"), SentinelMarkedFrames.Num(), 1);
	if (SentinelMarkedFrames.Num() == 1)
	{
		TestEqual(TEXT("Serialized range start is not re-migrated from the FrameNumber mirror")
			, SentinelMarkedFrames[0].GetStartFrame(), FFrameNumber(10));
		TestEqual(TEXT("Serialized range keeps its end frame")
			, SentinelMarkedFrames[0].GetEndFrame(), FFrameNumber(20));
	}

	PRAGMA_DISABLE_DEPRECATION_WARNINGS
	FMovieSceneMarkedFrame EagerLegacyMark;
	EagerLegacyMark.FrameNumber = 25;
	PRAGMA_ENABLE_DEPRECATION_WARNINGS

	UMovieScene* const EagerMovieScene = NewObject<UMovieScene>(GetTransientPackage());
	const int32 EagerIndex = EagerMovieScene->AddMarkedFrame(EagerLegacyMark);
	const TArray<FMovieSceneMarkedFrame>& EagerMarkedFrames = EagerMovieScene->GetMarkedFrames();
	TestTrue(TEXT("AddMarkedFrame returns a valid index"), EagerMarkedFrames.IsValidIndex(EagerIndex));
	if (EagerMarkedFrames.IsValidIndex(EagerIndex))
	{
		TestEqual(TEXT("AddMarkedFrame migrates a legacy mark to its FrameNumber")
			, EagerMarkedFrames[EagerIndex].GetStartFrame(), FFrameNumber(25));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneMarkedFrameLabelTest
	, "System.Engine.Sequencer.MarkedFrames.Labels"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMovieSceneMarkedFrameLabelTest::RunTest(const FString& InParameters)
{
	UMovieScene* const MovieScene = NewObject<UMovieScene>(GetTransientPackage());
	const int32 FirstIndex = MovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(10));
	const int32 SecondIndex = MovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(20));

	FMovieSceneMarkedFrame NamedMark(30);
	NamedMark.Label = TEXT("Keep");
	const int32 NamedIndex = MovieScene->AddMarkedFrame(NamedMark);

	const TArray<FMovieSceneMarkedFrame>& MarkedFrames = MovieScene->GetMarkedFrames();
	TestEqual(TEXT("All label marks are present"), MarkedFrames.Num(), 3);
	if (MarkedFrames.Num() == 3)
	{
		TestFalse(TEXT("An empty label is auto-generated"), MarkedFrames[FirstIndex].Label.IsEmpty());
		TestNotEqual(TEXT("Generated labels are unique"), MarkedFrames[FirstIndex].Label, MarkedFrames[SecondIndex].Label);
		TestEqual(TEXT("A provided label is kept"), MarkedFrames[NamedIndex].Label, FString(TEXT("Keep")));
	}

	return true;
}

// The sequence data event API (TDataEventContainer::Link and the handler lists) only exists when
// UE_MOVIESCENE_EVENTS is enabled, which defaults to editor builds. Non-editor targets still compile
// this file through WITH_DEV_AUTOMATION_TESTS, so the event test must compile away with the API.
#if UE_MOVIESCENE_EVENTS

struct FMarkedFrameEventTestHandler final : UE::MovieScene::TIntrusiveEventHandler<UE::MovieScene::ISequenceDataEventHandler>
{
	virtual void OnMarkedFrameAdded(const FMovieSceneMarkedFrame& InAddedMarkedFrame, const int32 InMarkIndex) override
	{
		++AddedCount;
		LastAddedRange = InAddedMarkedFrame.GetRange();
		LastAddedIndex = InMarkIndex;
	}

	virtual void OnMarkedFrameRemoved(const FMovieSceneMarkedFrame& InRemovedMarkedFrame, const int32 InMarkIndex) override
	{
		++RemovedCount;
		LastRemovedRange = InRemovedMarkedFrame.GetRange();
		RemovedIndices.Add(InMarkIndex);
	}

	virtual void OnMarkedFrameChanged(const FMovieSceneMarkedFrame& InPreEditMarkedFrame, const FMovieSceneMarkedFrame& InPostEditMarkedFrame, const int32 InMarkIndex) override
	{
		++BroadcastCount;
		LastPreEditRange = InPreEditMarkedFrame.GetRange();
		LastPostEditRange = InPostEditMarkedFrame.GetRange();
		LastMarkIndex = InMarkIndex;
	}

	int32 AddedCount = 0;
	TRange<FFrameNumber> LastAddedRange;
	int32 LastAddedIndex = INDEX_NONE;

	int32 RemovedCount = 0;
	TRange<FFrameNumber> LastRemovedRange;
	TArray<int32> RemovedIndices;

	int32 BroadcastCount = 0;
	TRange<FFrameNumber> LastPreEditRange;
	TRange<FFrameNumber> LastPostEditRange;
	int32 LastMarkIndex = INDEX_NONE;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneMarkedFrameEventTest
	, "System.Engine.Sequencer.MarkedFrames.Events"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMovieSceneMarkedFrameEventTest::RunTest(const FString& InParameters)
{
	UMovieScene* const MovieScene = NewObject<UMovieScene>(GetTransientPackage());
	const int32 MarkIndex = MovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(10, 20));

	FMarkedFrameEventTestHandler Handler;
	MovieScene->EventHandlers.Link(&Handler);

	MovieScene->SetMarkedFrame(MarkIndex, FFrameNumber(30), FFrameNumber(40));
	TestEqual(TEXT("Frames overload broadcasts once"), Handler.BroadcastCount, 1);
	TestEqual(TEXT("Frames overload pre-edit range"), Handler.LastPreEditRange, TRange<FFrameNumber>(10, 20));
	TestEqual(TEXT("Frames overload post-edit range"), Handler.LastPostEditRange, TRange<FFrameNumber>(30, 40));

	MovieScene->SetMarkedFrame(MarkIndex, FMovieSceneMarkedFrame(50, 60));
	TestEqual(TEXT("Struct overload broadcasts once"), Handler.BroadcastCount, 2);
	TestEqual(TEXT("Struct overload pre-edit range"), Handler.LastPreEditRange, TRange<FFrameNumber>(30, 40));
	TestEqual(TEXT("Struct overload post-edit range"), Handler.LastPostEditRange, TRange<FFrameNumber>(50, 60));

	// A write followed by a sort fires exactly once, and the sort itself fires nothing
	MovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(100, 110));
	TestEqual(TEXT("AddMarkedFrame does not broadcast OnMarkedFrameChanged"), Handler.BroadcastCount, 2);
	TestEqual(TEXT("AddMarkedFrame broadcasts OnMarkedFrameAdded once"), Handler.AddedCount, 1);
	TestEqual(TEXT("Added mark reported at its post-sort index"), Handler.LastAddedIndex, 1);
	TestEqual(TEXT("Added mark reported by value"), Handler.LastAddedRange, TRange<FFrameNumber>(100, 110));
	MovieScene->SetMarkedFrame(0, FMovieSceneMarkedFrame(200, 210));
	MovieScene->SortMarkedFrames();
	TestEqual(TEXT("Write then sort broadcasts exactly once"), Handler.BroadcastCount, 3);
	TestEqual(TEXT("Write pre-edit range"), Handler.LastPreEditRange, TRange<FFrameNumber>(50, 60));
	TestEqual(TEXT("Write post-edit range"), Handler.LastPostEditRange, TRange<FFrameNumber>(200, 210));
	TestEqual(TEXT("Edited mark lands at the post-sort index"), MovieScene->FindMarkedFrameByFrameNumber(FFrameNumber(200)), 1);

	MovieScene->SetMarkedFrame(99, FFrameNumber(1), FFrameNumber(2));
	MovieScene->DeleteMarkedFrame(99);
	TestEqual(TEXT("Invalid-index writes and deletes do not broadcast"), Handler.BroadcastCount, 3);
	TestEqual(TEXT("Invalid-index deletes do not broadcast OnMarkedFrameRemoved"), Handler.RemovedCount, 0);

	MovieScene->DeleteMarkedFrame(0);
	TestEqual(TEXT("Valid deletes do not broadcast OnMarkedFrameChanged"), Handler.BroadcastCount, 3);
	TestEqual(TEXT("DeleteMarkedFrame broadcasts OnMarkedFrameRemoved once"), Handler.RemovedCount, 1);
	TestEqual(TEXT("Removed mark reported by value"), Handler.LastRemovedRange, TRange<FFrameNumber>(100, 110));
	TestEqual(TEXT("Removed mark reported at its index at removal"), Handler.RemovedIndices.Last(), 0);

	// Bulk delete reports every mark by value, back to front, so each index was valid at its removal
	MovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(300, 310));
	MovieScene->AddMarkedFrame(FMovieSceneMarkedFrame(400, 410));
	Handler.RemovedIndices.Empty();
	MovieScene->DeleteMarkedFrames();
	TestEqual(TEXT("DeleteMarkedFrames broadcasts OnMarkedFrameRemoved per mark"), Handler.RemovedCount, 4);
	TestEqual(TEXT("Bulk delete reports back to front"), Handler.RemovedIndices, TArray<int32>({2, 1, 0}));
	TestEqual(TEXT("Bulk delete reports marks by value"), Handler.LastRemovedRange, TRange<FFrameNumber>(200, 210));
	TestEqual(TEXT("Bulk delete does not broadcast OnMarkedFrameChanged"), Handler.BroadcastCount, 3);

	return true;
}

#endif // UE_MOVIESCENE_EVENTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovieSceneMarkedFrameDecorationTest
	, "System.Engine.Sequencer.MarkedFrames.Decorations"
	, EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMovieSceneMarkedFrameDecorationTest::RunTest(const FString& InParameters)
{
	UMovieScene* const MovieScene = NewObject<UMovieScene>(GetTransientPackage());

	FMovieSceneMarkedFrame LateRange(30, 40);
	LateRange.Label = TEXT("Late");
	FTestMovieSceneDecorationStruct* const Decoration = LateRange.GetOrCreateDecoration<FTestMovieSceneDecorationStruct>();
	UTEST_NOT_NULL(TEXT("A struct decoration can be created on a mark"), Decoration);
	Decoration->Value = 7;

	const int32 LateIndex = MovieScene->AddMarkedFrame(LateRange);
	{
		const FTestMovieSceneDecorationStruct* const Stored = MovieScene->GetMarkedFrames()[LateIndex].FindDecoration<FTestMovieSceneDecorationStruct>();
		UTEST_NOT_NULL(TEXT("AddMarkedFrame keeps the decoration"), Stored);
		UTEST_EQUAL(TEXT("AddMarkedFrame keeps the decoration's data"), Stored->Value, 7);
	}

	// Decoration edits copy the stored mark, change the copy and set it back
	{
		FMovieSceneMarkedFrame Edited = MovieScene->GetMarkedFrames()[LateIndex];
		Edited.GetOrCreateDecoration<FTestMovieSceneDecorationStruct>()->Value = 8;
		MovieScene->SetMarkedFrame(LateIndex, Edited);
		UTEST_EQUAL(TEXT("A decoration edit set back through SetMarkedFrame is stored")
			, MovieScene->GetMarkedFrames()[LateIndex].FindDecoration<FTestMovieSceneDecorationStruct>()->Value, 8);
		UTEST_EQUAL(TEXT("Setting the mark back does not move it")
			, MovieScene->GetMarkedFrames()[LateIndex].GetRange(), TRange<FFrameNumber>(30, 40));
	}

	// A range edit keeps the decoration
	MovieScene->SetMarkedFrame(LateIndex, FFrameNumber(31), FFrameNumber(41));
	UTEST_NOT_NULL(TEXT("A range edit keeps the decoration")
		, MovieScene->GetMarkedFrames()[LateIndex].FindDecoration<FTestMovieSceneDecorationStruct>());

	// Sorting moves the decoration with its mark
	FMovieSceneMarkedFrame EarlyRange(10, 20);
	EarlyRange.Label = TEXT("Early");
	MovieScene->AddMarkedFrame(EarlyRange);
	MovieScene->SortMarkedFrames();
	const int32 SortedLateIndex = MovieScene->FindMarkedFrameByLabel(TEXT("Late"));
	const int32 SortedEarlyIndex = MovieScene->FindMarkedFrameByLabel(TEXT("Early"));
	UTEST_TRUE(TEXT("Sorting placed the early range first"), SortedEarlyIndex < SortedLateIndex);
	UTEST_NOT_NULL(TEXT("Sorting keeps the decoration on its mark")
		, MovieScene->GetMarkedFrames()[SortedLateIndex].FindDecoration<FTestMovieSceneDecorationStruct>());
	UTEST_NULL(TEXT("Sorting does not spread the decoration to other marks")
		, MovieScene->GetMarkedFrames()[SortedEarlyIndex].FindDecoration<FTestMovieSceneDecorationStruct>());

	// The copy overload replaces the decorations along with the rest of the mark
	MovieScene->SetMarkedFrame(SortedLateIndex, FMovieSceneMarkedFrame(31, 41));
	UTEST_NULL(TEXT("SetMarkedFrame's copy overload replaces the decorations")
		, MovieScene->GetMarkedFrames()[SortedLateIndex].FindDecoration<FTestMovieSceneDecorationStruct>());

	// A struct decoration serializes with its mark
	FMovieSceneMarkedFrame SavedMark(10, 20);
	SavedMark.GetOrCreateDecoration<FTestMovieSceneDecorationStruct>()->Value = 42;

	UScriptStruct* const MarkedFrameStruct = FMovieSceneMarkedFrame::StaticStruct();
	TArray<uint8> SavedBytes;
	FMemoryWriter SavingArchive(SavedBytes);
	// A decoration's FInstancedStruct writes its script struct as an object reference, which a plain
	// memory archive rejects, so names stand in for object pointers like the decoration tests do
	FObjectAndNameAsStringProxyArchive SavingProxy(SavingArchive, /*bInLoadIfFindFails=*/false);
	MarkedFrameStruct->SerializeItem(SavingProxy, &SavedMark, /*Defaults=*/nullptr);

	FMemoryReader LoadingArchive(SavedBytes);
	LoadingArchive.SetCustomVersions(SavingArchive.GetCustomVersions());
	FObjectAndNameAsStringProxyArchive LoadingProxy(LoadingArchive, /*bInLoadIfFindFails=*/true);
	FMovieSceneMarkedFrame LoadedMark;
	MarkedFrameStruct->SerializeItem(LoadingProxy, &LoadedMark, /*Defaults=*/nullptr);

	const FTestMovieSceneDecorationStruct* const LoadedDecoration = LoadedMark.FindDecoration<FTestMovieSceneDecorationStruct>();
	UTEST_NOT_NULL(TEXT("A struct decoration round-trips through serialization"), LoadedDecoration);
	UTEST_EQUAL(TEXT("A round-tripped decoration keeps its data"), LoadedDecoration->Value, 42);
	UTEST_EQUAL(TEXT("A round-tripped decorated mark keeps its range"), LoadedMark.GetEndFrame(), FFrameNumber(20));

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

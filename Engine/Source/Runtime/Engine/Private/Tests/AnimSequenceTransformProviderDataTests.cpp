// Copyright Epic Games, Inc. All Rights Reserved.

#include "Animation/AnimSequenceTransformProviderData.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSequenceTransformProviderBuilder.h"
#include "Animation/BlendSpace.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Misc/AutomationTest.h"
#include "Serialization/ObjectReader.h"
#include "Serialization/ObjectWriter.h"
#include "UObject/UObjectGlobals.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAnimSequenceTransformProviderSnapshotTest,
	"System.Engine.Animation.AnimSequenceTransformProviderData.SnapshotLifecycle",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAnimSequenceTransformProviderSnapshotTest::RunTest(const FString& Parameters)
{
	const auto SetAuthoredDeclarations = [](UAnimSequenceTransformProviderData& Provider, int32 NumSequences, int32 NumLayers)
	{
		Provider.Sequences.SetNum(NumSequences);
		Provider.Layers.SetNum(FMath::Max(NumLayers, 1));
		Provider.Layers[0] = FAnimSequenceTransformProviderLayer();
	};

	UAnimSequenceTransformProviderData* Source = NewObject<UAnimSequenceTransformProviderData>();
	SetAuthoredDeclarations(*Source, 1, 2);

	UInstancedSkinnedMeshComponent* Owner = NewObject<UInstancedSkinnedMeshComponent>();
	UAnimSequenceTransformProviderDataInstance* Snapshot =
		UAnimSequenceTransformProviderDataInstance::CreateAnimSequenceTransformProviderDataInstance(Source, Owner);

	TestNotNull(TEXT("Snapshot is created"), Snapshot);
	if (!Snapshot)
	{
		return false;
	}

	TestEqual(TEXT("Snapshot retains source provenance"), Snapshot->ParentProvider.Get(), Source);
	TestEqual(TEXT("Snapshot is its own runtime root"), Snapshot->GetRootTransformProvider(), static_cast<UTransformProviderData*>(Snapshot));
	TestEqual(TEXT("Snapshot copies sequence declarations"), Snapshot->GetSequences().Num(), 1);
	TestEqual(TEXT("Snapshot copies layers"), Snapshot->GetNumLayers(), 2);
	TestTrue(TEXT("Declaration slot is active"), Snapshot->IsSequenceSlotActive(0));
	TestFalse(TEXT("Fresh snapshot does not request load-time track rebasing"), Snapshot->bNeedsPostLoadInit);

	const int32 TrackIndex = Snapshot->AllocateTrack();
	TestEqual(TEXT("First allocated track has stable index"), TrackIndex, 0);
	Owner->SetTransformProvider(Snapshot);

	UInstancedSkinnedMeshComponent* DuplicateOwner = DuplicateObject<UInstancedSkinnedMeshComponent>(Owner, GetTransientPackage());
	TestNotNull(TEXT("Owner duplicates"), DuplicateOwner);
	UAnimSequenceTransformProviderDataInstance* DuplicateSnapshot = DuplicateOwner
		? Cast<UAnimSequenceTransformProviderDataInstance>(DuplicateOwner->GetTransformProvider())
		: nullptr;
	TestNotNull(TEXT("Owned snapshot duplicates"), DuplicateSnapshot);
	if (DuplicateSnapshot)
	{
		TestNotEqual(TEXT("Duplicate owns an independent snapshot"), DuplicateSnapshot, Snapshot);
		TestEqual(TEXT("Duplicate snapshot has the duplicated owner"), DuplicateSnapshot->GetOuter(), static_cast<UObject*>(DuplicateOwner));
		TestTrue(TEXT("Duplicate preserves its active track index"), DuplicateSnapshot->TrackPools[0].IsActiveIndex(TrackIndex));
	}

	TArray<uint8> SerializedSnapshot;
	FObjectWriter SnapshotWriter(Snapshot, SerializedSnapshot);

	SetAuthoredDeclarations(*Source, 3, 1);

	UInstancedSkinnedMeshComponent* LoadedOwner = NewObject<UInstancedSkinnedMeshComponent>();
	UAnimSequenceTransformProviderDataInstance* LoadedSnapshot = NewObject<UAnimSequenceTransformProviderDataInstance>(LoadedOwner);
	FObjectReader SnapshotReader(LoadedSnapshot, SerializedSnapshot);
	LoadedSnapshot->PostLoad();
	TestEqual(TEXT("Serialized snapshot preserves sequences"), LoadedSnapshot->GetSequences().Num(), 1);
	TestEqual(TEXT("Serialized snapshot preserves layers"), LoadedSnapshot->GetNumLayers(), 2);
	TestTrue(TEXT("Serialized snapshot preserves its active track index"), LoadedSnapshot->TrackPools[0].IsActiveIndex(TrackIndex));
	TestTrue(TEXT("Loaded snapshot requests load-time track rebasing"), LoadedSnapshot->bNeedsPostLoadInit);
	TestTrue(TEXT("Loaded sequence slots are fully dirty for render synchronization"), LoadedSnapshot->SequenceSlots.GetNumDirtyTracks() == LoadedSnapshot->SequenceSlots.GetNumTracks());
	TestTrue(TEXT("Loaded track pools are fully dirty for render synchronization"), LoadedSnapshot->TrackPools[0].GetNumDirtyTracks() == LoadedSnapshot->TrackPools[0].GetNumTracks());

	TestFalse(TEXT("Missing blend space entries do not resolve"), LoadedSnapshot->IsBlendSpaceResolved(0));

#if WITH_EDITOR
	SetAuthoredDeclarations(*Snapshot, 2, 3);
	FPropertyChangedEvent PropertyChangedEvent(nullptr);
	Snapshot->PostEditChangeProperty(PropertyChangedEvent);
	TestEqual(TEXT("Local instance layer edits rebuild track pools"), Snapshot->TrackPools.Num(), 3);
	TestTrue(TEXT("Local instance sequence edits allocate declaration slots"), Snapshot->IsSequenceSlotActive(1));
	TestEqual(TEXT("Local instance BlendSpace edits rebuild caches"), Snapshot->BlendSpaceCaches.Num(), 0);
	Snapshot->SubmitChanges();
#endif

	const uint32 BoundsGenerationBeforeRestore = Snapshot->NextBoundsGeneration;
	SetAuthoredDeclarations(*Snapshot, 1, 1);
	FObjectReader RestoreReader(Snapshot, SerializedSnapshot);
#if WITH_EDITOR
	Snapshot->PostEditUndo();
#else
	Snapshot->PostLoad();
#endif
	TestEqual(TEXT("Archive restore recovers serialized layers"), Snapshot->GetNumLayers(), 2);
	TestTrue(TEXT("Nontransaction restore preserves bounds generation monotonicity"), Snapshot->NextBoundsGeneration >= BoundsGenerationBeforeRestore);
	TestTrue(TEXT("Archive restore preserves active tracks"), Snapshot->TrackPools[0].IsActiveIndex(TrackIndex));
	TestTrue(TEXT("Archive restore fully dirties tracks"), Snapshot->TrackPools[0].GetNumDirtyTracks() == Snapshot->TrackPools[0].GetNumTracks());
	Snapshot->SubmitChanges();
	TestEqual(TEXT("Submit clears restored track dirtiness"), Snapshot->TrackPools[0].GetNumDirtyTracks(), 0);

	UAnimSequenceTransformProviderDataInstance* Rebuilt =
		UAnimSequenceTransformProviderDataInstance::CreateAnimSequenceTransformProviderDataInstance(Source, Owner);
	TestNotNull(TEXT("Replacement snapshot is created"), Rebuilt);
	if (Rebuilt)
	{
		TestEqual(TEXT("Replacement sees current source sequences"), Rebuilt->GetSequences().Num(), 3);
		TestEqual(TEXT("Replacement sees current source layers"), Rebuilt->GetNumLayers(), 1);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAnimSequenceTransformProviderMirrorBoundsTest,
	"System.Engine.Animation.AnimSequenceTransformProviderData.MirrorBounds",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAnimSequenceTransformProviderMirrorBoundsTest::RunTest(const FString& Parameters)
{
	UAnimSequence* Sequence = NewObject<UAnimSequence>();
	UInstancedSkinnedMeshComponent* Owner = NewObject<UInstancedSkinnedMeshComponent>();
	UAnimSequenceTransformProviderDataInstance* Instance = NewObject<UAnimSequenceTransformProviderDataInstance>(Owner);

	FAnimSequenceTransformProviderSequence Declaration;
	Declaration.Sequence = Sequence;
	Declaration.bMirrored = false;
	Instance->Sequences = { Declaration };
	Instance->bEnablePoseMirroring = true;

	const FBox SeedBox(FVector(-1.0), FVector(1.0));
	FAnimSequenceSlotData SlotData;
	SlotData.Bounds = FBoxSphereBounds(SeedBox);
	SlotData.BoundsGeneration = 10u;
	SlotData.bBoundsPending = true;
	SlotData.OppositeMirrorBounds.Bounds = FBoxSphereBounds(SeedBox);
	SlotData.OppositeMirrorBounds.Generation = 11u;
	SlotData.OppositeMirrorBounds.bPending = true;
	if (!TestEqual(TEXT("Slot allocates at zero"), Instance->SequenceSlots.AllocateTrack(SlotData), 0))
	{
		return false;
	}

	// A non-zero key makes the mirror-key rejection observable.
	const uint64 MirrorSnapshotKey = 0x5EEDull;
	Instance->MirrorSnapshotKey = MirrorSnapshotKey;
	const auto MakeResult = [Sequence, &MirrorSnapshotKey](bool bMirrored, uint32 Generation, const FBox& Box)
	{
		FAnimSequenceTransformProviderBoundsResult Result;
		Result.Sequence = Sequence;
		Result.Bounds = FBoxSphereBounds(Box);
		Result.SequenceIndex = 0;
		Result.Generation = Generation;
		Result.MirrorSnapshotKey = bMirrored ? MirrorSnapshotKey : 0;
		Result.bMirrored = bMirrored;
		Result.SampleStep = 1u;
		Result.bHasAcceptedShapes = true;
		return Result;
	};

	const auto IsBox = [](const FBoxSphereBounds& Bounds, const FBox& Box)
	{
		return Bounds.GetBox().Min.Equals(Box.Min, UE_KINDA_SMALL_NUMBER) && Bounds.GetBox().Max.Equals(Box.Max, UE_KINDA_SMALL_NUMBER);
	};

	const FBox PrimaryBox(FVector(-10.0, -5.0, 0.0), FVector(20.0, 5.0, 30.0));
	const FBox MirroredBox(FVector(-20.0, -5.0, 0.0), FVector(10.0, 5.0, 30.0));
	const FBox StaleBox(FVector(-100.0), FVector(100.0));
	// Queued ahead of the valid result: if it were accepted, the opposite variant would hold the stale box.
	FAnimSequenceTransformProviderBoundsResult WrongKeyResult = MakeResult(true, 11u, StaleBox);
	WrongKeyResult.MirrorSnapshotKey = MirrorSnapshotKey + 1;
	Instance->PendingBoundsResults =
	{
		MakeResult(false, 10u, PrimaryBox),
		WrongKeyResult,
		MakeResult(true, 11u, MirroredBox),
		MakeResult(true, 10u, StaleBox),
		MakeResult(false, 11u, StaleBox),
	};
	Instance->DrainPendingBounds(nullptr, LEVELTICK_All, 0.0f);

	const FAnimSequenceSlotData& Drained = Instance->SequenceSlots.GetData(0);
	TestTrue(TEXT("Primary result routes to the primary variant"), IsBox(Drained.Bounds, PrimaryBox));
	TestFalse(TEXT("Primary fit completes"), Drained.bBoundsPending);
	TestTrue(TEXT("Opposite result routes to the opposite variant"), IsBox(Drained.OppositeMirrorBounds.Bounds, MirroredBox));
	TestFalse(TEXT("Opposite fit completes"), Drained.OppositeMirrorBounds.bPending);
	TestEqual(TEXT("Opposite fit records its sample step"), Drained.OppositeMirrorBounds.SampleStep, 1u);
	TestTrue(TEXT("Instance bounds include both variants"),
		Instance->SequenceBoundsUnion.GetBox().IsInsideOrOn(PrimaryBox.Min) && Instance->SequenceBoundsUnion.GetBox().IsInsideOrOn(MirroredBox.Min)
		&& !Instance->SequenceBoundsUnion.GetBox().IsInsideOrOn(StaleBox.Min));

	FAnimSequenceSlotData Refining = Instance->SequenceSlots.GetData(0);
	Refining.OppositeMirrorBounds.Generation = 12u;
	Refining.OppositeMirrorBounds.bPending = true;
	Refining.OppositeMirrorBounds.SampleStep = 0u;
	Instance->SequenceSlots.UpdateTrack(0, Refining, false);
	const FBox CoarseBox(FVector(-2.0), FVector(2.0));
	const FBox FineBox(FVector(-3.0, 0.0, 0.0), FVector(1.0, 4.0, 1.0));
	FAnimSequenceTransformProviderBoundsResult Coarse = MakeResult(true, 12u, CoarseBox);
	Coarse.SampleStep = 4u;
	Instance->PendingBoundsResults = { Coarse, MakeResult(true, 12u, FineBox) };
	Instance->DrainPendingBounds(nullptr, LEVELTICK_All, 0.0f);
	TestTrue(TEXT("Refinement passes accumulate on the opposite variant"),
		IsBox(Instance->SequenceSlots.GetData(0).OppositeMirrorBounds.Bounds, CoarseBox + FineBox));
	TestTrue(TEXT("Refinement leaves the primary variant untouched"), IsBox(Instance->SequenceSlots.GetData(0).Bounds, PrimaryBox));

	Instance->bEnablePoseMirroring = false;
	FAnimSequenceSlotData Disabled = Instance->SequenceSlots.GetData(0);
	Disabled.OppositeMirrorBounds.Generation = 13u;
	Disabled.OppositeMirrorBounds.bPending = true;
	Instance->SequenceSlots.UpdateTrack(0, Disabled, false);
	Instance->PendingBoundsResults = { MakeResult(true, 13u, StaleBox) };
	Instance->DrainPendingBounds(nullptr, LEVELTICK_All, 0.0f);
	TestTrue(TEXT("Opposite results are rejected without pose mirroring"),
		IsBox(Instance->SequenceSlots.GetData(0).OppositeMirrorBounds.Bounds, CoarseBox + FineBox));

	Instance->BuildSequenceSlotBounds();
	TestTrue(TEXT("Instance bounds exclude the opposite variant without pose mirroring"), IsBox(Instance->SequenceBoundsUnion, PrimaryBox));

	FAnimSequenceSlotMirrorBounds Resolved;
	Resolved.Generation = 99u;
	Instance->ResolveOppositeMirrorBounds(Declaration, Resolved);
	TestEqual(TEXT("Opposite variant is not resolved without pose mirroring"), Resolved.Generation, 0u);
	TestFalse(TEXT("Opposite variant is not pending without pose mirroring"), Resolved.bPending);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAnimSequenceTransformProviderSlotTombstoneTest,
	"System.Engine.Animation.AnimSequenceTransformProviderData.SlotTombstones",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAnimSequenceTransformProviderSlotTombstoneTest::RunTest(const FString& Parameters)
{
	UInstancedSkinnedMeshComponent* Owner = NewObject<UInstancedSkinnedMeshComponent>();
	UAnimSequenceTransformProviderDataInstance* Instance = NewObject<UAnimSequenceTransformProviderDataInstance>(Owner);
	Instance->Layers = { FAnimSequenceTransformProviderLayer() };

	// Slot 0 is an authored declaration and slot 1 a user allocation that is released below.
	Instance->Sequences.SetNum(2);
	FAnimSequenceSlotData DeclarationSlot;
	DeclarationSlot.bUserAllocated = false;
	FAnimSequenceSlotData UserSlot;
	UserSlot.bUserAllocated = true;
	if (!TestEqual(TEXT("Declaration slot allocates at zero"), Instance->SequenceSlots.AllocateTrack(DeclarationSlot), 0)
		|| !TestEqual(TEXT("User slot allocates at one"), Instance->SequenceSlots.AllocateTrack(UserSlot), 1))
	{
		return false;
	}

	// A live entry makes the release observable: reconciliation treats an inactive slot with a sequence as authored.
	Instance->Sequences[1].Sequence = NewObject<UAnimSequence>();
	TestTrue(TEXT("User slot releases"), Instance->DeallocateSequence(1));
	TestFalse(TEXT("Released slot is a tombstone"), Instance->IsSequenceSlotActive(1));
	TestEqual(TEXT("Released slot keeps its index"), Instance->GetSequences().Num(), 2);
	TestNull(TEXT("Released slot clears its entry"), Instance->GetSequences()[1].Sequence.Get());

	Instance->NextBoundsGeneration = 42u;
	TArray<uint8> SerializedInstance;
	FObjectWriter InstanceWriter(Instance, SerializedInstance);

	UInstancedSkinnedMeshComponent* LoadedOwner = NewObject<UInstancedSkinnedMeshComponent>();
	UAnimSequenceTransformProviderDataInstance* Loaded = NewObject<UAnimSequenceTransformProviderDataInstance>(LoadedOwner);
	FObjectReader InstanceReader(Loaded, SerializedInstance);
	Loaded->PostLoad();
	TestTrue(TEXT("Load keeps the declaration slot"), Loaded->IsSequenceSlotActive(0) && !Loaded->SequenceSlots.GetData(0).bUserAllocated);
	TestFalse(TEXT("Load keeps the released slot a tombstone"), Loaded->IsSequenceSlotActive(1));
	TestTrue(TEXT("Load restores the bounds generation counter"), Loaded->NextBoundsGeneration >= 42u);

	// PostDuplicate, editor rebuilds, and undo all reconcile through this path.
	Instance->RebuildSnapshotDerivedState();
	TestFalse(TEXT("Rebuild keeps the released slot a tombstone"), Instance->IsSequenceSlotActive(1));

	Instance->Sequences.AddDefaulted();
	Instance->RebuildSnapshotDerivedState();
	TestTrue(TEXT("Rebuild allocates a newly declared slot"), Instance->IsSequenceSlotActive(2) && !Instance->SequenceSlots.GetData(2).bUserAllocated);
	TestFalse(TEXT("New declarations leave the released slot a tombstone"), Instance->IsSequenceSlotActive(1));

	// Shrinking deactivates the trailing declaration but the pool keeps its size, so re-declaring it lands inside the pool.
	AddExpectedMessage(TEXT("deactivated 1 invalid sequence slots"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1, false);
	Instance->Sequences.SetNum(2);
	Instance->RebuildSnapshotDerivedState();
	TestFalse(TEXT("Shrinking deactivates the removed declaration"), Instance->IsSequenceSlotActive(2));

	FAnimSequenceTransformProviderSequence Redeclared;
	Redeclared.Sequence = NewObject<UAnimSequence>();
	Instance->Sequences.Add(Redeclared);
	Instance->RebuildSnapshotDerivedState();
	TestTrue(TEXT("Re-declaring an authored entry reactivates its slot"), Instance->IsSequenceSlotActive(2) && !Instance->SequenceSlots.GetData(2).bUserAllocated);
	TestFalse(TEXT("Re-declaring leaves the released slot a tombstone"), Instance->IsSequenceSlotActive(1));

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FAnimSequenceTransformProviderBuilderEmptyBlendSpaceTest,
	"System.Engine.Animation.AnimSequenceTransformProviderData.BuilderEmptyBlendSpace",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FAnimSequenceTransformProviderBuilderEmptyBlendSpaceTest::RunTest(const FString& Parameters)
{
	// Instances never resolve an empty blend space, so the builder must reject it rather than build an instance with no render proxy.
	const auto HasEmptyBlendSpaceError = [](const TArray<FText>& Errors)
	{
		return Errors.ContainsByPredicate([](const FText& Error)
		{
			return Error.ToString().Contains(TEXT("has no samples"));
		});
	};

	UAnimSequenceTransformProviderBuilder* Builder = UAnimSequenceTransformProviderBuilder::MakeBuilder(nullptr);

	TArray<FText> Errors;
	Builder->Validate(Errors);
	TestFalse(TEXT("No blend space error without blend spaces"), HasEmptyBlendSpaceError(Errors));

	FAnimSequenceTransformProviderBlendSpace EmptyBlendSpace;
	EmptyBlendSpace.BlendSpace = NewObject<UBlendSpace>();
	TestTrue(TEXT("Blend space has no samples"), EmptyBlendSpace.BlendSpace->GetBlendSamples().IsEmpty());
	TestEqual(TEXT("Empty blend space is accepted by AddBlendSpace"), Builder->AddBlendSpace(EmptyBlendSpace), 0);

	TestFalse(TEXT("Builder with an empty blend space does not validate"), Builder->Validate(Errors));
	TestTrue(TEXT("Builder reports the empty blend space"), HasEmptyBlendSpaceError(Errors));

	return true;
}

#endif

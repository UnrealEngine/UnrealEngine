// Copyright Epic Games, Inc. All Rights Reserved.

#include "Animation/AnimSequenceTransformProviderData.h"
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
	UAnimSequenceTransformProviderData* Source = NewObject<UAnimSequenceTransformProviderData>();
	UAnimSequenceTransformProviderDataInstance::SetAuthoredDeclarationsForTest(*Source, 1, 2);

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

	UAnimSequenceTransformProviderDataInstance::SetAuthoredDeclarationsForTest(*Source, 3, 1);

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

	FAnimSequenceTrackPackedData InvalidBlendSpaceData = FAnimSequenceTrackPackedData::Pack(FAnimSequenceTrackBlendSpaceData(), 0.0);
	TestFalse(TEXT("Fallback rejects unavailable sequence zero"), LoadedSnapshot->SetSequenceZeroFallback(InvalidBlendSpaceData));

#if WITH_EDITOR
	UAnimSequenceTransformProviderDataInstance::SetAuthoredDeclarationsForTest(*Snapshot, 2, 3);
	FPropertyChangedEvent PropertyChangedEvent(nullptr);
	Snapshot->PostEditChangeProperty(PropertyChangedEvent);
	TestEqual(TEXT("Local instance layer edits rebuild track pools"), Snapshot->TrackPools.Num(), 3);
	TestTrue(TEXT("Local instance sequence edits allocate declaration slots"), Snapshot->IsSequenceSlotActive(1));
	TestEqual(TEXT("Local instance BlendSpace edits rebuild caches"), Snapshot->BlendSpaceCaches.Num(), 0);
	Snapshot->SubmitChanges();
#endif

	const uint32 BoundsGenerationBeforeRestore = Snapshot->NextBoundsGeneration;
	UAnimSequenceTransformProviderDataInstance::SetAuthoredDeclarationsForTest(*Snapshot, 1, 1);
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

#endif

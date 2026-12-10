// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedActorsInjectedTestFixture.h"
#include "InstancedActorsReplication.h"
#include "Engine/PackageMapClient.h"
#include "GameFramework/Pawn.h"
#include "Net/RepLayout.h"
#include "Net/UnrealNetwork.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::InstancedActorsTestSuite::Private
{
// Use engine property serialization rather than a custom test codec for indices and transforms
class FInjectedRecordNetSerializer : public INetSerializeCB
{
public:
	virtual void NetSerializeStruct(FNetDeltaSerializeInfo& Params) override
	{
		if (!Layout) { Layout = FRepLayout::CreateFromStruct(FInstancedActorsInjectedTransformChunk::StaticStruct()); }
		FBitArchive& Archive = Params.Writer ? static_cast<FBitArchive&>(*Params.Writer) : static_cast<FBitArchive&>(*Params.Reader);
		Layout->SerializePropertiesForStruct(Params.Struct, Archive, Params.Map, Params.Data, Params.bOutHasMoreUnmapped, Params.Object);
	}
	virtual void GatherGuidReferencesForFastArray(FFastArrayDeltaSerializeParams&) override { checkNoEntry(); }
	virtual bool MoveGuidToUnmappedForFastArray(FFastArrayDeltaSerializeParams&) override { checkNoEntry(); return false; }
	virtual void UpdateUnmappedGuidsForFastArray(FFastArrayDeltaSerializeParams&) override { checkNoEntry(); }
	virtual bool NetDeltaSerializeForFastArray(FFastArrayDeltaSerializeParams&) override { checkNoEntry(); return false; }

private:
	TSharedPtr<FRepLayout> Layout;
};

struct FInjectedRecordPacket
{
	TArray<uint8> Bytes;
	int64 NumBits = 0;
	TSharedPtr<INetDeltaBaseState> State;
	bool bHasDelta = false;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInstancedActorsInjectedLiveSetTest, "System.InstancedActors.Injected.TransformList.LiveSet", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FInstancedActorsInjectedLiveSetTest::RunTest(const FString&)
{
	constexpr int32 ChunkSize = FInstancedActorsInjectedTransformList::MaxTransformsPerChunk;
	constexpr int32 TailFirst = ChunkSize * 93;
	constexpr int32 NumTransforms = TailFirst + 1;
	FInstancedActorsInjectedTransformList List;
	TArray<FTransform> Transforms;
	for (int32 Index = 0; Index < NumTransforms; ++Index)
	{
		Transforms.Emplace(FVector(Index * 100, 0, 0));
	}
	List.Append(0, Transforms);
	TestEqual(TEXT("Full ranges and a partial tail use 94 FastArray items"), List.GetChunks().Num(), 94);

	// Batch removal covering partial first chunk, full second chunk, duplicates and invalid sentinel
	TArray<FInstancedActorsInstanceIndex> Removed;
	for (int32 Index = 0; Index < ChunkSize * 2; ++Index)
	{
		if (Index != 2 && Index != ChunkSize - 1)
		{
			Removed.Emplace(Index);
		}
	}
	Removed.Emplace(0);
	Removed.Emplace();
	List.Remove(Removed);
	TestEqual(TEXT("An empty range is removed"), List.GetChunks().Num(), 93);
	const FInstancedActorsInjectedTransformChunk& First = List.GetChunks()[0];
	TestEqual(TEXT("Survivors retain their bit positions"), First.LiveMask, (uint32(1) << 2) | (uint32(1) << (ChunkSize - 1)));
	TestEqual(TEXT("Only live transforms remain"), First.LocalTransforms.Num(), 2);
	TestTrue(TEXT("Packed transforms retain stable identity"), First.LocalTransforms[0].ToTransform().Equals(Transforms[2]));
	TestTrue(TEXT("The highest chunk bit is preserved"), First.LocalTransforms[1].ToTransform().Equals(Transforms[ChunkSize - 1]));
	const int32 KeyAfterRemoval = List.ArrayReplicationKey;
	List.Remove(Removed);
	TestEqual(TEXT("Repeated deletion does not dirty replication"), List.ArrayReplicationKey, KeyAfterRemoval);

	// The partial tail moved into the erased middle slot, appending must find its stable range
	TestEqual(TEXT("Swap removal moved the tail into slot one"), List.GetChunks()[1].FirstInstanceIndex.GetIndex(), TailFirst);
	const int32 MovedReplicationID = List.GetChunks()[1].ReplicationID;
	List.Append(NumTransforms, MakeArrayView(Transforms).Left(1));
	TestEqual(TEXT("Appending to a moved range does not create a duplicate"), List.GetChunks().Num(), 93);
	TestEqual(TEXT("The moved chunk retains its replication identity"), List.GetChunks()[1].ReplicationID, MovedReplicationID);
	TestEqual(TEXT("Append finds the moved partial range"), List.GetChunks()[1].LocalTransforms.Num(), 2);
	TestEqual(TEXT("The moved range keeps its stable bit positions"), List.GetChunks()[1].LiveMask, (uint32(1) << 2) - 1);

	// Singleton RemoveSingle path: invalid, already-removed, fallback linear scan on swapped chunk, emptying append chunk
	const int32 KeyBeforeNoOpSingle = List.ArrayReplicationKey;
	const FInstancedActorsInstanceIndex InvalidIdx;
	const FInstancedActorsInstanceIndex AlreadyRemovedIdx(0);
	const FInstancedActorsInstanceIndex MissingChunkIdx(ChunkSize);
	List.Remove(MakeArrayView(&InvalidIdx, 1));
	List.Remove(MakeArrayView(&AlreadyRemovedIdx, 1));
	List.Remove(MakeArrayView(&MissingChunkIdx, 1));
	TestEqual(TEXT("Invalid, already-removed and absent singleton removals do not dirty replication"), List.ArrayReplicationKey, KeyBeforeNoOpSingle);

	// Remove the two entries in the swapped tail chunk one by one through RemoveSingle
	const FInstancedActorsInstanceIndex TailA(TailFirst);
	const FInstancedActorsInstanceIndex TailB(NumTransforms);
	List.Remove(MakeArrayView(&TailA, 1));
	TestEqual(TEXT("Singleton removal on swapped chunk clears only its bit"), List.GetChunks()[1].LiveMask, uint32(1) << 1);
	TestEqual(TEXT("Singleton removal packs the remaining transform"), List.GetChunks()[1].LocalTransforms.Num(), 1);
	List.Remove(MakeArrayView(&TailB, 1));
	TestEqual(TEXT("Emptying the append chunk via RemoveSingle removes the chunk"), List.GetChunks().Num(), 92);

	List.Append(NumTransforms + 1, MakeArrayView(Transforms).Left(1));
	TestEqual(TEXT("An erased moved range can be recreated without a stale append cache"), List.GetChunks().Num(), 93);
	TestEqual(TEXT("The recreated range contains only the new bit"), List.GetChunks().Last().LiveMask, uint32(1) << 2);
	TestTrue(TEXT("The recreated range has a new FastArray identity"), List.GetChunks().Last().ReplicationID != MovedReplicationID);

	// Empty a non-append chunk via RemoveSingle so the last (append) chunk swaps into its slot
	const FInstancedActorsInstanceIndex FirstSurvA(2);
	const FInstancedActorsInstanceIndex FirstSurvB(ChunkSize - 1);
	const int32 AppendChunkRepIDBeforeSwap = List.GetChunks().Last().ReplicationID;
	List.Remove(MakeArrayView(&FirstSurvA, 1));
	List.Remove(MakeArrayView(&FirstSurvB, 1));
	TestEqual(TEXT("Removing the last entry of chunk 0 swaps the tail append chunk into slot 0"), List.GetChunks()[0].FirstInstanceIndex.GetIndex(), TailFirst);
	List.Append(NumTransforms + 2, MakeArrayView(Transforms).Left(1));
	TestEqual(TEXT("Append after RemoveSingle swap updates the moved append chunk in place"), List.GetChunks()[0].ReplicationID, AppendChunkRepIDBeforeSwap);
	TestEqual(TEXT("Append after RemoveSingle swap sets the next bit"), List.GetChunks()[0].LiveMask, (uint32(1) << 2) | (uint32(1) << 3));

	List.RemoveAll();
	TestTrue(TEXT("Remove all retains no wire records"), List.GetChunks().IsEmpty());
	List.Append(NumTransforms + 3, MakeArrayView(Transforms).Left(1));
	TestEqual(TEXT("Append after remove all keeps the lifetime index"), List.GetChunks()[0].FirstInstanceIndex.GetIndex(), TailFirst);
	TestEqual(TEXT("The new record keeps its lifetime bit, not index zero"), List.GetChunks()[0].LiveMask, uint32(1) << 4);
	Removed.Reset();
	Removed.Emplace(NumTransforms + 3);
	List.Remove(Removed);
	List.Append(NumTransforms + 4, MakeArrayView(Transforms).Left(1));
	TestEqual(TEXT("Recreating a partial range does not resurrect earlier bits"), List.GetChunks()[0].LiveMask, uint32(1) << ((NumTransforms + 4) % ChunkSize));

	FInstancedActorsInjectedTransformList Full;
	Transforms.Init(FTransform::Identity, int32(FInstancedActorsInstanceIndex::INSTANCED_INDEX_MAX) + 1);
	Full.Append(0, Transforms);
	TestEqual(TEXT("The entire lifetime index space uses bounded chunks"), Full.GetChunks().Num(), (Transforms.Num() + ChunkSize - 1) / ChunkSize);
	TestEqual(TEXT("The reserved invalid index is not represented"), Full.GetChunks().Last().LiveMask, MAX_uint32 >> (32 - ((Transforms.Num() - 1) % ChunkSize + 1)));
	Full.RemoveAll();
	TestTrue(TEXT("Maximum population leaves no destruction history"), Full.GetChunks().IsEmpty());
	return !HasAnyErrors();
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FInstancedActorsInjectedReplicationRecordsTest, "System.InstancedActors.Injected.TransformList.Serialization", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FInstancedActorsInjectedReplicationRecordsTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Name : { TEXT("Initial"), TEXT("Growth"), TEXT("ChunkBoundary"), TEXT("LostUpdate"),
		TEXT("FreshReceiver"), TEXT("IndependentReceivers"), TEXT("ConfiguredCapacity"), TEXT("Rejected"),
		TEXT("CookedUnchanged"), TEXT("SourceSeparation"), TEXT("ScaleProfiles") })
	{
		OutBeautifiedNames.Add(Name);
		OutTestCommands.Add(Name);
	}
}

bool FInstancedActorsInjectedReplicationRecordsTest::RunTest(const FString& Parameters)
{
	FTestConsoleVariable DeferSpawning(TEXT("IA.DeferSpawnEntities"));
	DeferSpawning.Set(TEXT("1"));
	FTestConsoleVariable EnableAdds(TEXT("IA.EnableExperimentalInstanceInjection"));
	EnableAdds.Set(TEXT("1"));

	FInjectedTestWorld ServerWorld(*this);
	FInjectedTestWorld ClientWorld(*this);
	if (!ServerWorld.Create() || !ClientWorld.Create()) { return false; }
	auto* Manager = ServerWorld.GetWorld()->SpawnActor<AInstancedActorsInjectedTestManager>();
	auto* Client = ClientWorld.GetWorld()->SpawnActor<AInstancedActorsInjectedTestManager>();
	if (!TestNotNull(TEXT("Authority manager exists"), Manager) || !TestNotNull(TEXT("Receiver manager exists"), Client)) { return false; }
	Client->SetRole(ROLE_SimulatedProxy);
	UInstancedActorsData& Cooked = Manager->GetOrCreateActorInstanceData(AActor::StaticClass(), FInstancedActorsTagSet(), false);
	const FTransform CookedTransform(FVector(1, 2, 3));
	Cooked.AddInstance(CookedTransform);
	Manager->SetupLoadedInstances();
	Client->SetupLoadedInstances();
	Manager->SetActorTransform(FTransform(FRotator(0, 35, 0), FVector(1000, -2000, 3000), FVector(2)));
	if (!ServerWorld.BeginPlay() || !ClientWorld.BeginPlay()) { return false; }

	constexpr int32 ChunkSize = FInstancedActorsInjectedTransformList::MaxTransformsPerChunk;
	constexpr int32 MaxRecords = int32(FInstancedActorsInstanceIndex::INSTANCED_INDEX_MAX) + 1;
	FTestConsoleVariable ChangeLimit(TEXT("net.MaxNumberOfAllowedTArrayChangesPerUpdate"));
	if (Parameters == TEXT("ConfiguredCapacity"))
	{
		ChangeLimit.Set(TEXT("4096"));
	}
	const FVector Scales[] = { FVector::OneVector, FVector(1.23456789), FVector(1.23456789, 2.34567891, 0.76543219), FVector(-1.23456789), FVector(-1.23456789, 0, 2.34567891), FVector(1.0000000001), FVector::OneVector, FVector(1.25, 2.5, 0.75) };
	const int32 InitialCount = Parameters == TEXT("ConfiguredCapacity") ? MaxRecords : Parameters == TEXT("ChunkBoundary") ? ChunkSize - 1 : Parameters == TEXT("ScaleProfiles") ? UE_ARRAY_COUNT(Scales) : 2;
	TArray<FTransform> Expected;
	auto MakeTransforms = [&](int32 FirstIndex, int32 Num)
	{
		TArray<FTransform> Result;
		Result.Reserve(Num);
		for (int32 Offset = 0; Offset < Num; ++Offset)
		{
			const int32 Index = FirstIndex + Offset;
			FVector Scale(1.25, 2.5, 0.75);
			if (Parameters == TEXT("ScaleProfiles")) { Scale = Scales[Index % UE_ARRAY_COUNT(Scales)]; }
			Result.Emplace(FRotator(12.5, Index % 360, -4.25), FVector(Index * 10.125, -20.25, 30.875), Scale);
		}
		return Result;
	};
	FInstancedActorsInstanceIndex First;
	auto Append = [&](int32 Num)
	{
		TArray<FTransform> Input = MakeTransforms(Expected.Num(), Num);
		UInstancedActorsData* Data = Manager->SeedInjectedTransforms(AActor::StaticClass(), FInstancedActorsTagSet(), Input, First);
		if (Data) { Expected.Append(Input); }
		return Data;
	};
	UInstancedActorsData* Source = Append(InitialCount);
	if (!TestNotNull(TEXT("The accepted source is published"), Source)) { return false; }
	TestTrue(TEXT("Source registration includes pending record state"), Manager->IsReplicatedSubObjectRegistered(Source));

	TStrongObjectPtr<UInstancedActorsData> Received(NewObject<UInstancedActorsData>(Client));
	Client->OnSubobjectCreatedFromReplication(Received.Get());
	TStrongObjectPtr<UPackageMapClient> PackageMap(NewObject<UPackageMapClient>());
	FInjectedRecordNetSerializer Serializer;
	auto Encode = [&](UInstancedActorsData& Data, INetDeltaBaseState* OldState)
	{
		FInjectedRecordPacket Packet;
		// Size the writer proportionally to the record count instead of a fixed 16 MB buffer
		const int64 MaxBits = FMath::Max<int64>(64 * 1024, int64(Expected.Num()) * 512);
		FNetBitWriter Writer(PackageMap.Get(), MaxBits);
		FNetDeltaSerializeInfo Params;
		Params.Writer = &Writer;
		Params.OldState = OldState;
		Params.NewState = &Packet.State;
		Params.Map = PackageMap.Get();
		Params.Object = &Data;
		Params.Struct = FInstancedActorsInjectedTransformList::StaticStruct();
		Params.NetSerializeCB = &Serializer;
		Packet.bHasDelta = GetMutableReplicatedInjectedTransforms(Data).NetDeltaSerialize(Params);
		TestFalse(TEXT("Record encoding has no archive error"), Writer.IsError());
		Packet.NumBits = Writer.GetNumBits();
		Packet.Bytes.Append(Writer.GetData(), Writer.GetNumBytes());
		return Packet;
	};
	auto Decode = [&](UInstancedActorsData& Data, const FInjectedRecordPacket& Packet)
	{
		FNetBitReader Reader(PackageMap.Get(), Packet.Bytes.GetData(), Packet.NumBits);
		FNetDeltaSerializeInfo Params;
		Params.Reader = &Reader;
		Params.Map = PackageMap.Get();
		Params.Object = &Data;
		Params.Struct = FInstancedActorsInjectedTransformList::StaticStruct();
		Params.NetSerializeCB = &Serializer;
		TestTrue(TEXT("The production fast array decodes the record bitstream"), GetMutableReplicatedInjectedTransforms(Data).NetDeltaSerialize(Params));
		TestFalse(TEXT("Record decoding has no archive error"), Reader.IsError());
		TestEqual(TEXT("Record decoding consumes the complete bitstream"), Reader.GetPosBits(), Packet.NumBits);
		TestFalse(TEXT("Transform records have no unresolved UObject references"), Params.bOutHasMoreUnmapped);
	};
	auto CheckRecords = [&](const UInstancedActorsData& Data)
	{
		TBitArray<> Seen(false, Expected.Num());
		int32 Count = 0;
		for (const FInstancedActorsInjectedTransformChunk& Chunk : Data.GetReplicatedInjectedTransformChunks())
		{
			const int32 Start = Chunk.FirstInstanceIndex.GetIndex();
			if (!TestTrue(TEXT("Chunk indices describe a bounded absolute range"), Chunk.FirstInstanceIndex.IsValid() && Start % ChunkSize == 0 && Chunk.LiveMask != 0 && FMath::CountBits(Chunk.LiveMask) == Chunk.LocalTransforms.Num())) { return; }
			int32 Offset = 0;
			for (int32 Bit = 0; Bit < ChunkSize; ++Bit)
			{
				if (!(Chunk.LiveMask & (uint32(1) << Bit))) { continue; }
				const int32 Index = Start + Bit;
				if (!TestTrue(TEXT("Live indices are bounded"), Seen.IsValidIndex(Index))) { return; }
				TestFalse(TEXT("An instance index is represented exactly once"), Seen[Index]);
				Seen[Index] = true;
				TestEqual(TEXT("Only exact unit scale is omitted"), Chunk.LocalTransforms[Offset].Scale.IsSet(), Expected[Index].GetScale3D() != FVector::OneVector);
				const FTransform Transform = Chunk.LocalTransforms[Offset].ToTransform();
				if (&Data == Source)
				{
					TestTrue(TEXT("Authority records retain the accepted transform"), Transform.Equals(Expected[Index], 0.000001));
				}
				else
				{
					TestInjectedTransformReplication(*this, Transform, Expected[Index]);
				}
				++Count;
				++Offset;
			}
		}
		TestEqual(TEXT("All accepted records are present"), Count, Expected.Num());
	};

	if (Parameters == TEXT("ScaleProfiles")) { CheckRecords(*Source); }
	FInjectedRecordPacket Initial = Encode(*Source, nullptr);
	TestTrue(TEXT("Initial state contains record data"), Initial.bHasDelta && Initial.NumBits > 0);
	Decode(*Received, Initial);
	CheckRecords(*Received);
	if (Parameters == TEXT("Growth") || Parameters == TEXT("ChunkBoundary") || Parameters == TEXT("LostUpdate") || Parameters == TEXT("FreshReceiver") || Parameters == TEXT("IndependentReceivers"))
	{
		TestTrue(TEXT("Later append reuses the source"), Append(3) == Source);
		FInjectedRecordPacket Delta = Encode(*Source, Initial.State.Get());
		if (Parameters == TEXT("LostUpdate"))
		{
			Append(ChunkSize);
			Delta = Encode(*Source, Initial.State.Get());
		}
		Decode(*Received, Delta);
		CheckRecords(*Received);
		Decode(*Received, Delta);
		CheckRecords(*Received);
		if (Parameters == TEXT("FreshReceiver") || Parameters == TEXT("IndependentReceivers"))
		{
			TStrongObjectPtr<UInstancedActorsData> Fresh(NewObject<UInstancedActorsData>(Client));
			Client->OnSubobjectCreatedFromReplication(Fresh.Get());
			FInjectedRecordPacket Full = Encode(*Source, nullptr);
			Decode(*Fresh, Full);
			CheckRecords(*Fresh);
			if (Parameters == TEXT("IndependentReceivers"))
			{
				Append(1);
				Decode(*Received, Encode(*Source, Delta.State.Get()));
				Decode(*Fresh, Encode(*Source, Full.State.Get()));
				CheckRecords(*Received);
				CheckRecords(*Fresh);
			}
		}
	}
	if (Parameters == TEXT("ConfiguredCapacity"))
	{
		TestEqual(TEXT("Full capacity uses bounded chunks"), Source->GetReplicatedInjectedTransformChunks().Num(), (MaxRecords + ChunkSize - 1) / ChunkSize);
		TestTrue(TEXT("A full send fits the configured legacy item limit"), Source->GetReplicatedInjectedTransformChunks().Num() <= FFastArraySerializer::GetMaxNumberOfAllowedChangesPerUpdate());
		TestInjectedTransformReplication(*this, Received->GetReplicatedInjectedTransformChunks().Last().LocalTransforms.Last().ToTransform(), Expected.Last());
	}
	if (Parameters == TEXT("Rejected"))
	{
		FTransform Invalid(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector);
		TestFalse(TEXT("Invalid input does not change wire records"), Manager->InjectActorInstance(AActor::StaticClass(), Invalid, false).IsValid());
		TestFalse(TEXT("Clients cannot author injected additions"), Client->InjectActorInstance(AActor::StaticClass(), FTransform::Identity).IsValid());
		TestNull(TEXT("Clients cannot author through the internal append path"), Client->SeedInjectedTransforms(AActor::StaticClass(), FInstancedActorsTagSet(), Expected, First));
		TestFalse(TEXT("Rejected additions leave the acknowledged array unchanged"), Encode(*Source, Initial.State.Get()).bHasDelta);
	}
	if (Parameters == TEXT("SourceSeparation"))
	{
		UInstancedActorsData* Other = Manager->SeedInjectedTransforms(APawn::StaticClass(), FInstancedActorsTagSet(), MakeTransforms(100, 1), First);
		if (!TestNotNull(TEXT("Another requested source gets its own list"), Other)) { return false; }
		TestEqual(TEXT("Each source starts its own instance index domain"), Other->GetReplicatedInjectedTransformChunks()[0].FirstInstanceIndex.GetIndex(), 0);
		CheckRecords(*Source);
		TestFalse(TEXT("Another source does not dirty this source"), Encode(*Source, Initial.State.Get()).bHasDelta);
	}
	TestTrue(TEXT("Cooked data remains separate and unchanged"), Cooked.GetReplicatedInjectedTransformChunks().IsEmpty() && Cooked.InstanceTransforms.Num() == 1 && Cooked.InstanceTransforms[0].Equals(CookedTransform));
	TestTrue(TEXT("Received records do not materialize client entities"), Received->Entities.IsEmpty() && Received->GetInjectedLocalTransforms().IsEmpty() && !Received->HasSpawnedEntities());
	TestEqual(TEXT("Record receipt does not allocate a manager slot"), Client->GetAllInstanceData().Num(), 0);
	return !HasAnyErrors();
}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

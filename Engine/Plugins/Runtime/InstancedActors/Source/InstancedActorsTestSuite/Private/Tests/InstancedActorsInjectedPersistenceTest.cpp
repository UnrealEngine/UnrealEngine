// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedActorsInjectedTestFixture.h"
#include "Mass/EntityManager.h"
#include "Misc/DateTime.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/StructuredArchiveAdapters.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::InstancedActorsTestSuite::Private
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FInstancedActorsInjectedPersistenceTest, "System.InstancedActors.Injected.Persistence", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FInstancedActorsInjectedPersistenceTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Name : { TEXT("MixedRoundTrip"), TEXT("InjectedOnly"), TEXT("MissingThenCooked"),
		TEXT("InjectedMatchThenCooked"), TEXT("RestoreNotification"), TEXT("SaveRequests"), TEXT("DeltaListInjectedGuards") })
	{
		OutBeautifiedNames.Add(Name);
		OutTestCommands.Add(Name);
	}
}

bool FInstancedActorsInjectedPersistenceTest::RunTest(const FString& Parameters)
{
	FTestConsoleVariable Persistence(TEXT("IA.EnablePersistence"));
	Persistence.Set(TEXT("1"));
	FTestConsoleVariable DeferSpawning(TEXT("IA.DeferSpawnEntities"));
	DeferSpawning.Set(TEXT("1"));
	FTestConsoleVariable DeferRemoval(TEXT("IA.DeferRuntimeRemoveInstancesEntityDestruction"));
	DeferRemoval.Set(TEXT("0"));

	FInjectedTestWorld TestWorld(*this);
	if (!TestWorld.Create()) { return false; }
	UWorld* World = TestWorld.GetWorld();
	auto* Manager = World->SpawnActor<AInstancedActorsInjectedTestManager>();
	if (!TestNotNull(TEXT("The persistence manager exists"), Manager)) { return false; }
	UInstancedActorsData* Cooked = nullptr;
	if (Parameters != TEXT("InjectedOnly"))
	{
		Cooked = &Manager->GetOrCreateActorInstanceData(AActor::StaticClass(), FInstancedActorsTagSet(), false);
		Cooked->ID = 17;
		for (int32 Index = 0; Index < 3; ++Index) { Cooked->AddInstance(FTransform(FVector(Index * 100, 0, 0)), false); }
		Cooked->SetupLoadedInstances();
	}
	Manager->SetupLoadedInstances();
	if (!TestWorld.BeginPlay()) { return false; }
	Manager->RequestRegistration();
	UInstancedActorsSubsystem* Subsystem = Manager->GetInstancedActorSubsystem();
	if (!TestNotNull(TEXT("The manager is registered"), Subsystem)) { return false; }
	Subsystem->Tick(0.0f);

	const TArray<FTransform> Transforms = { FTransform(FVector(10, 20, 30)), FTransform(FVector(40, 50, 60)) };
	FInstancedActorsInstanceIndex FirstIndex;
	UInstancedActorsData* Injected = Manager->SeedInjectedTransforms(AActor::StaticClass(), FInstancedActorsTagSet(), Transforms, FirstIndex);
	if (!TestNotNull(TEXT("A separate injected source exists"), Injected)) { return false; }
	TestTrue(TEXT("The injected batch is requested"), Manager->RequestSpawnPendingInjectedInstances(*Injected));
	Subsystem->Tick(0.0f);
	if (!TestEqual(TEXT("Both injected records materialize"), Injected->Entities.Num(), 2)) { return false; }

	if (Parameters == TEXT("DeltaListInjectedGuards"))
	{
		FInstancedActorsDeltaList& Deltas = Injected->GetMutableInstanceDeltaList();
		// 1. SetInstanceDestroyed rejects injected IAD with an ensure and writes no delta
		int32 DestroyEnsureCount = 0;
		{
			FScopedEnsureHandler EnsureGuard([&DestroyEnsureCount](const FEnsureHandlerArgs&) { ++DestroyEnsureCount; return true; });
			TestFalse(TEXT("SetInstanceDestroyed returns false on injected data"), Deltas.SetInstanceDestroyed(FInstancedActorsInstanceIndex(0)));
		}
		TestEqual(TEXT("SetInstanceDestroyed fired its ensure guard on injected data"), DestroyEnsureCount, 1);
		TestEqual(TEXT("Rejected SetInstanceDestroyed writes no destroyed delta"), Deltas.GetNumDestroyedInstanceDeltas(), uint16(0));

		// 2. Live injected instance accepts lifecycle phase & elapsed time deltas; RemoveInstanceDeltas decrements both counters
		Deltas.SetCurrentLifecyclePhaseIndex(FInstancedActorsInstanceIndex(0), 2);
		TestEqual(TEXT("Live injected instance records lifecycle phase delta"), Deltas.GetNumLifecyclePhaseDeltas(), uint16(1));
		// Elapsed time deltas only exist with server code
#if WITH_SERVER_CODE
		Deltas.SetCurrentLifecyclePhaseTimeElapsed(FInstancedActorsInstanceIndex(0), FFloat16(3.5f));
		TestEqual(TEXT("Live injected instance records lifecycle elapsed time delta"), Deltas.GetNumLifecyclePhaseTimeElapsedDeltas(), uint16(1));
#endif // WITH_SERVER_CODE
		Deltas.RemoveInstanceDeltas(FInstancedActorsInstanceIndex(0));
		TestEqual(TEXT("RemoveInstanceDeltas decrements lifecycle phase count"), Deltas.GetNumLifecyclePhaseDeltas(), uint16(0));
		TestEqual(TEXT("RemoveInstanceDeltas decrements lifecycle elapsed time count"), Deltas.GetNumLifecyclePhaseTimeElapsedDeltas(), uint16(0));
		TestTrue(TEXT("RemoveInstanceDeltas removes the delta entry"), Deltas.GetInstanceDeltas().IsEmpty());

		// 3. After authoritative removal, SetCurrentLifecyclePhaseIndex and SetCurrentLifecyclePhaseTimeElapsed ignore the removed slot
		Injected->DestroyInstance(FInstancedActorsInstanceIndex(0));
		TestFalse(TEXT("Slot 0 is no longer live"), Injected->IsInjectedInstanceLive(FInstancedActorsInstanceIndex(0)));
		Deltas.SetCurrentLifecyclePhaseIndex(FInstancedActorsInstanceIndex(0), 3);
#if WITH_SERVER_CODE
		Deltas.SetCurrentLifecyclePhaseTimeElapsed(FInstancedActorsInstanceIndex(0), FFloat16(4.0f));
#endif // WITH_SERVER_CODE
		TestEqual(TEXT("Removed injected slot ignores phase index writes"), Deltas.GetNumLifecyclePhaseDeltas(), uint16(0));
		TestEqual(TEXT("Removed injected slot ignores phase elapsed time writes"), Deltas.GetNumLifecyclePhaseTimeElapsedDeltas(), uint16(0));
		TestTrue(TEXT("Removed injected slot creates no delta entry"), Deltas.GetInstanceDeltas().IsEmpty());

		// 4. Surviving slot 1 still accepts phase and time elapsed writes
		Deltas.SetCurrentLifecyclePhaseIndex(FInstancedActorsInstanceIndex(1), 1);
		TestEqual(TEXT("Surviving slot still accepts phase index delta"), Deltas.GetNumLifecyclePhaseDeltas(), uint16(1));
#if WITH_SERVER_CODE
		Deltas.SetCurrentLifecyclePhaseTimeElapsed(FInstancedActorsInstanceIndex(1), FFloat16(1.25f));
		TestEqual(TEXT("Surviving slot still accepts elapsed time delta"), Deltas.GetNumLifecyclePhaseTimeElapsedDeltas(), uint16(1));
#endif // WITH_SERVER_CODE
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("SaveRequests"))
	{
		if (!TestNotNull(TEXT("The cooked source exists"), Cooked)) { return false; }
		const int32 Before = Manager->SaveRequests;
		Injected->DestroyInstance(FInstancedActorsInstanceIndex(0));
		TestEqual(TEXT("Injected instance destruction does not request persistence"), Manager->SaveRequests, Before);
		TestEqual(TEXT("Injected destruction retains no destroyed delta"), Injected->GetInstanceDeltaList().GetNumDestroyedInstanceDeltas(), uint16(0));
		TestFalse(TEXT("Injected destruction removes live membership"), Injected->IsInjectedInstanceLive(FInstancedActorsInstanceIndex(0)));
		Cooked->DestroyInstance(FInstancedActorsInstanceIndex(1));
		TestEqual(TEXT("Cooked destruction still requests persistence"), Manager->SaveRequests, Before + 1);
		return !HasAnyErrors();
	}
	if (Parameters == TEXT("RestoreNotification"))
	{
		if (!TestNotNull(TEXT("The cooked source exists"), Cooked)) { return false; }
		const FMassEntityHandle InjectedEntity = Injected->Entities[0];
		const FMassEntityHandle CookedEntity = Cooked->Entities[1];
		Injected->GetMutableInstanceDeltaList().SetCurrentLifecyclePhaseIndex(FInstancedActorsInstanceIndex(0), 2);
		Cooked->GetMutableInstanceDeltaList().SetInstanceDestroyed(FInstancedActorsInstanceIndex(1));
		Injected->OnPersistentDataRestored();
		Manager->OnPersistentDataRestored();
		FMassEntityManager& Mass = Manager->GetMassEntityManagerChecked();
		TestTrue(TEXT("Persistence notifications do not apply injected deltas"), Mass.IsEntityValid(InjectedEntity));
		TestFalse(TEXT("Persistence notifications still apply cooked deltas"), Mass.IsEntityValid(CookedEntity));
		Injected->DestroyInstance(FInstancedActorsInstanceIndex(0));
		TestFalse(TEXT("Gameplay removal still destroys injected entities"), Mass.IsEntityValid(InjectedEntity));
		TestTrue(TEXT("Removal also prunes injected lifecycle state"), Injected->GetInstanceDeltaList().GetInstanceDeltas().IsEmpty());
		return !HasAnyErrors();
	}

	TArray<uint8> Bytes;
	const bool bIgnoredFirst = Parameters == TEXT("MissingThenCooked") || Parameters == TEXT("InjectedMatchThenCooked");
	if (bIgnoredFirst)
	{
		if (!TestNotNull(TEXT("The cooked source exists"), Cooked)) { return false; }
		FMemoryWriter Writer(Bytes);
		FDateTime Time = FDateTime::UtcNow();
		int32 SourceCount = 2;
		Writer << Time << SourceCount;
		uint16 IgnoredID = Parameters == TEXT("InjectedMatchThenCooked") ? Injected->GetInstanceDataID() : uint16(999);
		int32 DestroyedCount = 2;
		uint16 FirstDestroyed = 0;
		uint16 LastDestroyed = 60000;
		int32 ComponentCount = 1;
		uint32 ComponentID = 12345;
		int32 ComponentSize = sizeof(uint32);
		uint32 ComponentPayload = 0xDEADBEEF;
		Writer << IgnoredID << DestroyedCount << FirstDestroyed << LastDestroyed << ComponentCount << ComponentID << ComponentSize << ComponentPayload;
		uint16 CookedID = Cooked->GetInstanceDataID();
		DestroyedCount = 1;
		uint16 CookedDestroyed = 1;
		ComponentCount = 0;
		Writer << CookedID << DestroyedCount << CookedDestroyed << ComponentCount;
		AddExpectedError(TEXT("No UInstancedActorComponent with PersistenceID 12345 found due to no IAD found to get exemplar for!"), EAutomationExpectedErrorFlags::Contains, 1);
	}
	else
	{
		Injected->DestroyInstance(FInstancedActorsInstanceIndex(0));
		if (Cooked)
		{
			FInstancedActorsDeltaList& Deltas = Cooked->GetMutableInstanceDeltaList();
			TestTrue(TEXT("The first destruction changes the delta"), Deltas.SetInstanceDestroyed(FInstancedActorsInstanceIndex(1)));
			const int32 DestructionArrayKey = Deltas.ArrayReplicationKey;
			TestFalse(TEXT("Repeated destruction reports no change"), Deltas.SetInstanceDestroyed(FInstancedActorsInstanceIndex(1)));
			TestEqual(TEXT("Repeated destruction preserves the count"), Deltas.GetNumDestroyedInstanceDeltas(), uint16(1));
			TestEqual(TEXT("Repeated destruction does not dirty replication"), Deltas.ArrayReplicationKey, DestructionArrayKey);
		}
		{
			FMemoryWriter Writer(Bytes);
			Writer.ArIsSaveGame = true;
			FStructuredArchiveFromArchive Archive(Writer);
			Manager->Serialize(Archive.GetSlot().EnterRecord());
			if (!TestFalse(TEXT("Saving the mixed population succeeds"), Writer.IsError())) { return false; }
		}
		FMemoryReader Reader(Bytes);
		FDateTime Time;
		int32 SourceCount = -1;
		Reader << Time << SourceCount;
		TestEqual(TEXT("Only cooked sources are serialized"), SourceCount, Cooked ? 1 : 0);
		if (Cooked)
		{
			uint16 ID = 0;
			int32 DestroyedCount = 0;
			uint16 DestroyedIndex = 0;
			int32 ComponentCount = -1;
			Reader << ID << DestroyedCount << DestroyedIndex << ComponentCount;
			TestEqual(TEXT("The cooked ID is preserved"), ID, Cooked->GetInstanceDataID());
			TestEqual(TEXT("The cooked destroyed count is preserved"), DestroyedCount, 1);
			TestEqual(TEXT("The cooked destroyed index is preserved"), DestroyedIndex, uint16(1));
			TestEqual(TEXT("The plain actor has no component persistence"), ComponentCount, 0);
			Cooked->GetMutableInstanceDeltaList().Reset();
			Cooked->GetMutableInstanceDeltaList().Initialize(*Cooked);
		}
		TestFalse(TEXT("The saved payload can be inspected"), Reader.IsError());
		TestEqual(TEXT("No injected payload follows the cooked records"), Reader.Tell(), int64(Bytes.Num()));
	}
	const int32 InjectedArrayKey = Injected->GetMutableInstanceDeltaList().ArrayReplicationKey;
	const bool bInjectedInstanceLive = Injected->IsInjectedInstanceLive(FInstancedActorsInstanceIndex(0));
	uint32 Marker = 0x1234ABCD;
	{
		FMemoryWriter Writer(Bytes);
		Writer.Seek(Bytes.Num());
		Writer << Marker;
	}
	FMemoryReader Reader(Bytes);
	Reader.ArIsSaveGame = true;
	{
		FStructuredArchiveFromArchive Archive(Reader);
		Manager->Serialize(Archive.GetSlot().EnterRecord());
	}
	if (!TestFalse(TEXT("Restoring or skipping each source succeeds"), Reader.IsError())) { return false; }
	uint32 ReadMarker = 0;
	Reader << ReadMarker;
	TestEqual(TEXT("Following data remains aligned"), ReadMarker, Marker);
	TestEqual(TEXT("The complete archive is consumed"), Reader.Tell(), int64(Bytes.Num()));
	TestEqual(TEXT("Loading does not change injected live membership"), Injected->IsInjectedInstanceLive(FInstancedActorsInstanceIndex(0)), bInjectedInstanceLive);
	TestEqual(TEXT("Loading does not dirty injected replication"), Injected->GetMutableInstanceDeltaList().ArrayReplicationKey, InjectedArrayKey);
	if (Cooked)
	{
		const TArray<FInstancedActorsDelta>& Deltas = Cooked->GetInstanceDeltaList().GetInstanceDeltas();
		if (!TestEqual(TEXT("The following cooked record is restored"), Deltas.Num(), 1)) { return false; }
		TestTrue(TEXT("The cooked destruction targets the saved index"), Deltas[0].IsDestroyed() && Deltas[0].GetInstanceIndex().GetIndex() == 1);
	}
	return !HasAnyErrors();
}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

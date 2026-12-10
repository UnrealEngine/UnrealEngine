// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedActorsInjectedTestFixture.h"
#include "MassCommonFragments.h"
#include "MassEntityTemplateRegistry.h"
#include "MassSpawnerSubsystem.h"
#include "Mass/EntityManager.h"
#include "Mass/ObserverManager.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::InstancedActorsTestSuite::Private
{
// Chunk boundary and capacity tests run in EngineFilter; heavy 65k and multi-cycle churn tests use StressFilter
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FInstancedActorsInjectedBoundaryLimitsTest, "System.InstancedActors.Injected.Limits", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FInstancedActorsInjectedBoundaryLimitsTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Name : { TEXT("Chunk31"), TEXT("Chunk32"), TEXT("Chunk33"), TEXT("Chunk65"),
		TEXT("SingleCallLimit"), TEXT("SlotLimit"), TEXT("IdLimit"),
		TEXT("CancellationChurn"), TEXT("ClientOutOfOrder") })
	{
		OutBeautifiedNames.Add(Name);
		OutTestCommands.Add(Name);
	}
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FInstancedActorsInjectedStressTest, "System.InstancedActors.Injected.Stress", EAutomationTestFlags::EditorContext | EAutomationTestFlags::StressFilter)

void FInstancedActorsInjectedStressTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Name : { TEXT("IndexLimit"), TEXT("Churn") })
	{
		OutBeautifiedNames.Add(Name);
		OutTestCommands.Add(Name);
	}
}

static bool RunLimitsAndStressCase(FAutomationTestBase& Test, const FString& Parameters)
{
	FTestConsoleVariable EnableInjection(TEXT("IA.EnableExperimentalInstanceInjection"));
	EnableInjection.Set(TEXT("1"));
	FTestConsoleVariable DeferSpawning(TEXT("IA.DeferSpawnEntities"));
	DeferSpawning.Set(TEXT("1"));
	FTestConsoleVariable ReleaseTemplates(TEXT("IA.EnableReleasingEntityTemplatesAndExemplarActors"));
	ReleaseTemplates.Set(TEXT("1"));
	FTestConsoleVariable DeferRemoval(TEXT("IA.DeferRuntimeRemoveInstancesEntityDestruction"));
	DeferRemoval.Set(TEXT("1"));

	int32 EnsureCount = 0;
	FScopedEnsureHandler EnsureGuard([&EnsureCount](const FEnsureHandlerArgs&) { ++EnsureCount; return false; });

	FInjectedTestWorld TestWorld(Test, true);
	if (!TestWorld.Create()) { return false; }
	UWorld* World = TestWorld.GetWorld();
	const bool bClient = Parameters == TEXT("ClientOutOfOrder");
	auto* Manager = World->SpawnActor<AInstancedActorsInjectedTestManager>();
	if (!Test.TestNotNull(TEXT("The manager is spawned"), Manager)) { return false; }
	if (bClient) { Manager->SetRole(ROLE_SimulatedProxy); }
	UInstancedActorsData& Cooked = Manager->GetOrCreateActorInstanceData(AActor::StaticClass(), FInstancedActorsTagSet(), false);
	Cooked.AddInstance(FTransform(FVector(100, 200, 300)), false);
	Cooked.SetupLoadedInstances();
	Manager->SetupLoadedInstances();
	if (!TestWorld.BeginPlay()) { return false; }
	Manager->RequestRegistration();
	UInstancedActorsSubsystem* Subsystem = UInstancedActorsSubsystem::Get(World);
	if (!Test.TestNotNull(TEXT("The subsystem exists"), Subsystem)) { return false; }
	Subsystem->Tick(0.0f);
	if (!Test.TestTrue(TEXT("The manager has started"), Manager->HasSpawnedEntities())) { return false; }

	FMassEntityManager& EntityManager = Manager->GetMassEntityManagerChecked();
	FMassEntityTemplateRegistry& Templates = World->GetSubsystem<UMassSpawnerSubsystem>()->GetMutableTemplateRegistryInstance();
	const TSubclassOf<AActor> SourceClass = AInstancedActorsInjectedTestSourceActor::StaticClass();

	auto MakeInput = [](int32 First, int32 Num)
	{
		TArray<FTransform> Input;
		Input.Reserve(Num);
		for (int32 Index = First; Index < First + Num; ++Index) { Input.Add(FTransform(FVector(10000 + (Index % 100) * 10, -20000 + (Index / 100), 30))); }
		return Input;
	};
	auto Seed = [Manager](TSubclassOf<AActor> Class, TConstArrayView<FTransform> Input, FInstancedActorsInstanceIndex& OutFirst)
	{
		return Cast<UInstancedActorsInjectedTestData>(Manager->SeedInjectedTransforms(Class, FInstancedActorsTagSet(), Input, OutFirst));
	};
	auto CheckLiveSet = [&](UInstancedActorsInjectedTestData& Data, const TArray<bool>& Live, const TCHAR* Stage)
	{
		int32 NumLive = 0;
		TSet<int32> Ranges;
		for (bool bLive : Live) { NumLive += bLive ? 1 : 0; }
		int32 NumReplicated = 0;
		for (const FInstancedActorsInjectedTransformChunk& Chunk : Data.GetReplicatedInjectedTransformChunks())
		{
			const int32 First = Chunk.FirstInstanceIndex.GetIndex();
			Test.TestEqual(FString::Printf(TEXT("%s: chunks start on a range boundary"), Stage), First % FInstancedActorsInjectedTransformList::MaxTransformsPerChunk, 0);
			Test.TestFalse(FString::Printf(TEXT("%s: each range has one chunk"), Stage), Ranges.Contains(First));
			Ranges.Add(First);
			Test.TestTrue(FString::Printf(TEXT("%s: empty chunks are not retained"), Stage), Chunk.LiveMask != 0);
			Test.TestEqual(FString::Printf(TEXT("%s: packed transforms match the mask"), Stage), Chunk.LocalTransforms.Num(), int32(FMath::CountBits(Chunk.LiveMask)));
			for (int32 Bit = 0; Bit < FInstancedActorsInjectedTransformList::MaxTransformsPerChunk; ++Bit)
			{
				if (Chunk.LiveMask & (uint32(1) << Bit))
				{
					++NumReplicated;
					Test.TestTrue(FString::Printf(TEXT("%s: replicated record %d is live"), Stage, First + Bit), Live.IsValidIndex(First + Bit) && Live[First + Bit]);
				}
			}
		}
		Test.TestEqual(FString::Printf(TEXT("%s: replicated live count"), Stage), NumReplicated, NumLive);
		Test.TestTrue(FString::Printf(TEXT("%s: free count is not negative"), Stage), Data.GetNumFreeInstances() >= 0);
		if (Data.HasSpawnedEntities())
		{
			Test.TestEqual(FString::Printf(TEXT("%s: valid instance count"), Stage), int32(Data.NumValidInstances), NumLive);
			for (int32 Index = 0; Index < Live.Num(); ++Index)
			{
				const bool bMapped = Data.Entities.IsValidIndex(Index) && Data.Entities[Index].IsSet();
				Test.TestEqual(FString::Printf(TEXT("%s: slot %d mapping matches liveness"), Stage, Index), bMapped, bool(Live[Index]));
				if (bMapped) { Test.TestTrue(FString::Printf(TEXT("%s: slot %d entity is alive"), Stage, Index), EntityManager.IsEntityValid(Data.Entities[Index])); }
			}
		}
	};
	auto Remove = [](UInstancedActorsData& Data, TArray<bool>& Live, TConstArrayView<int32> Indices)
	{
		TArray<FInstancedActorsInstanceIndex> Instances;
		for (int32 Index : Indices)
		{
			Instances.Add(Index >= 0 ? FInstancedActorsInstanceIndex(Index) : FInstancedActorsInstanceIndex());
			if (Live.IsValidIndex(Index)) { Live[Index] = false; }
		}
		Data.RuntimeRemoveInstances(Instances);
	};

	if (Parameters.StartsWith(TEXT("Chunk")))
	{
		const int32 Num = FCString::Atoi(*Parameters.RightChop(5));
		FInstancedActorsInstanceIndex First;
		UInstancedActorsInjectedTestData* Data = Seed(SourceClass, MakeInput(0, Num), First);
		if (!Test.TestNotNull(TEXT("The population is accepted"), Data)) { return false; }
		TArray<bool> Live;
		Live.Init(true, Num);
		const int32 ChunkSize = FInstancedActorsInjectedTransformList::MaxTransformsPerChunk;
		Test.TestEqual(TEXT("Pending records use one chunk per range"), Data->GetReplicatedInjectedTransformChunks().Num(), (Num + ChunkSize - 1) / ChunkSize);
		CheckLiveSet(*Data, Live, TEXT("Pending"));
		if (!Test.TestTrue(TEXT("The source initializes"), Manager->TryInitializeInjectedInstanceData(*Data))) { return false; }
		if (!Test.TestTrue(TEXT("The population spawns"), Manager->TrySpawnPendingInjectedInstances(*Data, Num))) { return false; }
		CheckLiveSet(*Data, Live, TEXT("Spawned"));
		Remove(*Data, Live, { Num / 2 });
		CheckLiveSet(*Data, Live, TEXT("Middle removal"));
		Remove(*Data, Live, { Num - 1 });
		CheckLiveSet(*Data, Live, TEXT("Tail removal"));
		Remove(*Data, Live, { 1, 1, Num / 2, Num + 3, -1 });
		CheckLiveSet(*Data, Live, TEXT("Duplicate and invalid removal"));
		Remove(*Data, Live, { Num / 2 });
		CheckLiveSet(*Data, Live, TEXT("Repeated single removal"));
		if (Num >= ChunkSize)
		{
			TArray<int32> FirstRange;
			for (int32 Index = 0; Index < ChunkSize; ++Index) { FirstRange.Add(Index); }
			Remove(*Data, Live, FirstRange);
			CheckLiveSet(*Data, Live, TEXT("Whole chunk removal"));
		}
		Subsystem->Tick(0.0f);
		EntityManager.FlushCommands();
		FInstancedActorsInstanceIndex Appended;
		Test.TestTrue(TEXT("Appends reuse the source"), Seed(SourceClass, MakeInput(Num, 3), Appended) == Data);
		Test.TestEqual(TEXT("Removed slots are never reused"), Appended.GetIndex(), Num);
		for (int32 i = 0; i < 3; ++i) { Live.Add(true); }
		Test.TestTrue(TEXT("The appended batch spawns"), Manager->TrySpawnPendingInjectedInstances(*Data, 3));
		CheckLiveSet(*Data, Live, TEXT("Append after removal"));
		Data->RuntimeRemoveAllInstances();
		for (bool& bLive : Live) { bLive = false; }
		CheckLiveSet(*Data, Live, TEXT("Remove all"));
		Test.TestTrue(TEXT("Remove all keeps the lifetime slot count"), Seed(SourceClass, MakeInput(0, 1), Appended) == Data && Appended.GetIndex() == Num + 3);
		Subsystem->Tick(0.0f);
		EntityManager.FlushCommands();
		Test.TestEqual(TEXT("No ensure was reached"), EnsureCount, 0);
		return !Test.HasAnyErrors();
	}

	if (Parameters == TEXT("IndexLimit"))
	{
		constexpr int32 MaxRecords = int32(FInstancedActorsInstanceIndex::INSTANCED_INDEX_MAX) + 1;
		FInstancedActorsInstanceIndex First;
		UInstancedActorsInjectedTestData* Data = Seed(SourceClass, MakeInput(0, MaxRecords), First);
		if (!Test.TestNotNull(TEXT("The full index space is accepted"), Data)) { return false; }
		Test.AddExpectedMessage(TEXT("cannot append 1 injected instances"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
		FInstancedActorsInstanceIndex Rejected;
		Test.TestNull(TEXT("One record past the index space is rejected"), Seed(SourceClass, MakeInput(0, 1), Rejected));
		Test.TestFalse(TEXT("A rejected append returns no index"), Rejected.IsValid());
		Test.TestEqual(TEXT("The rejected record is not retained"), Data->GetInjectedLocalTransforms().Num(), MaxRecords);
		if (!Test.TestTrue(TEXT("The source initializes"), Manager->TryInitializeInjectedInstanceData(*Data))) { return false; }
		if (!Test.TestTrue(TEXT("The full index space spawns"), Manager->TrySpawnPendingInjectedInstances(*Data, MaxRecords))) { return false; }
		Test.TestEqual(TEXT("Every slot is counted"), int32(Data->NumInstances), MaxRecords);
		Test.TestEqual(TEXT("Every record is valid"), int32(Data->NumValidInstances), MaxRecords);
		TArray<bool> Live;
		Live.Init(true, MaxRecords);
		Remove(*Data, Live, { MaxRecords - 1, 0 });
		CheckLiveSet(*Data, Live, TEXT("Full index space"));
		Test.TestEqual(TEXT("Removed slots stay free"), Data->GetNumFreeInstances(), 2);
		Test.TestNull(TEXT("Removal does not free index space"), Seed(SourceClass, MakeInput(0, 1), Rejected));
		Test.TestEqual(TEXT("No ensure was reached"), EnsureCount, 0);
		return !Test.HasAnyErrors();
	}

	if (Parameters == TEXT("SingleCallLimit"))
	{
		const int32 NumSources = Manager->GetAllInstanceData().Num();
		Test.AddExpectedMessage(TEXT("rejected injection of 65536 instances"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		FInstancedActorsInstanceIndex Rejected;
		Test.TestNull(TEXT("A batch larger than the index space is rejected"), Seed(SourceClass, MakeInput(0, int32(FInstancedActorsInstanceIndex::INSTANCED_INDEX_MAX) + 2), Rejected));
		Test.TestEqual(TEXT("A rejected batch creates no source"), Manager->GetAllInstanceData().Num(), NumSources);
		Test.TestEqual(TEXT("No ensure was reached"), EnsureCount, 0);
		return !Test.HasAnyErrors();
	}

	if (Parameters == TEXT("SlotLimit") || Parameters == TEXT("IdLimit"))
	{
		if (Parameters == TEXT("SlotLimit")) { Manager->PadTestSlots(MAX_uint16); }
		else { Manager->SetCookedAllocationCursor(MAX_uint16); }
		FInstancedActorsInstanceIndex First;
		UInstancedActorsInjectedTestData* Data = Seed(SourceClass, MakeInput(0, 2), First);
		if (!Test.TestNotNull(TEXT("The last slot or ID is usable"), Data)) { return false; }
		if (Parameters == TEXT("SlotLimit")) { Test.TestEqual(TEXT("The source uses the last slot"), Data->GetInjectedSource().InstanceDataSlot, int32(MAX_uint16)); }
		else { Test.TestEqual(TEXT("The source uses the last ID"), int32(Data->GetInstanceDataID()), int32(MAX_uint16)); }
		Test.TestTrue(TEXT("The last source initializes"), Manager->TryInitializeInjectedInstanceData(*Data));
		Test.TestTrue(TEXT("The last source spawns"), Manager->TrySpawnPendingInjectedInstances(*Data, 2));
		Test.TestEqual(TEXT("The last source maps its entities"), int32(Data->NumValidInstances), 2);
		const int32 NumSources = Manager->GetAllInstanceData().Num();
		Test.AddExpectedMessage(TEXT("cannot create an injected source"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
		FInstancedActorsInstanceIndex Rejected;
		Test.TestNull(TEXT("One source past the limit is rejected"), Seed(AInstancedActorsInjectedTestReplacementActor::StaticClass(), MakeInput(0, 1), Rejected));
		Test.TestEqual(TEXT("A rejected source is not added"), Manager->GetAllInstanceData().Num(), NumSources);
		Test.TestTrue(TEXT("The existing source still accepts appends"), Seed(SourceClass, MakeInput(2, 1), Rejected) == Data);
		Subsystem->Tick(0.0f);
		Test.TestEqual(TEXT("The append spawns on the last source"), int32(Data->NumValidInstances), 3);
		Test.TestEqual(TEXT("No ensure was reached"), EnsureCount, 0);
		return !Test.HasAnyErrors();
	}

	if (Parameters == TEXT("Churn"))
	{
		FInstancedActorsInstanceIndex First;
		UInstancedActorsInjectedTestData* Data = Seed(SourceClass, MakeInput(0, 4), First);
		if (!Test.TestNotNull(TEXT("The population is accepted"), Data)) { return false; }
		TArray<bool> Live;
		Live.Init(true, 4);
		Subsystem->Tick(0.0f);
		TSet<FMassEntityHandle> EverSpawned;
		TArray<FMassEntityTemplateID> RetiredTemplates;
		for (int32 Cycle = 0; Cycle < 25; ++Cycle)
		{
			FInstancedActorsInstanceIndex Appended;
			if (!Test.TestTrue(TEXT("Each cycle appends to the same source"), Seed(SourceClass, MakeInput(Live.Num(), 4), Appended) == Data)) { return false; }
			Test.TestEqual(TEXT("Each cycle appends after every earlier slot"), Appended.GetIndex(), Live.Num());
			for (int32 Index = 0; Index < 4; ++Index) { Live.Add(true); }
			Subsystem->Tick(0.0f);
			Remove(*Data, Live, { Appended.GetIndex(), Appended.GetIndex() + 2 });
			Subsystem->Tick(0.0f);
			EntityManager.FlushCommands();
			for (FMassEntityHandle Entity : Data->Entities) { if (Entity.IsSet()) { EverSpawned.Add(Entity); } }
			CheckLiveSet(*Data, Live, *FString::Printf(TEXT("Cycle %d"), Cycle));
			Test.TestEqual(TEXT("Each life has one visualization"), Data->GetVisualizationCount(), 1);
			if (Cycle % 5 == 4)
			{
				RetiredTemplates.Add(Data->EntityTemplateID);
				Manager->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
				EntityManager.FlushCommands();
				for (FMassEntityHandle Entity : EverSpawned) { Test.TestFalse(TEXT("Restart destroys every earlier entity"), EntityManager.IsEntityValid(Entity)); }
				Test.TestEqual(TEXT("Restart releases the visualizations"), Data->GetVisualizationCount(), 0);
				Test.TestNull(TEXT("Restart releases the finalized template"), Templates.FindTemplateFromTemplateID(RetiredTemplates.Last()));
				RestartManager(*Manager);
				Subsystem->Tick(0.0f);
				if (!Test.TestTrue(TEXT("The manager restarts"), Manager->HasSpawnedEntities())) { return false; }
				CheckLiveSet(*Data, Live, *FString::Printf(TEXT("Restart %d"), Cycle));
			}
		}
		Manager->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
		EntityManager.FlushCommands();
		for (FMassEntityHandle Entity : EverSpawned) { Test.TestFalse(TEXT("Final teardown destroys every entity"), EntityManager.IsEntityValid(Entity)); }
		Test.TestEqual(TEXT("Final teardown releases the visualizations"), Data->GetVisualizationCount(), 0);
		Test.TestEqual(TEXT("Final teardown releases component routing"), Manager->GetTestComponentCount(), 0);
		Test.TestFalse(TEXT("Final teardown leaves no pending work"), Manager->HasPendingInjectedInstanceWork());
		Test.TestEqual(TEXT("Hooks balance over the churn"), Data->DespawnCount, 6);
		Test.TestEqual(TEXT("No ensure was reached"), EnsureCount, 0);
		return !Test.HasAnyErrors();
	}

	if (Parameters == TEXT("CancellationChurn"))
	{
		FInstancedActorsInstanceIndex First;
		UInstancedActorsInjectedTestData* Data = Seed(SourceClass, MakeInput(0, 2), First);
		if (!Test.TestNotNull(TEXT("The population is accepted"), Data)) { return false; }
		TArray<bool> Live;
		Live.Init(true, 2);
		Remove(*Data, Live, { 0, 1 });
		for (int32 Cycle = 0; Cycle < 100; ++Cycle)
		{
			FInstancedActorsInstanceIndex Appended;
			Test.TestTrue(TEXT("Each canceled add is accepted first"), Seed(SourceClass, MakeInput(Live.Num(), 1), Appended) == Data);
			Live.Add(true);
			Remove(*Data, Live, { Appended.GetIndex() });
		}
		Subsystem->Tick(0.0f);
		Test.TestEqual(TEXT("Canceled records still consume their slots"), int32(Data->NumInstances), Live.Num());
		Test.TestTrue(TEXT("Canceled records leave no replicated chunks"), Data->GetReplicatedInjectedTransformChunks().IsEmpty());
		FInstancedActorsInstanceIndex Appended;
		Test.TestTrue(TEXT("A live add follows the canceled churn"), Seed(SourceClass, MakeInput(Live.Num(), 1), Appended) == Data);
		Test.TestEqual(TEXT("The live add follows every canceled slot"), Appended.GetIndex(), Live.Num());
		Live.Add(true);
		Subsystem->Tick(0.0f);
		CheckLiveSet(*Data, Live, *Parameters);
		Test.TestFalse(TEXT("No pending work is left"), Manager->HasPendingInjectedInstanceWork());
		Test.TestEqual(TEXT("No ensure was reached"), EnsureCount, 0);
		return !Test.HasAnyErrors();
	}

	// ClientOutOfOrder: receive chunk 1 before chunk 0
	TStrongObjectPtr<UInstancedActorsInjectedTestData> Data(NewObject<UInstancedActorsInjectedTestData>(Manager));
	Manager->OnSubobjectCreatedFromReplication(Data.Get());
	DeliverInjectedSource(*Data, 1, 1, SourceClass);
	const TArray<FTransform> Received = MakeInput(0, 35);
	DeliverInjectedTransforms(*Data, 32, MakeArrayView(Received).Right(3));
	Subsystem->Tick(0.0f);
	if (!Test.TestEqual(TEXT("A later chunk keeps absolute slots"), Data->Entities.Num(), 35)) { return false; }
	for (int32 Index = 0; Index < 35; ++Index) { Test.TestEqual(FString::Printf(TEXT("Only the received chunk is mapped at %d"), Index), Data->Entities[Index].IsSet(), Index >= 32); }
	DeliverInjectedTransforms(*Data, 0, MakeArrayView(Received).Left(32));
	Subsystem->Tick(0.0f);
	Test.TestEqual(TEXT("The earlier chunk fills its slots"), Data->Entities.Num(), 35);
	Test.TestEqual(TEXT("Every received record is valid"), int32(Data->NumValidInstances), 35);
	for (int32 Index = 0; Index < Data->Entities.Num(); ++Index)
	{
		const FMassEntityHandle Entity = Data->Entities[Index];
		if (!Test.TestTrue(TEXT("Every received slot is alive"), EntityManager.IsEntityValid(Entity))) { continue; }
		Test.TestTrue(TEXT("Received transforms land at their absolute slot"), EntityManager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform().GetLocation().Equals(Received[Index].GetLocation(), 1.0));
	}
	Test.TestEqual(TEXT("Each received batch notifies once"), Data->BatchHookCount, 2);
	Test.TestEqual(TEXT("No ensure was reached"), EnsureCount, 0);
	return !Test.HasAnyErrors();
}

bool FInstancedActorsInjectedBoundaryLimitsTest::RunTest(const FString& Parameters)
{
	return RunLimitsAndStressCase(*this, Parameters);
}

bool FInstancedActorsInjectedStressTest::RunTest(const FString& Parameters)
{
	return RunLimitsAndStressCase(*this, Parameters);
}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

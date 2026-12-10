// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedActorsInjectedTestFixture.h"
#include "InstancedActorsIteration.h"
#include "InstancedActorsRepresentationSubsystem.h"
#include "InstancedActorsSettingsTypes.h"
#include "Async/Async.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "EditorWorldUtils.h"
#include "Elements/SMInstance/SMInstanceManager.h"
#include "Engine/StaticMesh.h"
#include "MassRepresentationTypes.h"
#include "Misc/OutputDeviceNull.h"
#include "Misc/StringOutputDevice.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::InstancedActorsTestSuite::Private
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FInstancedActorsInjectedComponentSlotTest, "System.InstancedActors.Injected.ComponentSlots", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FInstancedActorsInjectedComponentSlotTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Scenario : { TEXT("MatchingIDs"), TEXT("SwappedIDs"), TEXT("SparseIDs"), TEXT("ReverseRegistration"),
		TEXT("Reregister"), TEXT("ForeignData"), TEXT("OffThreadCollisionLookup"), TEXT("DisabledHydrationCollisionLookup") })
	{
		OutBeautifiedNames.Add(Scenario);
		OutTestCommands.Add(Scenario);
	}
}

bool FInstancedActorsInjectedComponentSlotTest::RunTest(const FString& Parameters)
{
	FTestConsoleVariable Hydration(TEXT("IA.InstantHydrationViaPhysicsQueriesEnabled"));
	Hydration.Set(Parameters == TEXT("DisabledHydrationCollisionLookup") ? TEXT("0") : TEXT("1"));

	FInjectedTestWorld TestWorld(*this);
	if (!TestWorld.Create()) { return false; }
	UWorld* World = TestWorld.GetWorld();
	auto* Manager = World->SpawnActor<AInstancedActorsInjectedTestManager>();
	auto* Representation = World->GetSubsystem<UInstancedActorsRepresentationSubsystem>();
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!TestNotNull(TEXT("The test manager exists"), Manager)
		|| !TestNotNull(TEXT("The representation subsystem exists"), Representation)
		|| !TestNotNull(TEXT("The fixture mesh exists"), Mesh))
	{
		return false;
	}

	TArray<TObjectPtr<UInstancedActorsInjectedTestData>> Data;
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> Components;
	TArray<FStaticMeshInstanceVisualizationDescHandle> VisualHandles;
	ON_SCOPE_EXIT
	{
		for (int32 Slot = 0; Slot < Components.Num(); ++Slot)
		{
			if (Manager->GetTestComponentSlot(*Components[Slot]) != INDEX_NONE) { Manager->UnregisterInstanceDatasComponent(*Components[Slot]); }
			Data[Slot]->ClearTestCollisionMapping();
			if (VisualHandles[Slot].IsValid()) { Representation->RemoveVisualDesc(VisualHandles[Slot]); }
			Components[Slot]->DestroyComponent();
		}
	};
	for (int32 Slot = 0; Slot < 2; ++Slot)
	{
		auto* Item = NewObject<UInstancedActorsInjectedTestData>(Manager);
		Item->ID = Parameters == TEXT("MatchingIDs") ? Slot : Parameters == TEXT("SwappedIDs") ? 1 - Slot : 7 + Slot * 34;
		Item->ActorClass = AActor::StaticClass();
		Manager->AddTestInstanceData(*Item);
		for (int32 Index = 0; Index < 3; ++Index) { Item->InstanceTransforms.Add(FTransform(FVector(Index * 100, Slot * 100, 0))); }
		Item->SetupLoadedInstances();
		Data.Add(Item);
		auto* Component = NewObject<UInstancedStaticMeshComponent>(Manager);
		Component->SetStaticMesh(Mesh);
		Components.Add(Component);
		FStaticMeshInstanceVisualizationDesc Desc;
		Desc.Meshes.AddDefaulted_GetRef().Mesh = Mesh;
		VisualHandles.Add(Representation->AddVisualDescWithISMComponent(Desc, *Component));
		const FMassISMCSharedData* SharedData = Representation->GetISMCSharedDataForInstancedStaticMesh(Component);
		if (!TestNotNull(TEXT("The component has real representation shared data"), SharedData)) { return false; }
		Item->SetTestCollisionMapping(*Component, SharedData->GetComponentInstanceIdTouchCounter(), Slot + 1);
	}

	if (Parameters == TEXT("ForeignData"))
	{
		auto* OtherManager = World->SpawnActor<AInstancedActorsInjectedTestManager>();
		if (!TestNotNull(TEXT("The other manager exists"), OtherManager)) { return false; }
		int32 ForeignEnsures = 0;
		{
			FScopedEnsureHandler EnsureGuard([&](const FEnsureHandlerArgs& Args)
			{
				if (FString(Args.Message).StartsWith(OtherManager->GetPathName() + TEXT(": cannot register components for ")))
				{
					++ForeignEnsures;
					return true;
				}
				return false;
			});
			OtherManager->RegisterInstanceDatasComponents(*Data[0], MakeArrayView(Components.GetData(), 1));
		}
		TestEqual(TEXT("Foreign component registration fired its ensure diagnostic"), ForeignEnsures, 1);
		TestEqual(TEXT("Data absent from this manager cannot register components"), OtherManager->GetTestComponentSlot(*Components[0]), INDEX_NONE);
		if (OtherManager->GetTestComponentSlot(*Components[0]) != INDEX_NONE) { OtherManager->UnregisterInstanceDatasComponent(*Components[0]); }
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("OffThreadCollisionLookup") || Parameters == TEXT("DisabledHydrationCollisionLookup"))
	{
		Manager->RegisterInstanceDatasComponents(*Data[0], MakeArrayView(Components.GetData(), 1));
		if (Parameters == TEXT("OffThreadCollisionLookup"))
		{
			// Process-wide one-time latch may already be set by a prior run in the same session, so allow 0 or 1 occurrence
			AddExpectedMessage(TEXT("Rejected off-thread InstancedActors collision resolve"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);
		}
		const int32 WorkerResult = Async(EAsyncExecution::Thread, [&]()
		{
			return Manager->ConvertCollisionIndexToInstanceIndex(1, Components[0]);
		}).Get();
		TestEqual(TEXT("Off-thread or disabled-hydration collision lookup returns INDEX_NONE"), WorkerResult, INDEX_NONE);
		return !HasAnyErrors();
	}

	for (int32 Order = 0; Order < 2; ++Order)
	{
		const int32 Slot = Parameters == TEXT("ReverseRegistration") ? 1 - Order : Order;
		Manager->RegisterInstanceDatasComponents(*Data[Slot], MakeArrayView(Components.GetData() + Slot, 1));
	}
	auto CheckResolution = [&](int32 Slot)
	{
		const int32 RegisteredSlot = Manager->GetTestComponentSlot(*Components[Slot]);
		TestEqual(TEXT("Registration stores the array slot rather than the saved ID"), RegisteredSlot, Slot);
		FTransform SelectedTransform;
		TestTrue(TEXT("Editor selection resolves an instance"), static_cast<ISMInstanceManager*>(Manager)->GetSMInstanceTransform(FSMInstanceId{ Components[Slot], Slot + 1 }, SelectedTransform, false));
		TestTrue(TEXT("Editor selection resolves the correct data and instance"), SelectedTransform.Equals(FTransform(FVector((Slot + 1) * 100, Slot * 100, 0))));
		TestTrue(TEXT("Saved ID lookup is unchanged"), Manager->FindInstanceDataByID(Data[Slot]->ID) == Data[Slot]);
		if (RegisteredSlot == Slot)
		{
			TestEqual(TEXT("Collision lookup packs the data slot and mapped instance index"), Manager->ConvertCollisionIndexToInstanceIndex(1, Components[Slot]), FInstancedActorsInstanceIndex::BuildCompositeIndex(Slot, Slot + 1));
			TestEqual(TEXT("An empty collision entry remains invalid"), Manager->ConvertCollisionIndexToInstanceIndex(0, Components[Slot]), INDEX_NONE);
			TestEqual(TEXT("An out of range collision entry remains invalid"), Manager->ConvertCollisionIndexToInstanceIndex(2, Components[Slot]), INDEX_NONE);
		}
	};
	CheckResolution(0);
	CheckResolution(1);
	if (Parameters == TEXT("Reregister"))
	{
		Manager->UnregisterInstanceDatasComponent(*Components[0]);
		TestEqual(TEXT("Unregistration removes collision routing"), Manager->ConvertCollisionIndexToInstanceIndex(1, Components[0]), INDEX_NONE);
		CheckResolution(1);
		Manager->RegisterInstanceDatasComponents(*Data[0], MakeArrayView(Components.GetData(), 1));
		Manager->RegisterInstanceDatasComponents(*Data[0], MakeArrayView(Components.GetData(), 1));
		CheckResolution(0);
		CheckResolution(1);
	}
	return !HasAnyErrors();
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FInstancedActorsInjectedQueriesAndContractsTest, "System.InstancedActors.Injected.QueriesAndContracts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FInstancedActorsInjectedQueriesAndContractsTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Name : { TEXT("IterationManager"), TEXT("IterationManagerContext"), TEXT("IterationPredicate"),
		TEXT("IterationSubsystem"), TEXT("IterationQueries"), TEXT("IterationEarlyExit"), TEXT("IterationNestedBeforeSpawn"),
		TEXT("DetachedAndInjectedQueries"), TEXT("CompactInstancesGameWorldGuard"), TEXT("CompactInstancesEditorNullSlot") })
	{
		OutBeautifiedNames.Add(Name);
		OutTestCommands.Add(Name);
	}
}

bool FInstancedActorsInjectedQueriesAndContractsTest::RunTest(const FString& Parameters)
{
	FTestConsoleVariable EnableInjection(TEXT("IA.EnableExperimentalInstanceInjection"));
	EnableInjection.Set(TEXT("1"));
	FTestConsoleVariable DeferSpawning(TEXT("IA.DeferSpawnEntities"));
	DeferSpawning.Set(TEXT("1"));
	FTestConsoleVariable Hydration(TEXT("IA.InstantHydrationViaPhysicsQueriesEnabled"));
	Hydration.Set(TEXT("1"));

	if (Parameters == TEXT("CompactInstancesEditorNullSlot"))
	{
		// Verify CompactInstances skips null slots cleanly in an editor world
		const FName WorldName = MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("InstancedActorsCompactTestWorld"));
		UWorld::InitializationValues InitValues;
		UWorld* EditorWorld = UWorld::CreateWorld(EWorldType::Editor, false, WorldName, nullptr, false, SP_NumPlatforms, &InitValues, true);
		FScopedEditorWorld Scope(EditorWorld, InitValues);
		auto* Manager = EditorWorld->SpawnActor<AInstancedActorsInjectedTestManager>();
		if (!TestNotNull(TEXT("Editor manager exists"), Manager)) { return false; }

		// Slot 0: null slot; Slot 1: cooked data with one removed instance and one live instance
		Manager->PadTestSlots(1);
		UInstancedActorsData& Data = Manager->GetOrCreateActorInstanceData(AInstancedActorsInjectedTestMeshActor::StaticClass(), FInstancedActorsTagSet(), false);
		const FInstancedActorsInstanceHandle First = Data.AddInstance(FTransform(FVector(100, 0, 0)), false);
		Data.AddInstance(FTransform(FVector(200, 0, 0)), false);
		Data.RemoveInstance(First);
		TestEqual(TEXT("Slot 0 is null before compaction"), Manager->GetAllInstanceData()[0].Get(), static_cast<UInstancedActorsData*>(nullptr));
		TestEqual(TEXT("Data has one free instance before compaction"), Data.GetNumFreeInstances(), 1);

		FStringOutputDevice Output;
		Manager->CompactInstances(Output);
		TestEqual(TEXT("Editor compaction skips null slot and compacts live data"), Data.InstanceTransforms.Num(), 1);
		TestEqual(TEXT("Editor compaction zeroes free instances"), Data.GetNumFreeInstances(), 0);
		TestEqual(TEXT("Editor compaction retains surviving transform"), Data.InstanceTransforms[0].GetLocation(), FVector(200, 0, 0));
		return !HasAnyErrors();
	}

	FInjectedTestWorld TestWorld(*this);
	if (!TestWorld.Create()) { return false; }
	UWorld* World = TestWorld.GetWorld();
	auto* Manager = World->SpawnActor<AInstancedActorsInjectedTestManager>();
	if (!TestNotNull(TEXT("Manager exists"), Manager)) { return false; }
	const TSubclassOf<AActor> SourceClass = AInstancedActorsInjectedTestSourceActor::StaticClass();
	const TSubclassOf<AActor> OtherClass = AInstancedActorsInjectedTestReplacementActor::StaticClass();

	if (Parameters == TEXT("CompactInstancesGameWorldGuard"))
	{
		UInstancedActorsData& Data = Manager->GetOrCreateActorInstanceData(SourceClass, FInstancedActorsTagSet(), false);
		const FInstancedActorsInstanceHandle First = Data.AddInstance(FTransform(FVector(100, 0, 0)), false);
		Data.AddInstance(FTransform(FVector(200, 0, 0)), false);
		Data.RemoveInstance(First);
		Data.SetupLoadedInstances();
		Manager->SetupLoadedInstances();
		if (!TestWorld.BeginPlay()) { return false; }

		const int32 NumTransformsBefore = Data.InstanceTransforms.Num();
		const int32 NumFreeBefore = Data.GetNumFreeInstances();
		FStringOutputDevice Output;
		Manager->CompactInstances(Output);
		TestTrue(TEXT("Game-world compaction logs rejection warning"), Output.Contains(TEXT("not supported in game worlds")));
		TestEqual(TEXT("Game-world compaction does not mutate transforms"), Data.InstanceTransforms.Num(), NumTransformsBefore);
		TestEqual(TEXT("Game-world compaction preserves free instance count"), Data.GetNumFreeInstances(), NumFreeBefore);
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("DetachedAndInjectedQueries"))
	{
		// Verify FindActor, FindOrCreateActor, GetRepresentedClass, and HasInstancesOfClass across null (detached) slots and live injected slots
		Manager->SetRole(ROLE_SimulatedProxy);
		UInstancedActorsData& Cooked = Manager->GetOrCreateActorInstanceData(AActor::StaticClass(), FInstancedActorsTagSet(), false);
		Cooked.AddInstance(FTransform(FVector(50, 0, 0)), false);
		Cooked.SetupLoadedInstances();
		Manager->SetupLoadedInstances();
		if (!TestWorld.BeginPlay()) { return false; }
		Manager->RequestRegistration();
		UInstancedActorsSubsystem* Subsystem = UInstancedActorsSubsystem::Get(World);
		Subsystem->Tick(0.0f);

		// Configure SourceClass -> OtherClass override so HasInstancesOfClass tests effective class matching
		FSharedStruct SourceSettings = Subsystem->GetOrCompileSettingsForActorClass(SourceClass);
		SourceSettings.Get<FInstancedActorsSettings>().bOverride_ActorClass = true;
		SourceSettings.Get<FInstancedActorsSettings>().ActorClass = OtherClass;

		TStrongObjectPtr<UInstancedActorsInjectedTestData> Slot1(NewObject<UInstancedActorsInjectedTestData>(Manager));
		TStrongObjectPtr<UInstancedActorsInjectedTestData> Slot2(NewObject<UInstancedActorsInjectedTestData>(Manager));
		Manager->OnSubobjectCreatedFromReplication(Slot1.Get());
		Manager->OnSubobjectCreatedFromReplication(Slot2.Get());
		DeliverInjectedSource(*Slot1, 1, 10, SourceClass);
		DeliverInjectedSource(*Slot2, 2, 11, SourceClass);
		const FTransform T1(FVector(500, 0, 0));
		const FTransform T2(FVector(1500, 0, 0));
		DeliverInjectedTransforms(*Slot1, 0, MakeArrayView(&T1, 1));
		DeliverInjectedTransforms(*Slot2, 0, MakeArrayView(&T2, 1));
		Subsystem->Tick(0.0f);
		if (!TestEqual(TEXT("Both injected slots materialized"), Slot1->Entities.Num() + Slot2->Entities.Num(), 2)) { return false; }

		// Detach slot 1 to create a null slot between slot 0 (cooked) and slot 2 (live injected)
		Manager->OnSubobjectDestroyFromReplication(Slot1.Get());
		TestNull(TEXT("Detached slot 1 is null"), Manager->GetAllInstanceData()[1].Get());
		TestTrue(TEXT("Slot 2 remains live"), Manager->GetAllInstanceData()[2] == Slot2.Get());

		const int32 NullSlotComposite = FInstancedActorsInstanceIndex::BuildCompositeIndex(1, 0);
		const int32 LiveSlotComposite = FInstancedActorsInstanceIndex::BuildCompositeIndex(2, 0);
		const FActorInstanceHandle NullSlotHandle = FActorInstanceHandle::MakeDehydratedActorHandle(*Manager, NullSlotComposite);
		const FActorInstanceHandle LiveSlotHandle = FActorInstanceHandle::MakeDehydratedActorHandle(*Manager, LiveSlotComposite);

		TestNull(TEXT("FindActor returns null safely for a detached null slot"), Manager->FindActor(NullSlotHandle));
		TestNull(TEXT("GetRepresentedClass returns null safely for a detached null slot"), Manager->GetRepresentedClass(NullSlotComposite));
		TestTrue(TEXT("GetRepresentedClass returns the effective class for a live injected slot"), Manager->GetRepresentedClass(LiveSlotComposite) == OtherClass);

		int32 NullSlotFindOrCreateEnsures = 0;
		{
			FScopedEnsureHandler EnsureGuard([&](const FEnsureHandlerArgs& Args)
			{
				if (FString(Args.Message).Contains(TEXT("Unable to fetch a valid UInstancedActorsData")))
				{
					++NullSlotFindOrCreateEnsures;
					return true;
				}
				return false;
			});
			TestNull(TEXT("FindOrCreateActor returns null safely for a detached null slot"), Manager->FindOrCreateActor(NullSlotHandle));
		}
		TestEqual(TEXT("FindOrCreateActor fires its missing-data ensure for a detached null slot"), NullSlotFindOrCreateEnsures, 1);

		// Attach a live actor to slot 2 and verify FindActor resolves it
		AActor* HydratedActor = World->SpawnActor<AActor>();
		HydratedActor->SetRole(ROLE_SimulatedProxy);
		Slot2->SetReplicatedActor(FInstancedActorsInstanceIndex(0), *HydratedActor);
		TestTrue(TEXT("FindActor resolves hydrated actor on live injected slot"), Manager->FindActor(LiveSlotHandle) == HydratedActor);

		// HasInstancesOfClass must skip null slot 1 cleanly and match slot 2's effective ActorClass
		const EInstancedActorsBulkLODMask AllIncludingInitial = static_cast<EInstancedActorsBulkLODMask>(0xff);
		const FBox AroundSlot2(FVector(1400, -100, -100), FVector(1600, 100, 100));
		const FBox AroundSlot1(FVector(400, -100, -100), FVector(600, 100, 100));
		TestTrue(TEXT("HasInstancesOfClass matches the live injected effective ActorClass"), Manager->HasInstancesOfClass(AroundSlot2, OtherClass, false, AllIncludingInitial));
		TestTrue(TEXT("Subsystem HasInstancesOfClass finds the live injected instance"), Subsystem->HasInstancesOfClass(AroundSlot2, OtherClass, false, AllIncludingInitial));
		TestFalse(TEXT("HasInstancesOfClass skips detached null slot"), Manager->HasInstancesOfClass(AroundSlot1, OtherClass, false, AllIncludingInitial));
		TestFalse(TEXT("HasInstancesOfClass filters out mismatched LOD masks"), Manager->HasInstancesOfClass(AroundSlot2, OtherClass, false, EInstancedActorsBulkLODMask::Low));
		return !HasAnyErrors();
	}

	// Iteration game-thread & mutation-guard contract
	UInstancedActorsData& Data = Manager->GetOrCreateActorInstanceData(SourceClass, FInstancedActorsTagSet(), false);
	Data.AddInstance(FTransform(FVector(100, 0, 0)), false);
	Data.AddInstance(FTransform(FVector(200, 0, 0)), false);
	Data.SetupLoadedInstances();
	Manager->SetupLoadedInstances();
	if (!TestWorld.BeginPlay()) { return false; }
	Manager->RequestRegistration();
	UInstancedActorsSubsystem* Subsystem = Manager->GetInstancedActorSubsystem();
	if (!TestNotNull(TEXT("Manager is registered"), Subsystem)) { return false; }
	if (Parameters != TEXT("IterationNestedBeforeSpawn"))
	{
		Subsystem->Tick(0.0f);
		if (!TestTrue(TEXT("Population spawned"), Manager->HasSpawnedEntities())) { return false; }
	}
	const FBox Bounds(FVector(-1000), FVector(1000));
	const FTransform AddedTransform(FVector(300, 0, 0));
	auto ReadOnly = [](const FInstancedActorsInstanceHandle&, const FTransform&, FInstancedActorsIterationContext&) { return true; };

	int32 Visited = 0;
	auto Visit = [&](const FInstancedActorsInstanceHandle&, const FTransform&, FInstancedActorsIterationContext&)
	{
		++Visited;
		TestTrue(TEXT("Callbacks run on the game thread"), IsInGameThread());
		TestFalse(TEXT("Injection is rejected during iteration"), Manager->InjectActorInstance(SourceClass, AddedTransform).IsValid());
		if (Parameters == TEXT("IterationNestedBeforeSpawn"))
		{
			TestTrue(TEXT("Nested source iteration completes"), Manager->ForEachInstance(ReadOnly));
			TestFalse(TEXT("Nested scope preserves the outer guard"), Manager->InjectActorInstance(SourceClass, AddedTransform).IsValid());
		}
		return Parameters != TEXT("IterationEarlyExit");
	};
	if (Parameters == TEXT("IterationManagerContext"))
	{
		FScopedInstancedActorsIterationContext Context;
		TestTrue(TEXT("Iteration with caller context completes"), Manager->ForEachInstance(Visit, Context));
	}
	else if (Parameters == TEXT("IterationPredicate"))
	{
		FScopedInstancedActorsIterationContext Context;
		int32 PredicateCalls = 0;
		auto Predicate = [&](const UInstancedActorsData&)
		{
			++PredicateCalls;
			TestTrue(TEXT("Predicate runs on the game thread"), IsInGameThread());
			TestFalse(TEXT("Injection is rejected during the predicate"), Manager->InjectActorInstance(SourceClass, AddedTransform).IsValid());
			return true;
		};
		TestTrue(TEXT("Filtered iteration completes"), Manager->ForEachInstance(Visit, Context, AInstancedActorsManager::FInstancedActorDataPredicateFunc(Predicate)));
		TestEqual(TEXT("The source predicate ran"), PredicateCalls, 1);
	}
	else if (Parameters == TEXT("IterationSubsystem")) { Subsystem->ForEachInstance(Bounds, Visit); }
	else if (Parameters == TEXT("IterationQueries"))
	{
		const EInstancedActorsBulkLODMask AllIncludingInitial = static_cast<EInstancedActorsBulkLODMask>(0xff);
		TestTrue(TEXT("Manager query finds the population"), Manager->HasInstancesOfClass(Bounds, SourceClass, false, AllIncludingInitial));
		TestTrue(TEXT("Subsystem query finds the population"), Subsystem->HasInstancesOfClass(Bounds, SourceClass, false, AllIncludingInitial));
	}
	else { TestEqual(TEXT("Iteration reports early termination"), Manager->ForEachInstance(Visit), Parameters != TEXT("IterationEarlyExit")); }

	if (Parameters != TEXT("IterationQueries")) { TestEqual(TEXT("Expected callbacks ran"), Visited, Parameters == TEXT("IterationEarlyExit") ? 1 : 2); }
	TestTrue(TEXT("Injection succeeds after the guard is restored"), Manager->InjectActorInstance(SourceClass, AddedTransform).IsValid());
	return !HasAnyErrors();
}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

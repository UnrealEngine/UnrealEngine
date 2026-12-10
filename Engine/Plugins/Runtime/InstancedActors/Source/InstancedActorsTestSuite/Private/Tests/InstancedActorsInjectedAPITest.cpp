// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedActorsInjectedTestFixture.h"
#include "InstancedActorsIteration.h"
#include "InstancedActorsSettingsTypes.h"
#include "Components/SceneComponent.h"
#include "GameFramework/Pawn.h"
#include "MassCommonFragments.h"
#include "Mass/EntityManager.h"
#include "Mass/ExecutionContext.h"
#include "Mass/ObserverManager.h"
#include "Mass/ObserverNotificationTypes.h"
#include "Misc/ArchiveMD5.h"
#include "Subsystems/SubsystemCollection.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::InstancedActorsTestSuite::Private
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FInstancedActorsInjectedAPITest, "System.InstancedActors.Injected.API", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FInstancedActorsInjectedAPITest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Name : { TEXT("Disabled"), TEXT("MultipleSources"), TEXT("EmptyManager"), TEXT("Accepted"), TEXT("BeforeRegistration"),
		TEXT("ReadinessAndAuthority"), TEXT("SourceTags"), TEXT("RepeatedAdds"), TEXT("DisableAfterAcceptance"), TEXT("InvalidInput"),
		TEXT("DestroyPendingHandle"), TEXT("LocalTransform"), TEXT("WorldTransform"),
		TEXT("IterationCallback"), TEXT("WrongWorldTarget"), TEXT("WrongSubsystemTarget"), TEXT("TickBudget") })
	{
		OutBeautifiedNames.Add(Name);
		OutTestCommands.Add(Name);
	}
}

bool FInstancedActorsInjectedAPITest::RunTest(const FString& Parameters)
{
	FTestConsoleVariable EnableAdds(TEXT("IA.EnableExperimentalInstanceInjection"));
	TestFalse(TEXT("Experimental adds default to disabled"), EnableAdds.Get().ToBool());
	FTestConsoleVariable DeferSpawning(TEXT("IA.DeferSpawnEntities"));
	DeferSpawning.Set(TEXT("1"));
	FTestConsoleVariable ReleaseTemplates(TEXT("IA.EnableReleasingEntityTemplatesAndExemplarActors"));
	ReleaseTemplates.Set(TEXT("1"));

	FInjectedTestWorld TestWorld(*this);
	if (!TestWorld.Create()) { return false; }
	UWorld* World = TestWorld.GetWorld();
	auto* Manager = World->SpawnActor<AInstancedActorsInjectedTestManager>();
	if (!TestNotNull(TEXT("The existing manager is available"), Manager)) { return false; }
	if (Parameters == TEXT("InvalidInput")) { Manager->GetRootComponent()->SetMobility(EComponentMobility::Movable); }

	AInstancedActorsManager& API = *Manager;
	const FTransform ManagerTransform(FRotator(0, 45, 0), FVector(-1000, 2000, 3000), FVector(2));
	Manager->SetActorTransform(ManagerTransform);
	const TSubclassOf<AActor> SourceClass = AInstancedActorsInjectedTestSourceActor::StaticClass();
	const TSubclassOf<AActor> OtherClass = AInstancedActorsInjectedTestReplacementActor::StaticClass();
	const FTransform LocalTransform(FRotator(0, 30, 0), FVector(-100, 20, 30), FVector(3));
	const FTransform WorldTransform = LocalTransform * ManagerTransform;

	if (Parameters == TEXT("EmptyManager"))
	{
		Manager->SetupLoadedInstances();
		if (!TestWorld.BeginPlay()) { return false; }
		UInstancedActorsSubsystem* Subsystem = UInstancedActorsSubsystem::Get(World);
		if (!TestNotNull(TEXT("The subsystem is available"), Subsystem)) { return false; }
		Manager->RequestRegistration();
		Subsystem->Tick(0.0f);
		if (!TestTrue(TEXT("An empty manager completes startup"), Manager->HasSpawnedEntities())) { return false; }
		TestTrue(TEXT("No source is preseeded"), Manager->GetAllInstanceData().IsEmpty());
		EnableAdds.Set(TEXT("1"));
		const FTransform TargetTransform(FVector(-10000, 22000, 123));
		if (!TestTrue(TEXT("An existing empty manager accepts a public add"), API.InjectActorInstance(SourceClass, TargetTransform).IsValid())) { return false; }
		if (!TestEqual(TEXT("The add creates one injected source"), Manager->GetAllInstanceData().Num(), 1)) { return false; }
		UInstancedActorsData* Data = Manager->GetAllInstanceData()[0];
		TestTrue(TEXT("The source is injected"), Data->IsInjectedInstanceData() && Data->GetInjectedSourceActorClass() == SourceClass);
		TestEqual(TEXT("Acceptance defers spawning"), Data->NumInstances, uint16(0));
		Subsystem->Tick(0.0f);
		if (!TestEqual(TEXT("The accepted record materializes"), Data->Entities.Num(), 1)) { return false; }
		TestTrue(TEXT("The world transform is preserved"), Manager->GetMassEntityManagerChecked().GetFragmentDataChecked<FTransformFragment>(Data->Entities[0]).GetTransform().Equals(TargetTransform));
		TestFalse(TEXT("The request is consumed"), Manager->HasPendingInjectedInstanceWork());
		const TArray<FMassEntityHandle> Entities = Data->Entities;
		Subsystem->Tick(0.0f);
		TestTrue(TEXT("The record is not replayed"), Data->Entities == Entities);
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("WrongWorldTarget") || Parameters == TEXT("WrongSubsystemTarget") || Parameters == TEXT("TickBudget"))
	{
		EnableAdds.Set(TEXT("1"));
		Manager->SetupLoadedInstances();
		AInstancedActorsInjectedTestManager* SecondManager = nullptr;
		if (Parameters == TEXT("TickBudget"))
		{
			SecondManager = World->SpawnActor<AInstancedActorsInjectedTestManager>();
			SecondManager->SetupLoadedInstances();
		}
		if (!TestWorld.BeginPlay()) { return false; }
		UInstancedActorsSubsystem* Subsystem = UInstancedActorsSubsystem::Get(World);
		if (!TestNotNull(TEXT("The subsystem is available"), Subsystem)) { return false; }

		if (Parameters == TEXT("WrongWorldTarget"))
		{
			FInjectedTestWorld OtherWorld(*this);
			if (!OtherWorld.Create()) { return false; }
			auto* ForeignManager = OtherWorld.GetWorld()->SpawnActor<AInstancedActorsInjectedTestManager>();
			ForeignManager->SetupLoadedInstances();
			if (!OtherWorld.BeginPlay()) { return false; }
			const FInstancedActorsInstanceHandle Single = Subsystem->InjectActorInstance(SourceClass, WorldTransform, FInstancedActorsTagSet(), ForeignManager);
			TestFalse(TEXT("Explicit target in a different world is rejected"), Single.IsValid());
			const TArray<FInstancedActorsInstanceHandle> Batch = Subsystem->InjectActorInstances(SourceClass, MakeArrayView(&WorldTransform, 1), FInstancedActorsTagSet(), ForeignManager);
			TestEqual(TEXT("Batch preserves input count on wrong-world target"), Batch.Num(), 1);
			TestFalse(TEXT("Batch rejects explicit target in a different world"), Batch[0].IsValid());
			TestTrue(TEXT("Foreign manager receives no injected data"), ForeignManager->GetAllInstanceData().IsEmpty());
			return !HasAnyErrors();
		}
		if (Parameters == TEXT("WrongSubsystemTarget"))
		{
			Manager->RequestRegistration();
			TGuardValue<TWeakObjectPtr<UWorld>> CreationWorldGuard(UInstancedActorsInjectedTestSubsystem::CreationWorld, TWeakObjectPtr<UWorld>(World));
			ON_SCOPE_EXIT { FSubsystemCollectionBase::DeactivateExternalSubsystem(UInstancedActorsInjectedTestSubsystem::StaticClass()); };
			FSubsystemCollectionBase::ActivateExternalSubsystem(UInstancedActorsInjectedTestSubsystem::StaticClass());
			auto* OtherSubsystem = World->GetSubsystem<UInstancedActorsInjectedTestSubsystem>();
			if (!TestNotNull(TEXT("The external subsystem is active"), OtherSubsystem)) { return false; }
			TestTrue(TEXT("The manager migrated to the external subsystem"), Manager->GetInstancedActorSubsystem() == OtherSubsystem);
			const FInstancedActorsInstanceHandle Single = Subsystem->InjectActorInstance(SourceClass, WorldTransform, FInstancedActorsTagSet(), Manager);
			TestFalse(TEXT("Explicit target registered with another subsystem is rejected"), Single.IsValid());
			const TArray<FInstancedActorsInstanceHandle> Batch = Subsystem->InjectActorInstances(SourceClass, MakeArrayView(&WorldTransform, 1), FInstancedActorsTagSet(), Manager);
			TestEqual(TEXT("Batch preserves count on wrong-subsystem target"), Batch.Num(), 1);
			TestFalse(TEXT("Batch rejects explicit target owned by another subsystem"), Batch[0].IsValid());
			TestTrue(TEXT("Wrong-subsystem rejection creates no injected data"), Manager->GetAllInstanceData().IsEmpty());
			return !HasAnyErrors();
		}

		// Zero tick budget yields after the first manager so the second drains on the next tick
		Manager->RequestRegistration();
		SecondManager->RequestRegistration();
		Subsystem->Tick(0.0f);
		if (!TestTrue(TEXT("Both managers completed startup"), Manager->HasSpawnedEntities() && SecondManager->HasSpawnedEntities())) { return false; }
		TestTrue(TEXT("First manager accepts injected record"), Manager->InjectActorInstance(SourceClass, FTransform(FVector(10, 0, 0)), false).IsValid());
		TestTrue(TEXT("Second manager accepts injected record"), SecondManager->InjectActorInstance(SourceClass, FTransform(FVector(20, 0, 0)), false).IsValid());
		FTestConsoleVariable Budget(TEXT("IA.DeferSpawnEntities.MaxTimePerTick"));
		Budget.Set(TEXT("0"));
		Subsystem->Tick(0.0f);
		const int32 SpawnedAfterFirstTick = (Manager->HasPendingInjectedInstanceWork() ? 0 : 1) + (SecondManager->HasPendingInjectedInstanceWork() ? 0 : 1);
		TestEqual(TEXT("Zero tick budget yields between managers after making progress on one"), SpawnedAfterFirstTick, 1);
		Subsystem->Tick(0.0f);
		TestFalse(TEXT("First manager drained by the second tick"), Manager->HasPendingInjectedInstanceWork());
		TestFalse(TEXT("Second manager drained by the second tick"), SecondManager->HasPendingInjectedInstanceWork());
		TestEqual(TEXT("First manager materialized its entity"), Manager->GetAllInstanceData()[0]->Entities.Num(), 1);
		TestEqual(TEXT("Second manager materialized its entity"), SecondManager->GetAllInstanceData()[0]->Entities.Num(), 1);
		return !HasAnyErrors();
	}

	auto* Cooked = CastChecked<UInstancedActorsInjectedTestData>(&Manager->GetOrCreateActorInstanceData(SourceClass, FInstancedActorsTagSet(), false));
	Cooked->AddInstance(FTransform(FVector(100, 200, 300)), false);
	Cooked->SetupLoadedInstances();
	if (Parameters != TEXT("ReadinessAndAuthority")) { Manager->SetupLoadedInstances(); }
	EnableAdds.Set(TEXT("1"));
	TestFalse(TEXT("Before BeginPlay rejects injection"), API.InjectActorInstance(SourceClass, WorldTransform).IsValid());
	if (!TestWorld.BeginPlay()) { return false; }
	if (Parameters == TEXT("ReadinessAndAuthority"))
	{
		TestFalse(TEXT("Loaded setup is required before injection"), API.InjectActorInstance(SourceClass, LocalTransform, false).IsValid());
		Manager->SetupLoadedInstances();
		Manager->SetRole(ROLE_SimulatedProxy);
		TestFalse(TEXT("Clients cannot inject instances"), API.InjectActorInstance(SourceClass, WorldTransform).IsValid());
		Manager->SetRole(ROLE_Authority);
		TestFalse(TEXT("A null source class is rejected"), API.InjectActorInstance(nullptr, LocalTransform, false).IsValid());
		TestEqual(TEXT("Rejected requests publish no source"), Manager->GetAllInstanceData().Num(), 1);
		TestFalse(TEXT("Rejected requests retain no work"), Manager->HasPendingInjectedInstanceWork());
	}

	UInstancedActorsSubsystem* Subsystem = UInstancedActorsSubsystem::Get(World);
	if (!TestNotNull(TEXT("The subsystem is available"), Subsystem)) { return false; }
	const bool bBeforeRegistration = Parameters == TEXT("BeforeRegistration");
	if (!bBeforeRegistration)
	{
		Manager->RequestRegistration();
		Subsystem->Tick(0.0f);
		if (!TestTrue(TEXT("The cooked population has started"), Manager->HasSpawnedEntities())) { return false; }
	}
	const TArray<FMassEntityHandle> CookedEntities = Cooked->Entities;
	const uint16 CookedCursor = Manager->GetCookedAllocationCursor();
	const FBox PreviousBounds = Manager->GetInstanceBounds();
	auto VerifyRejected = [&]
	{
		TestEqual(TEXT("Rejected calls publish no injected source"), Manager->GetAllInstanceData().Num(), 1);
		TestFalse(TEXT("Rejected calls request no work"), Manager->HasPendingInjectedInstanceWork());
		TestEqual(TEXT("Rejection preserves the cooked identity cursor"), Manager->GetCookedAllocationCursor(), CookedCursor);
	};

	if (Parameters == TEXT("Disabled"))
	{
		EnableAdds.Set(TEXT("0"));
		TestFalse(TEXT("The disabled API rejects injected adds"), API.InjectActorInstance(SourceClass, WorldTransform).IsValid());
		VerifyRejected();
		return !HasAnyErrors();
	}
	if (Parameters == TEXT("MultipleSources"))
	{
		TestTrue(TEXT("The requested source needs no support override"), API.InjectActorInstance(SourceClass, WorldTransform).IsValid());
		TestTrue(TEXT("Another source is also accepted without filtering"), API.InjectActorInstance(OtherClass, WorldTransform).IsValid());
		if (!TestEqual(TEXT("Each source gets separate injected data beside cooked data"), Manager->GetAllInstanceData().Num(), 3)) { return false; }
		Subsystem->Tick(0.0f);
		for (int32 Index = 1; Index < 3; ++Index)
		{
			const UInstancedActorsData* Data = Manager->GetAllInstanceData()[Index];
			TestTrue(TEXT("Each new source is injected"), Data->IsInjectedInstanceData());
			TestEqual(TEXT("Each source materializes its request"), Data->NumInstances, uint16(1));
		}
		TestTrue(TEXT("Adding multiple sources preserves cooked entities"), Cooked->Entities == CookedEntities);
		return !HasAnyErrors();
	}
	if (Parameters == TEXT("InvalidInput"))
	{
		TestFalse(TEXT("A null class is rejected"), API.InjectActorInstance(nullptr, WorldTransform).IsValid());
		TestFalse(TEXT("An abstract class is rejected"), API.InjectActorInstance(AInstancedActorsInjectedTestAbstractActor::StaticClass(), WorldTransform).IsValid());
		TestFalse(TEXT("A deprecated class is rejected"), API.InjectActorInstance(ADEPRECATED_InstancedActorsInjectedTestActor::StaticClass(), WorldTransform).IsValid());
		TestFalse(TEXT("Zero instance scale is rejected"), API.InjectActorInstance(SourceClass, FTransform(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector)).IsValid());
		TestFalse(TEXT("Invalid rotation is rejected"), API.InjectActorInstance(SourceClass, FTransform(FQuat(0, 0, 0, 2), FVector::ZeroVector)).IsValid());
		for (const FVector Scale : { FVector(0, 2, 2), FVector(UE_SMALL_NUMBER * 0.5, 2, 2) })
		{
			Manager->SetActorScale3D(Scale);
			TestFalse(TEXT("World conversion rejects noninvertible manager scale"), API.InjectActorInstance(SourceClass, LocalTransform).IsValid());
		}
		Manager->SetActorTransform(ManagerTransform);
		VerifyRejected();
		return !HasAnyErrors();
	}
	if (Parameters == TEXT("IterationCallback"))
	{
		TestTrue(TEXT("The existing source is accepted before iteration"), Manager->InjectActorInstance(SourceClass, LocalTransform, false).IsValid());
		Subsystem->Tick(0.0f);
		UInstancedActorsData* ExistingData = Manager->GetAllInstanceData().Last();
		TestTrue(TEXT("Another record waits for execution"), Manager->InjectActorInstance(SourceClass, LocalTransform, false).IsValid());
		const int32 NumSources = Manager->GetAllInstanceData().Num();
		int32 Attempts = 0;
		auto AttemptAdd = [&]
		{
			++Attempts;
			TestFalse(TEXT("Public additions reject mutation during iteration"), Manager->InjectActorInstance(SourceClass, LocalTransform, false).IsValid());
			TestFalse(TEXT("A new source cannot invalidate the outer array"), Manager->InjectActorInstance(OtherClass, LocalTransform, false).IsValid());
			Manager->ExecutePendingInjectedInstanceWork(*Subsystem);
			TestEqual(TEXT("Iteration never publishes another source"), Manager->GetAllInstanceData().Num(), NumSources);
			TestEqual(TEXT("Rejected calls store no records"), ExistingData->GetInjectedLocalTransforms().Num(), 2);
			TestEqual(TEXT("Accepted work is deferred during iteration"), ExistingData->NumInstances, uint16(1));
			TestTrue(TEXT("Deferred work remains owned by the manager"), Manager->HasPendingInjectedInstanceWork());
		};
		FScopedInstancedActorsIterationContext IterationContext;
		auto DataPredicate = [&](const UInstancedActorsData&)
		{
			Manager->ForEachInstance([&](const FInstancedActorsInstanceHandle&, const FTransform&, FInstancedActorsIterationContext&)
			{
				AttemptAdd();
				return false;
			});
			AttemptAdd();
			return true;
		};
		TOptional<AInstancedActorsManager::FInstancedActorDataPredicateFunc> Predicate(DataPredicate);
		Manager->ForEachInstance([&](const FInstancedActorsInstanceHandle&, const FTransform&, FInstancedActorsIterationContext&)
		{
			AttemptAdd();
			return true;
		}, IterationContext, Predicate);
		TestTrue(TEXT("The test exercised an iteration callback"), Attempts > 0);
		TestTrue(TEXT("The guard is restored when iteration returns"), Manager->InjectActorInstance(SourceClass, LocalTransform, false).IsValid());
		TestTrue(TEXT("Source publication is allowed after iteration"), Manager->InjectActorInstance(OtherClass, LocalTransform, false).IsValid());
		Subsystem->Tick(0.0f);
		TestFalse(TEXT("Previously accepted work drains after iteration"), Manager->HasPendingInjectedInstanceWork());
		TestEqual(TEXT("Only accepted records materialize"), ExistingData->NumInstances, uint16(3));
		return !HasAnyErrors();
	}

	const bool bUseLocal = Parameters == TEXT("LocalTransform");
	const FTransform Input = bUseLocal ? LocalTransform : WorldTransform;
	FGameplayTagContainer Tags;
	if (Parameters == TEXT("SourceTags"))
	{
		Tags.AddTag(GetInjectedTestTagSource());
	}
	FInstancedActorsTagSet InputTags(Tags);
	const FInstancedActorsTagSet ExpectedTags = InputTags;

	// Omit optional arguments in the WorldTransform case to exercise API defaults
	const FInstancedActorsInstanceHandle Handle = Parameters == TEXT("WorldTransform")
		? API.InjectActorInstance(SourceClass, Input)
		: API.InjectActorInstance(SourceClass, Input, !bUseLocal, InputTags);

	if (!TestTrue(TEXT("The record and spawn request are accepted together"), Handle.IsValid())) { return false; }
	InputTags = FInstancedActorsTagSet();
	UInstancedActorsData* Data = Manager->GetAllInstanceData()[1];
	int32 ExpectedCount = 1;
	if (Parameters == TEXT("RepeatedAdds"))
	{
		const FInstancedActorsInstanceHandle SecondHandle = API.InjectActorInstance(SourceClass, WorldTransform, true, ExpectedTags);
		TestTrue(TEXT("A repeated public request appends another instance"), SecondHandle.IsValid());
		TestTrue(TEXT("Repeated adds keep the same source"), SecondHandle.GetInstanceActorData() == Handle.GetInstanceActorData());
		TestEqual(TEXT("Repeated adds return the new record index"), SecondHandle.GetIndex(), 1);
		TestFalse(TEXT("Repeated adds return distinct handles"), SecondHandle == Handle);
		++ExpectedCount;
	}
	TestTrue(TEXT("The handle identifies the published injected source and manager"), Handle.GetInstanceActorData() == Data && Handle.GetManager() == Manager);
	TestEqual(TEXT("The handle identifies this call's record"), Handle.GetIndex(), 0);
	TestFalse(TEXT("The returned handle is not yet a valid instance before its entity exists"), Data->IsValidInstance(Handle));
	TestTrue(TEXT("The injected source remains separate from matching cooked data"), Data != Cooked && Data->GetInjectedSourceActorClass() == SourceClass);
	TestTrue(TEXT("The source owns tags after the caller changes its input"), Data->GetAdditionalTags() == ExpectedTags);
	if (!TestEqual(TEXT("Each accepted call stores one record"), Data->GetInjectedLocalTransforms().Num(), ExpectedCount)) { return false; }
	for (const FTransform& Stored : Data->GetInjectedLocalTransforms())
	{
		TestTrue(TEXT("The owned record is manager local"), Stored.Equals(LocalTransform));
	}
	TestEqual(TEXT("Acceptance is not materialization"), Data->NumInstances, uint16(0));
	TestFalse(TEXT("Acceptance does not initialize a template"), Data->EntityTemplateID.IsValid());
	TestTrue(TEXT("Acceptance does not grow spatial bounds"), Manager->GetInstanceBounds().Equals(PreviousBounds));
	TestTrue(TEXT("The manager owns accepted work"), Manager->HasPendingInjectedInstanceWork());

	if (Parameters == TEXT("DestroyPendingHandle"))
	{
		Handle.GetInstanceActorDataChecked().DestroyInstance(Handle.GetInstanceIndex());
		TestEqual(TEXT("Destroying through the handle writes no destruction delta"), Data->GetInstanceDeltaList().GetNumDestroyedInstanceDeltas(), uint16(0));
		Subsystem->Tick(0.0f);
		if (!TestEqual(TEXT("The destroyed pending record retains its slot"), Data->Entities.Num(), 1)) { return false; }
		TestFalse(TEXT("The destroyed pending record never materializes"), Data->Entities[Handle.GetIndex()].IsValid());
		TestEqual(TEXT("The destroyed record contributes no live instance"), Data->NumValidInstances, uint16(0));
		TestFalse(TEXT("The canceled spawn leaves no pending work"), Manager->HasPendingInjectedInstanceWork());
		const FInstancedActorsInstanceHandle LaterHandle = API.InjectActorInstance(SourceClass, WorldTransform);
		if (!TestTrue(TEXT("A later request is accepted"), LaterHandle.IsValid())) { return false; }
		TestTrue(TEXT("A later request keeps the source"), LaterHandle.GetInstanceActorData() == Data);
		TestEqual(TEXT("A later request does not reuse the destroyed slot"), LaterHandle.GetIndex(), 1);
		Subsystem->Tick(0.0f);
		TestTrue(TEXT("The later handle resolves after spawning"), Data->IsValidInstance(LaterHandle));
		TestFalse(TEXT("The destroyed handle does not resolve to the later entity"), Data->IsValidInstance(Handle));
		return !HasAnyErrors();
	}
	if (Parameters == TEXT("DisableAfterAcceptance"))
	{
		EnableAdds.Set(TEXT("0"));
		TestFalse(TEXT("Disabling the CVar rejects new adds"), API.InjectActorInstance(SourceClass, WorldTransform, true, ExpectedTags).IsValid());
		TestEqual(TEXT("Disabled rejection leaves accepted records unchanged"), Data->GetInjectedLocalTransforms().Num(), ExpectedCount);
	}
	if (bBeforeRegistration)
	{
		Subsystem->Tick(0.0f);
		TestFalse(TEXT("The API does not request registration"), Manager->HasRegistrationRequest());
		TestEqual(TEXT("Accepted work waits for registration"), Data->NumInstances, uint16(0));
		Manager->RequestRegistration();
	}

	Subsystem->Tick(0.0f);
	if (!TestEqual(TEXT("Accepted work spawns without resubmission"), Data->Entities.Num(), ExpectedCount)) { return false; }
	TestTrue(TEXT("The returned handle resolves after deferred spawning"), Data->IsValidInstance(Handle));
	FMassEntityManager& EntityManager = Manager->GetMassEntityManagerChecked();
	TestEqual(TEXT("The spawned entity retains the returned record index"), EntityManager.GetFragmentDataChecked<FInstancedActorsFragment>(Data->Entities[Handle.GetIndex()]).InstanceIndex.GetIndex(), Handle.GetIndex());
	for (const FMassEntityHandle Entity : Data->Entities)
	{
		TestTrue(TEXT("The spawned entity has the requested world transform"), EntityManager.GetFragmentDataChecked<FTransformFragment>(Entity).GetTransform().Equals(WorldTransform));
	}
	TestFalse(TEXT("Completed requests are consumed"), Manager->HasPendingInjectedInstanceWork());
	const TArray<FMassEntityHandle> FirstEntities = Data->Entities;
	if (Parameters == TEXT("RepeatedAdds"))
	{
		TestTrue(TEXT("A later call extends an already materialized source"), Manager->InjectActorInstance(SourceClass, LocalTransform, false).IsValid());
		Subsystem->Tick(0.0f);
		TestEqual(TEXT("Only the new suffix is added"), Data->Entities.Num(), ExpectedCount + 1);
		for (int32 Index = 0; Index < FirstEntities.Num(); ++Index) { TestTrue(TEXT("Earlier mappings remain unchanged"), Data->Entities[Index] == FirstEntities[Index]); }
	}
	const TArray<FMassEntityHandle> FinalEntities = Data->Entities;
	Subsystem->Tick(0.0f);
	TestTrue(TEXT("Completed requests are not replayed"), Data->Entities == FinalEntities);
	if (!bBeforeRegistration)
	{
		TestTrue(TEXT("Cooked entities remain unchanged"), Cooked->Entities == CookedEntities);
		TestEqual(TEXT("Whole manager completion is not repeated"), Manager->InitialPopulationCount, 1);
	}
	TestEqual(TEXT("Injected adds preserve the cooked identity cursor"), Manager->GetCookedAllocationCursor(), CookedCursor);
	return !HasAnyErrors();
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FInstancedActorsInjectedBatchAPITest, "System.InstancedActors.Injected.BatchAPI", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FInstancedActorsInjectedBatchAPITest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Name : { TEXT("PublicManager"), TEXT("PublicEmpty"), TEXT("PublicInvalid"), TEXT("PublicOutsideCell"),
		TEXT("PublicMixedOwners"), TEXT("PublicOverlap"), TEXT("PublicAmbiguity"),
		TEXT("PublicCapacity"), TEXT("PublicCallbackTeardown"), TEXT("PublicExplicitBeforeRegistration") })
	{
		OutBeautifiedNames.Add(Name);
		OutTestCommands.Add(Name);
	}
}

bool FInstancedActorsInjectedBatchAPITest::RunTest(const FString& Parameters)
{
	FTestConsoleVariable EnableInjection(TEXT("IA.EnableExperimentalInstanceInjection"));
	EnableInjection.Set(TEXT("1"));
	FTestConsoleVariable DeferSpawning(TEXT("IA.DeferSpawnEntities"));
	DeferSpawning.Set(TEXT("1"));

	FInjectedTestWorld TestWorld(*this);
	ON_SCOPE_EXIT { UInstancedActorsInjectedTestData::ConstructionCallback = nullptr; };
	if (!TestWorld.Create()) { return false; }
	UWorld* World = TestWorld.GetWorld();

	auto* A = World->SpawnActor<AInstancedActorsInjectedTestManager>();
	auto* B = World->SpawnActor<AInstancedActorsInjectedTestManager>();
	A->SetupLoadedInstances();
	B->SetupLoadedInstances();
	if (!TestWorld.BeginPlay()) { return false; }
	UInstancedActorsSubsystem* Subsystem = UInstancedActorsSubsystem::Get(World);
	if (!TestNotNull(TEXT("The subsystem exists"), Subsystem)) { return false; }
	SetSubsystemManagerClass(*Subsystem, A->GetClass());
	const TSubclassOf<AActor> SourceClass = AInstancedActorsInjectedTestSourceActor::StaticClass();
	const FSharedStruct SharedSettings = Subsystem->GetOrCompileSettingsForActorClass(SourceClass);
	const FInstancedActorsSettings& Settings = SharedSettings.Get<FInstancedActorsSettings>();
	FName Grid = Settings.bOverride_OverrideWorldPartitionGrid ? Settings.OverrideWorldPartitionGrid : NAME_None;
	FArchiveMD5 ArMD5;
	ArMD5 << Grid;
	const FGuid GridGuid = ArMD5.GetGuidFromHash();
	A->SetTestCell(FBox(FVector(0, -100, -100), FVector(250, 100, 100)), FTransform::Identity, GridGuid, Grid);
	B->SetTestCell(FBox(FVector(300, -100, -100), FVector(800, 100, 100)), FTransform::Identity, GridGuid, Grid);
	TArray<FTransform> Input = { FTransform(FVector(10, 0, 0)), FTransform(FVector(300, 0, 0)), FTransform(FVector(20, 0, 0)), FTransform(FVector(400, 0, 0)) };
	if (Parameters == TEXT("PublicOverlap")) { A->SetTestCell(FBox(FVector(-1000), FVector(1000))); }
	if (Parameters == TEXT("PublicAmbiguity"))
	{
		A->SetTestCell(FBox(FVector(0, -100, -100), FVector(500, 100, 100)), FTransform::Identity, GridGuid, Grid);
		AddExpectedError(TEXT("could not route 2 of 4 injected instances"), EAutomationExpectedErrorFlags::Contains, 1);
	}
	if (Parameters == TEXT("PublicExplicitBeforeRegistration"))
	{
		Input = { Input[0], Input[2] };
		const TArray<FInstancedActorsInstanceHandle> Handles = Subsystem->InjectActorInstances(SourceClass, Input, FInstancedActorsTagSet(), A);
		TestEqual(TEXT("Every explicit input has a result"), Handles.Num(), 2);
		TestTrue(TEXT("Unregistered owners accept the complete batch"), Handles[0].IsValid() && Handles[1].IsValid());
		TestTrue(TEXT("The batch waits for registration"), A->HasPendingInjectedInstanceWork());
		return !HasAnyErrors();
	}
	A->RequestRegistration();
	B->RequestRegistration();
	if (Parameters == TEXT("PublicEmpty"))
	{
		TestTrue(TEXT("Empty manager input returns no results"), A->InjectActorInstances(SourceClass, {}).IsEmpty());
		TestTrue(TEXT("Empty subsystem input returns no results"), Subsystem->InjectActorInstances(SourceClass, {}).IsEmpty());
		TestTrue(TEXT("Empty calls publish nothing"), A->GetAllInstanceData().IsEmpty() && B->GetAllInstanceData().IsEmpty());
		return !HasAnyErrors();
	}
	if (Parameters == TEXT("PublicInvalid")) { Input.Last().SetScale3D(FVector::ZeroVector); }
	if (Parameters == TEXT("PublicCapacity"))
	{
		TArray<FTransform> Fill;
		Fill.Init(Input[1], int32(FInstancedActorsInstanceIndex::INSTANCED_INDEX_MAX) + 1);
		const TArray<FInstancedActorsInstanceHandle> Handles = B->InjectActorInstances(SourceClass, Fill);
		if (!TestTrue(TEXT("The second owner is full"), Handles.Last().IsValid())) { return false; }
	}
	if (Parameters == TEXT("PublicCallbackTeardown"))
	{
		UInstancedActorsInjectedTestData::ConstructionCallback = [&](UInstancedActorsInjectedTestData&)
		{
			B->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
		};
	}
	if (Parameters == TEXT("PublicManager") || Parameters == TEXT("PublicOutsideCell"))
	{
		if (Parameters == TEXT("PublicManager")) { Input = { Input[0], Input[2] }; }
		const TArray<FInstancedActorsInstanceHandle> Handles = A->InjectActorInstances(SourceClass, Input, false);
		TestEqual(TEXT("Manager results preserve count"), Handles.Num(), Input.Num());
		for (int32 Index = 0; Index < Handles.Num(); ++Index)
		{
			TestEqual(TEXT("Manager acceptance is all or none"), Handles[Index].IsValid(), Parameters == TEXT("PublicManager"));
			if (Handles[Index].IsValid()) { TestEqual(TEXT("Manager records are contiguous"), Handles[Index].GetIndex(), Index); }
		}
		if (Parameters == TEXT("PublicOutsideCell")) { TestTrue(TEXT("Rejected input creates no source"), A->GetAllInstanceData().IsEmpty()); }
		else
		{
			TestTrue(TEXT("Accepted batches are pending"), A->HasPendingInjectedInstanceWork());
			Subsystem->Tick(0.0f);
			TestEqual(TEXT("The full batch materializes"), A->GetAllInstanceData()[0]->NumInstances, uint16(2));
		}
		return !HasAnyErrors();
	}
	const TArray<FInstancedActorsInstanceHandle> Handles = Subsystem->InjectActorInstances(SourceClass, Input);
	TestEqual(TEXT("Subsystem results preserve the original count"), Handles.Num(), 4);
	for (int32 Index = 0; Index < Handles.Num(); ++Index)
	{
		const bool bSecondOwner = Index % 2 != 0;
		const bool bRejectAll = Parameters == TEXT("PublicInvalid");
		const bool bRejectSecond = Parameters == TEXT("PublicAmbiguity") || Parameters == TEXT("PublicCapacity") || Parameters == TEXT("PublicCallbackTeardown");
		const bool bAccepted = !bRejectAll && !(bSecondOwner && bRejectSecond);
		TestEqual(TEXT("Each result reflects its owner group"), Handles[Index].IsValid(), bAccepted);
		if (bAccepted)
		{
			TestTrue(TEXT("Results preserve ownership and input order"), Handles[Index].GetManager() == (bSecondOwner ? B : A));
			TestEqual(TEXT("Each owner's records are contiguous"), Handles[Index].GetIndex(), Index / 2);
		}
	}
	if (Parameters == TEXT("PublicInvalid"))
	{
		TestTrue(TEXT("Rejected calls publish no source"), A->GetAllInstanceData().IsEmpty() && B->GetAllInstanceData().IsEmpty());
	}
	return !HasAnyErrors();
}

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FInstancedActorsInjectedBoundsTest, "System.InstancedActors.Injected.Bounds", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FInstancedActorsInjectedBoundsTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Name : { TEXT("GrowingBatches"), TEXT("EmptyManager"), TEXT("MultipleSources"), TEXT("ObserverEndPlay") })
	{
		OutBeautifiedNames.Add(Name);
		OutTestCommands.Add(Name);
	}
}

bool FInstancedActorsInjectedBoundsTest::RunTest(const FString& Parameters)
{
	FTestConsoleVariable DeferSpawning(TEXT("IA.DeferSpawnEntities"));
	DeferSpawning.Set(TEXT("1"));
	FInjectedTestWorld TestWorld(*this);
	if (!TestWorld.Create()) { return false; }
	UWorld* World = TestWorld.GetWorld();
	auto* Manager = World->SpawnActor<AInstancedActorsInjectedTestManager>();
	if (!TestNotNull(TEXT("The existing manager is available"), Manager)) { return false; }
	const FTransform ManagerTransform(FRotator(10, 45, 20), FVector(1000, -2000, 3000), FVector(2));
	Manager->SetActorTransform(ManagerTransform);
	UInstancedActorsData* Cooked = nullptr;
	if (Parameters != TEXT("EmptyManager"))
	{
		Cooked = &Manager->GetOrCreateActorInstanceData(AActor::StaticClass(), FInstancedActorsTagSet(), false);
		Cooked->AddInstance(FTransform(FVector(100, 200, 300)), false);
		Cooked->SetupLoadedInstances();
	}
	Manager->SetupLoadedInstances();
	if (!TestWorld.BeginPlay()) { return false; }
	Manager->RequestRegistration();
	UInstancedActorsSubsystem* Subsystem = Manager->GetInstancedActorSubsystem();
	if (!TestNotNull(TEXT("The manager is registered"), Subsystem)) { return false; }
	Subsystem->Tick(0.0f);
	if (!TestTrue(TEXT("The existing manager has started"), Manager->HasSpawnedEntities())) { return false; }

	const FInstancedActorsManagerHandle OriginalHandle = Manager->GetManagerHandle();
	const FBox OriginalBounds = Manager->GetInstanceBounds();
	const FBox CookedBounds = Cooked ? Cooked->Bounds : FBox(ForceInit);
	const TArray<FMassEntityHandle> CookedEntities = Cooked ? Cooked->Entities : TArray<FMassEntityHandle>();
	const TArray<FTransform> Input = {
		FTransform(FRotator(0, 30, 0), FVector(-10000, -12000, 500), FVector(-2, 3, 1)),
		FTransform(FVector(-10010, -12020, 500)),
		FTransform(FVector(100000, 120000, -500))
	};
	auto QueryCount = [&](const FBox& QueryBounds)
	{
		int32 Count = 0;
		Subsystem->ForEachManager(QueryBounds, [&](AInstancedActorsManager& Found)
		{
			if (&Found == Manager) { ++Count; }
			return true;
		});
		return Count;
	};
	auto QueryAt = [&](int32 Index)
	{
		const FVector Location = ManagerTransform.TransformPosition(Input[Index].GetLocation());
		return QueryCount(FBox(Location - FVector(1), Location + FVector(1)));
	};
	TestEqual(TEXT("The distant first batch is outside the old index"), QueryAt(0), 0);
	TestEqual(TEXT("The pending far batch is outside the old index"), QueryAt(2), 0);
	FInstancedActorsInstanceIndex First;
	UInstancedActorsData* Data = Manager->SeedInjectedTransforms(AInstancedActorsInjectedTestSourceActor::StaticClass(), FInstancedActorsTagSet(), Input, First);
	if (!TestNotNull(TEXT("The injected source is created lazily"), Data)) { return false; }
	if (!TestTrue(TEXT("The source initializes"), Manager->TryInitializeInjectedInstanceData(*Data))) { return false; }
	TestTrue(TEXT("Storing and initializing records does not expand manager bounds"), Manager->GetInstanceBounds().Equals(OriginalBounds));
	const FBox UnspawnedBounds = Data->Bounds;
	FMassEntityManager& EntityManager = Manager->GetMassEntityManagerChecked();
	TestFalse(TEXT("An invalid batch is rejected"), Manager->TrySpawnPendingInjectedInstances(*Data, 4));
	{
		TSharedPtr<FMassObserverManager::FObserverLock> Lock = EntityManager.GetOrMakeObserversLock();
		TestFalse(TEXT("A locked batch is deferred"), Manager->TrySpawnPendingInjectedInstances(*Data, 1));
	}
	TestTrue(TEXT("Rejected batches preserve data bounds"), Data->Bounds.Equals(UnspawnedBounds));
	TestTrue(TEXT("Rejected batches preserve manager bounds"), Manager->GetInstanceBounds().Equals(OriginalBounds));
	TestEqual(TEXT("Rejected batches do not change spatial discovery"), QueryAt(0), 0);

	TStrongObjectPtr<UInstancedActorsInjectedTestObserver> Observer(NewObject<UInstancedActorsInjectedTestObserver>(World));
	ON_SCOPE_EXIT { Observer->Observe = nullptr; };
	int32 ObserverCalls = 0;
	int32 ExpectedCount = 0;
	FBox ExpectedDataBounds(ForceInit);
	auto CheckBounds = [&]
	{
		TestTrue(TEXT("Only materialized records contribute to data bounds"), Data->Bounds.Equals(ExpectedDataBounds));
		TestTrue(TEXT("Manager bounds aggregate cooked and injected sources in world space"), Manager->GetInstanceBounds().Equals((CookedBounds + ExpectedDataBounds).TransformBy(ManagerTransform)));
		TestEqual(TEXT("Spatial growth preserves the manager handle"), Manager->GetManagerHandle().GetManagerID(), OriginalHandle.GetManagerID());
		TestEqual(TEXT("Spatial queries find the first batch exactly once"), QueryAt(0), 1);
		TestEqual(TEXT("Pending records stay outside the index until spawned"), QueryAt(2), ExpectedCount == 3 ? 1 : 0);
		TestEqual(TEXT("Bounds growth does not rerun manager completion"), Manager->InitialPopulationCount, 1);
	};
	Observer->Observe = [&](FMassExecutionContext&)
	{
		++ObserverCalls;
		CheckBounds();
		if (Parameters == TEXT("ObserverEndPlay")) { Manager->RouteEndPlay(EEndPlayReason::RemovedFromWorld); }
	};
	EntityManager.GetObserverManager().AddObserverInstance(FInstancedActorsFragment::StaticStruct(), EMassObservedOperationFlags::Add, Observer.Get());
	for (int32 Index = 0; Index < Input.Num(); ++Index)
	{
		ExpectedCount = Index + 1;
		ExpectedDataBounds += Data->GetCachedLocalBounds().TransformBy(Input[Index]);
		const int32 Before = ObserverCalls;
		if (!TestTrue(TEXT("The next batch spawns"), Manager->TrySpawnPendingInjectedInstances(*Data, 1))) { return false; }
		TestEqual(TEXT("Creation observers checked committed bounds"), ObserverCalls, Before + 1);
		if (Parameters == TEXT("ObserverEndPlay"))
		{
			Observer->Observe = nullptr;
			EntityManager.FlushCommands();
			TestFalse(TEXT("Observer teardown unregisters the manager"), Manager->GetManagerHandle().IsValid());
			TestEqual(TEXT("Observer teardown removes the expanded spatial entry"), QueryAt(0), 0);
			TestEqual(TEXT("Observer teardown leaves no old spatial entry"), QueryCount(OriginalBounds), 0);
			return !HasAnyErrors();
		}
		CheckBounds();
	}
	Observer->Observe = nullptr;
	if (Parameters == TEXT("MultipleSources"))
	{
		const FTransform OtherTransform(FVector(-200000, 150000, 1000));
		UInstancedActorsData* Other = Manager->SeedInjectedTransforms(AInstancedActorsInjectedTestReplacementActor::StaticClass(), FInstancedActorsTagSet(), MakeArrayView(&OtherTransform, 1), First);
		if (!TestNotNull(TEXT("A second requested source gets its own data"), Other)) { return false; }
		if (!TestTrue(TEXT("The second source initializes"), Manager->TryInitializeInjectedInstanceData(*Other))) { return false; }
		if (!TestTrue(TEXT("The second source spawns"), Manager->TrySpawnPendingInjectedInstances(*Other, 1))) { return false; }
		TestTrue(TEXT("The first source bounds remain unchanged"), Data->Bounds.Equals(ExpectedDataBounds));
		TestTrue(TEXT("Both injected sources contribute to manager bounds"), Manager->GetInstanceBounds().Equals((CookedBounds + ExpectedDataBounds + Other->Bounds).TransformBy(ManagerTransform)));
		const FVector Location = ManagerTransform.TransformPosition(OtherTransform.GetLocation());
		TestEqual(TEXT("The second source is spatially discoverable"), QueryCount(FBox(Location - FVector(1), Location + FVector(1))), 1);
		TestEqual(TEXT("The first source is still discoverable"), QueryAt(0), 1);
	}
	if (Cooked)
	{
		TestTrue(TEXT("Cooked bounds are unchanged"), Cooked->Bounds.Equals(CookedBounds));
		TestTrue(TEXT("Cooked entities are unchanged"), Cooked->Entities == CookedEntities);
	}
	const FBox ExpandedBounds = Manager->GetInstanceBounds();
	Manager->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
	TestEqual(TEXT("Teardown removes the expanded index entry"), QueryCount(ExpandedBounds), 0);
	TestEqual(TEXT("Teardown leaves no old index entry"), QueryCount(OriginalBounds), 0);
	return !HasAnyErrors();
}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

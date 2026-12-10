// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedActorsInjectedTestFixture.h"
#include "InstancedActorsSettingsTypes.h"
#include "GameFramework/Pawn.h"
#include "MassEntityTemplateRegistry.h"
#include "MassSpawnerSubsystem.h"
#include "UObject/GarbageCollection.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

namespace UE::InstancedActorsTestSuite::Private
{
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FInstancedActorsInjectedSourceLifecycleTest, "System.InstancedActors.Injected.SourceLifecycle", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

void FInstancedActorsInjectedSourceLifecycleTest::GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const
{
	for (const TCHAR* Name : { TEXT("CookedEditorCreation"), TEXT("CookedIDAtLimit"), TEXT("FullDomain"),
		TEXT("CookedSeparationAndReuse"), TEXT("EndPlayDuringConstruction"),
		TEXT("LateInitRequestedSettings"), TEXT("LateInitBeforeStartup"), TEXT("LateInitEndPlay"), TEXT("LateInitRestart") })
	{
		OutBeautifiedNames.Add(Name);
		OutTestCommands.Add(Name);
	}
}

bool FInstancedActorsInjectedSourceLifecycleTest::RunTest(const FString& Parameters)
{
	FTestConsoleVariable DeferSpawning(TEXT("IA.DeferSpawnEntities"));
	DeferSpawning.Set(TEXT("1"));
	FTestConsoleVariable ReleaseTemplates(TEXT("IA.EnableReleasingEntityTemplatesAndExemplarActors"));
	ReleaseTemplates.Set(TEXT("1"));

	if (Parameters == TEXT("FullDomain"))
	{
		for (uint32 Value = 0; Value <= MAX_uint16; ++Value)
		{
			const int32 Packed = FInstancedActorsInstanceIndex::BuildCompositeIndex(uint16(Value), 0);
			if (FInstancedActorsInstanceIndex::ExtractInstanceDataID(Packed) != int32(Value))
			{
				AddError(FString::Printf(TEXT("Packed high word failed at %u"), Value));
				return false;
			}
		}
		return true;
	}

	FInjectedTestWorld TestWorld(*this);
	UInstancedActorsInjectedTestData* CallbackData = nullptr;
	ON_SCOPE_EXIT
	{
		UInstancedActorsInjectedTestData::ConstructionCallback = nullptr;
		if (IsValid(CallbackData)) { CallbackData->InitializeCallback = nullptr; }
	};
	if (!TestWorld.Create()) { return false; }
	UWorld* World = TestWorld.GetWorld();
	auto* Manager = World->SpawnActor<AInstancedActorsInjectedTestManager>();
	if (!TestNotNull(TEXT("The existing manager is available"), Manager)) { return false; }

	FGameplayTagContainer TagContainer;
	TagContainer.AddTag(GetInjectedTestTagTwo());
	TagContainer.AddTag(GetInjectedTestTagOne());
	const FInstancedActorsTagSet Tags(TagContainer);

	if (Parameters == TEXT("CookedEditorCreation") || Parameters == TEXT("CookedIDAtLimit"))
	{
		UInstancedActorsData& Cooked = Manager->GetOrCreateActorInstanceData(AActor::StaticClass(), Tags, false);
		if (Parameters == TEXT("CookedEditorCreation"))
		{
			TestEqual(TEXT("Cooked creation retains its first ID"), Cooked.GetInstanceDataID(), uint16(0));
			TestTrue(TEXT("Cooked creation reuses its existing source"), &Cooked == &Manager->GetOrCreateActorInstanceData(AActor::StaticClass(), Tags, false));
			UInstancedActorsData& Second = Manager->GetOrCreateActorInstanceData(APawn::StaticClass(), Tags, false);
			TestEqual(TEXT("A second cooked source retains contiguous IDs"), Second.GetInstanceDataID(), uint16(1));
			TestEqual(TEXT("Only requested cooked sources are created"), Manager->GetAllInstanceData().Num(), 2);
			TestEqual(TEXT("Cooked creation advances the cooked cursor"), Manager->GetCookedAllocationCursor(), uint16(2));
			return !HasAnyErrors();
		}
		Cooked.AddInstance(FTransform(FVector(100, 200, 300)));
		Cooked.ID = MAX_uint16;
		Manager->SetCookedAllocationCursor(0);
		Manager->SetupLoadedInstances();
		if (!TestWorld.BeginPlay()) { return false; }
		for (int32 Attempt = 0; Attempt < 3; ++Attempt)
		{
			TStrongObjectPtr<UInstancedActorsData> PrivateData = Manager->CreateInjectedInstanceData(AActor::StaticClass(), Tags);
			TestTrue(TEXT("The cooked ID limit does not exhaust private construction"), PrivateData.IsValid());
		}
		TestEqual(TEXT("Private construction does not mutate the manager array"), Manager->GetAllInstanceData().Num(), 1);
		TestEqual(TEXT("Private construction preserves the cooked cursor"), Manager->GetCookedAllocationCursor(), uint16(0));
		return !HasAnyErrors();
	}

	if (Parameters == TEXT("CookedSeparationAndReuse") || Parameters == TEXT("EndPlayDuringConstruction"))
	{
		UInstancedActorsData& Cooked = Manager->GetOrCreateActorInstanceData(AActor::StaticClass(), Tags, false);
		Cooked.ID = 37;
		Cooked.AddInstance(FTransform(FVector(100, 200, 300)));
		Manager->SetCookedAllocationCursor(100);
		Manager->SetupLoadedInstances();
		if (!TestWorld.BeginPlay()) { return false; }

		auto AddSource = [&] { return Manager->GetOrCreateInjectedInstanceData(AActor::StaticClass(), Tags); };
		TWeakObjectPtr<UInstancedActorsData> Discarded;
		if (Parameters == TEXT("EndPlayDuringConstruction"))
		{
			UInstancedActorsInjectedTestData::ConstructionCallback = [&](UInstancedActorsInjectedTestData& Constructed)
			{
				if (!Discarded.IsValid())
				{
					Discarded = &Constructed;
					Manager->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
				}
			};
		}
		UInstancedActorsData* Data = AddSource();
		UInstancedActorsInjectedTestData::ConstructionCallback = nullptr;
		if (Parameters == TEXT("EndPlayDuringConstruction"))
		{
			TestNull(TEXT("Teardown during construction prevents publication"), Data);
			TestEqual(TEXT("Failed construction leaves no slot"), Manager->GetAllInstanceData().Num(), 1);
			CollectGarbage(RF_NoFlags, true);
			TestFalse(TEXT("Failed construction releases the private object"), Discarded.IsValid());
			Manager->DispatchBeginPlay();
			Data = AddSource();
		}
		if (!TestNotNull(TEXT("Ready authority publishes the requested injected source"), Data)) { return false; }
		TestTrue(TEXT("The cooked object is never reused as injected data"), Data != &Cooked && Data->IsInjectedInstanceData() && Data->HasAnyFlags(RF_Transient));
		TestFalse(TEXT("Injected data does not claim a stable network name"), static_cast<UObject*>(Data)->IsNameStableForNetworking());
		TestTrue(TEXT("Cooked data keeps its stable network name"), static_cast<UObject*>(&Cooked)->IsNameStableForNetworking());
		TestEqual(TEXT("ID assignment observes the cooked cursor at publication"), Data->ID, uint16(100));
		TestTrue(TEXT("ID lookup resolves the injected object"), Manager->FindInstanceDataByID(Data->ID) == Data);
		TestTrue(TEXT("Cooked ID lookup remains unchanged"), Manager->FindInstanceDataByID(Cooked.ID) == &Cooked);
		TestTrue(TEXT("Publication registers the injected source for replication"), Manager->IsReplicatedSubObjectRegistered(Data));
		TestEqual(TEXT("Publication does not advance cooked allocation"), Manager->GetCookedAllocationCursor(), uint16(100));
		if (Parameters == TEXT("CookedSeparationAndReuse"))
		{
			TestTrue(TEXT("Identical requests reuse the published source"), AddSource() == Data);
			Data->ActorClass = APawn::StaticClass();
			TestTrue(TEXT("The requested source still finds its data after an effective class change"), AddSource() == Data);
			UInstancedActorsData* OtherClass = Manager->GetOrCreateInjectedInstanceData(APawn::StaticClass(), Tags);
			UInstancedActorsData* OtherTags = Manager->GetOrCreateInjectedInstanceData(AActor::StaticClass(), FInstancedActorsTagSet());
			TestTrue(TEXT("A direct request for the effective class is a distinct source"), OtherClass && OtherClass != Data);
			TestTrue(TEXT("Different additional tags are a distinct source"), OtherTags && OtherTags != Data && OtherTags != OtherClass);
			TestEqual(TEXT("Only cooked plus the three requested sources exist"), Manager->GetAllInstanceData().Num(), 4);
		}
		return !HasAnyErrors();
	}

	// Late initialization cases
	auto* Cooked = CastChecked<UInstancedActorsInjectedTestData>(&Manager->GetOrCreateActorInstanceData(AActor::StaticClass(), FInstancedActorsTagSet(), false));
	Cooked->AddInstance(FTransform(FVector(100, 200, 300)), false);
	Cooked->SetupLoadedInstances();
	Manager->SetupLoadedInstances();
	if (!TestWorld.BeginPlay()) { return false; }

	const TSubclassOf<AActor> SourceClass = AInstancedActorsInjectedTestSourceActor::StaticClass();
	const TSubclassOf<AActor> ReplacementClass = AInstancedActorsInjectedTestMeshActor::StaticClass();
	if (Parameters == TEXT("LateInitBeforeStartup"))
	{
		CallbackData = CastChecked<UInstancedActorsInjectedTestData>(Manager->GetOrCreateInjectedInstanceData(SourceClass, FInstancedActorsTagSet()));
		TestFalse(TEXT("Stored injected data waits for manager startup"), Manager->TryInitializeInjectedInstanceData(*CallbackData));
		TestEqual(TEXT("No data hook runs before manager startup"), CallbackData->InitializeCount, 0);
	}
	Manager->RequestRegistration();
	UInstancedActorsSubsystem* Subsystem = Manager->GetInstancedActorSubsystem();
	if (!TestNotNull(TEXT("The manager is registered"), Subsystem)) { return false; }
	Subsystem->Tick(0.0f);
	if (!TestTrue(TEXT("The cooked population has started"), Manager->HasSpawnedEntities())) { return false; }
	if (Parameters == TEXT("LateInitBeforeStartup"))
	{
		TestEqual(TEXT("Normal startup initializes the empty injected source"), CallbackData->InitializeCount, 1);
		TestTrue(TEXT("The helper reuses an initialized empty source"), Manager->TryInitializeInjectedInstanceData(*CallbackData));
		TestEqual(TEXT("Empty source reuse does not initialize twice"), CallbackData->InitializeCount, 1);
		return !HasAnyErrors();
	}

	const TArray<FMassEntityHandle> CookedEntities = Cooked->Entities;
	FGameplayTagContainer AdditionalTags;
	AdditionalTags.AddTag(GetInjectedTestTagAdditional());
	FSharedStruct SourceSettings = Subsystem->GetOrCompileSettingsForActorClass(SourceClass);
	FSharedStruct ReplacementSettings = Subsystem->GetOrCompileSettingsForActorClass(ReplacementClass);
	const bool bOverrideClass = Parameters == TEXT("LateInitRequestedSettings") || Parameters == TEXT("LateInitRestart");
	SourceSettings.Get<FInstancedActorsSettings>().bOverride_ActorClass = bOverrideClass;
	SourceSettings.Get<FInstancedActorsSettings>().ActorClass = ReplacementClass;
	SourceSettings.Get<FInstancedActorsSettings>().bOverride_GameplayTags = true;
	SourceSettings.Get<FInstancedActorsSettings>().GameplayTags.AddTag(GetInjectedTestTagSource());
	ReplacementSettings.Get<FInstancedActorsSettings>().bOverride_GameplayTags = true;
	ReplacementSettings.Get<FInstancedActorsSettings>().GameplayTags.AddTag(GetInjectedTestTagReplacement());

	const TArray<FTransform> Input = { FTransform(FVector(10, 20, 30)), FTransform(FVector(40, 50, 60)) };
	FInstancedActorsInstanceIndex First;
	CallbackData = Cast<UInstancedActorsInjectedTestData>(Manager->SeedInjectedTransforms(SourceClass, FInstancedActorsTagSet(AdditionalTags), Input, First));
	if (!TestNotNull(TEXT("A new injected source was requested after startup"), CallbackData)) { return false; }
	if (Parameters == TEXT("LateInitEndPlay")) { CallbackData->InitializeCallback = [&] { Manager->RouteEndPlay(EEndPlayReason::RemovedFromWorld); }; }
	const bool bInitialized = Manager->TryInitializeInjectedInstanceData(*CallbackData);
	CallbackData->InitializeCallback = nullptr;
	UMassSpawnerSubsystem* Spawner = World->GetSubsystem<UMassSpawnerSubsystem>();
	if (!TestNotNull(TEXT("The Mass spawner exists"), Spawner)) { return false; }
	if (Parameters == TEXT("LateInitEndPlay"))
	{
		TestFalse(TEXT("A stopped manager does not report successful initialization"), bInitialized);
		TestFalse(TEXT("EndPlay releases the new template"), Spawner->GetMutableTemplateRegistryInstance().FindTemplateFromTemplateID(CallbackData->EntityTemplateID) != nullptr);
		TestEqual(TEXT("EndPlay removes the new visualization"), CallbackData->GetVisualizationCount(), 0);
		TestEqual(TEXT("EndPlay deinitializes the new source"), CallbackData->DeinitializeCount, 1);
		TestEqual(TEXT("EndPlay preserves pending records"), CallbackData->GetInjectedLocalTransforms().Num(), Input.Num());
		return !HasAnyErrors();
	}
	if (!TestTrue(TEXT("The late injected source initializes"), bInitialized)) { return false; }

	const FBox ExpectedLocalBounds = AInstancedActorsManager::CalculateBounds(bOverrideClass ? ReplacementClass : SourceClass);
	auto CheckSource = [&]
	{
		TestTrue(TEXT("Settings belong to the requested source"), CallbackData->GetSettingsPtr<FInstancedActorsSettings>() == &SourceSettings.Get<FInstancedActorsSettings>());
		TestTrue(TEXT("The effective class follows source settings"), CallbackData->ActorClass == (bOverrideClass ? ReplacementClass : SourceClass));
		TestTrue(TEXT("The requested class remains available for source matching"), CallbackData->GetInjectedSourceActorClass() == SourceClass);
		TestTrue(TEXT("Additional tags are retained"), CallbackData->GetCombinedTags().HasAll(AdditionalTags));
		TestTrue(TEXT("Requested-source settings tags are applied"), CallbackData->GetCombinedTags().HasTagExact(GetInjectedTestTagSource()));
		TestFalse(TEXT("Replacement-class settings do not replace source settings"), CallbackData->GetCombinedTags().HasTagExact(GetInjectedTestTagReplacement()));
		TestTrue(TEXT("Cached local bounds match the effective actor class"), CallbackData->GetCachedLocalBounds().Equals(ExpectedLocalBounds));
		TestTrue(TEXT("The finalized template is registered"), Spawner->GetMutableTemplateRegistryInstance().FindTemplateFromTemplateID(CallbackData->EntityTemplateID) != nullptr);
		TestTrue(TEXT("The exemplar remains alive"), CallbackData->IsObservedExemplarAlive());
		TestEqual(TEXT("One default visualization was initialized"), CallbackData->GetVisualizationCount(), 1);
	};
	CheckSource();
	const FMassEntityTemplateID TemplateID = CallbackData->EntityTemplateID;
	TestTrue(TEXT("Repeated initialization succeeds without rebuilding"), Manager->TryInitializeInjectedInstanceData(*CallbackData));
	TestEqual(TEXT("The data hook ran once"), CallbackData->InitializeCount, 1);
	TestTrue(TEXT("Repeated initialization retains the same template"), CallbackData->EntityTemplateID == TemplateID);
	TestTrue(TEXT("Cooked entity mappings remain unchanged"), Cooked->Entities == CookedEntities);
	if (Parameters == TEXT("LateInitRequestedSettings"))
	{
		UInstancedActorsData* DirectReplacement = Manager->GetOrCreateInjectedInstanceData(ReplacementClass, FInstancedActorsTagSet(AdditionalTags));
		if (!TestNotNull(TEXT("A direct request for the replacement is a separate source"), DirectReplacement)) { return false; }
		TestTrue(TEXT("The replacement source initializes independently"), Manager->TryInitializeInjectedInstanceData(*DirectReplacement));
		TestTrue(TEXT("A direct replacement request uses its own settings"), DirectReplacement->GetSettingsPtr<FInstancedActorsSettings>() == &ReplacementSettings.Get<FInstancedActorsSettings>());
		TestTrue(TEXT("Repeated original requests still match the original source"), Manager->GetOrCreateInjectedInstanceData(SourceClass, FInstancedActorsTagSet(AdditionalTags)) == CallbackData);
	}
	if (Parameters == TEXT("LateInitRestart"))
	{
		Manager->RouteEndPlay(EEndPlayReason::RemovedFromWorld);
		RestartManager(*Manager);
		Manager->GetInstancedActorSubsystem()->Tick(0.0f);
		TestEqual(TEXT("The new life initializes the source once"), CallbackData->InitializeCount, 2);
		CheckSource();
		TestEqual(TEXT("Pending records survive actor reentry"), CallbackData->GetInjectedLocalTransforms().Num(), Input.Num());
	}
	return !HasAnyErrors();
}
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

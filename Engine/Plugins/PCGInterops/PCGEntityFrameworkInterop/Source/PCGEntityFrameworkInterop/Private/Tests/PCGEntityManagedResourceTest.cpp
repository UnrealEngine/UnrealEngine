// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "PCGEntityManagedResource.h"
#include "PCGComponentLite.h"
#include "PCGGraph.h"
#include "PCGGraphExecutionStateInterface.h"
#include "PCGManagedActors.h"
#include "Elements/PCGDataFromEntity.h"
#include "Helpers/PCGEntityChangeOrigin.h"
#include "Subsystems/PCGSubsystem.h"

#include "Component.h"
#include "Entity.h"
#include "TransformEntityComponent.h"
#include "Components/BoxComponent.h"
#include "Containers/BitArray.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

namespace PCGEntityFrameworkInteropTests
{
	/** Isolated editor world with a real PCG subsystem, whose tracking manager receives the SceneGraph change notifications. */
	struct FWorldHarness
	{
		static constexpr float TickDeltaSeconds = 1.0f / 60.0f;
		static constexpr int32 MaxTicks = 10000;

		FWorldHarness()
		{
			UWorld::InitializationValues WorldInitialization;
			WorldInitialization.CreateNavigation(false).CreateAISystem(false);

			const FName WorldName = MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), FName("PCGEntityTestWorld"));
			FWorldContext& WorldContext = GEngine->CreateNewWorldContext(EWorldType::Editor);
			World = UWorld::CreateWorld(EWorldType::Editor, /*bInformEngineOfWorld=*/false, WorldName, GetTransientPackage(), /*bAddToRoot=*/true, SP_NumPlatforms, &WorldInitialization);
			check(World);
			WorldContext.SetCurrentWorld(World);

			Subsystem = UPCGSubsystem::GetInstance(World);
			check(Subsystem);
		}

		~FWorldHarness()
		{
			GEngine->ShutdownWorldNetDriver(World);
			World->DestroyWorld(/*bInformEngineOfWorld=*/true);
			GEngine->DestroyWorldContext(World);
			World->RemoveFromRoot();
		}

		/** Registered component with the graph assigned, ticked until the refresh scheduled by the assignment is done. */
		UPCGComponentLite* AddComponent(UPCGGraph* InGraph)
		{
			FActorSpawnParameters SpawnParams;
			SpawnParams.ObjectFlags = RF_Transient;
			AActor* Actor = World->SpawnActor<AActor>(SpawnParams);

			// Registration reads the actor bounds: the root exists before the PCG component.
			UBoxComponent* Bounds = NewObject<UBoxComponent>(Actor, FName("Bounds"), RF_Transient);
			Bounds->SetBoxExtent(FVector(500.0));
			Bounds->SetMobility(EComponentMobility::Static);
			Bounds->RegisterComponent();
			Actor->AddInstanceComponent(Bounds);
			Actor->SetRootComponent(Bounds);

			UPCGComponentLite* Component = NewObject<UPCGComponentLite>(Actor, NAME_None, RF_Transient);
			Actor->AddInstanceComponent(Component);
			Component->RegisterComponent();
			Component->SetGraphInterface(InGraph);

			for (int32 Tick = 0; Tick < MaxTicks; ++Tick)
			{
				Subsystem->Tick(TickDeltaSeconds);
				FTSTicker::GetCoreTicker().Tick(TickDeltaSeconds);

				if (!Subsystem->IsAnyGraphCurrentlyExecuting() && !Component->IsGenerating() && !Component->IsCleaningUp() && !Component->IsRefreshInProgress())
				{
					break;
				}
			}

			return Component;
		}

		UWorld* World = nullptr;
		UPCGSubsystem* Subsystem = nullptr;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGEntityManagedResourceTest, "Plugins.PCG.SceneGraph.ManagedEntityCleanup", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPCGEntityManagedResourceTest::RunTest(const FString& Parameters)
{
	UObject* ExecutionSource = NewObject<UPCGGraph>();
	UPCGManagedEntities* Resource = NewObject<UPCGManagedEntities>(ExecutionSource);
	verse::entity* Root = NewObject<verse::entity>();
	verse::entity* Generated = UE::SceneGraphAPI::CreateEntity(Root);
	verse::entity* Descendant = UE::SceneGraphAPI::CreateEntity(Generated);
	verse::entity* Unrelated = UE::SceneGraphAPI::CreateEntity(Root);
	verse::transform_component* Component = UE::SceneGraphAPI::AddTransformComponent(Descendant);
	Resource->RootEntity = Root;
	Resource->GeneratedEntities.Emplace(Generated);

	TestTrue(TEXT("Resource owns its generated entity"), Resource->IsManaging(Generated));
	TestTrue(TEXT("Resource owns descendants of its generated entity"), Resource->IsManaging(Descendant));
	TestTrue(TEXT("Resource owns components of generated descendants"), Resource->IsManaging(Component));
	TestFalse(TEXT("Resource does not own its attachment root"), Resource->IsManaging(Root));
	TestFalse(TEXT("Resource does not own unrelated siblings"), Resource->IsManaging(Unrelated));
	TestFalse(TEXT("Resource does not own null objects"), Resource->IsManaging(nullptr));

	TSet<TSoftObjectPtr<AActor>> ActorsToDelete;
	UObject* OuterOrigin = NewObject<UPCGGraph>();
	{
		FPCGEntityChangeOriginScope OuterScope(OuterOrigin);
		TestTrue(TEXT("Cleanup releases the resource"), Resource->Release(true, ActorsToDelete));
		TestTrue(TEXT("Cleanup restores an enclosing change origin"), FPCGEntityChangeOriginScope::GetCurrentOrigin() == OuterOrigin);
	}

	TestNull(TEXT("Cleanup detaches the generated subtree"), Generated->GetParentNative());
	TestTrue(TEXT("Cleanup preserves unrelated siblings"), Unrelated->GetParentNative() == Root);
	TestTrue(TEXT("Cleanup clears generated references"), Resource->GeneratedEntities.IsEmpty());
	TestTrue(TEXT("Cleanup does not delete actors"), ActorsToDelete.IsEmpty());
	TestFalse(TEXT("Released resources no longer manage descendants"), Resource->IsManaging(Descendant));
	TestTrue(TEXT("Repeated cleanup is safe"), Resource->Release(true, ActorsToDelete));
	TestNull(TEXT("Cleanup does not leave a change origin behind"), FPCGEntityChangeOriginScope::GetCurrentOrigin());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGEntityUnattachedChangeTest, "Plugins.PCG.SceneGraph.UnattachedEntityChanges", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPCGEntityUnattachedChangeTest::RunTest(const FString& Parameters)
{
	PCGEntityFrameworkInteropTests::FWorldHarness Harness;
	UPCGGraph* Graph = NewObject<UPCGGraph>();
	UPCGDataFromEntitySettings* Settings = nullptr;
	Graph->AddNodeOfType<UPCGDataFromEntitySettings>(Settings);
	Settings->DataSource = EPCGDataFromEntityDataSource::All;
	UPCGComponentLite* Source = Harness.AddComponent(Graph);
	UTEST_TRUE("All entities are tracked", Source->GetExecutionState().GatherTrackingKeys().Contains(FPCGSelectionKey(verse::entity::StaticClass())));
	Source->bDirtyGenerated = false;

	// The mesh spawner authors components before attaching the entity or registering its managed resource.
	verse::entity* Entity = NewObject<verse::entity>();
	verse::component* Component = UE::SceneGraphAPI::ConstructComponent(Entity, verse::transform_component::StaticClass());
	UTEST_NULL("New entity has no world", Entity->GetWorld());
	UTEST_NOT_NULL("New component", Component);
	FPropertyChangedEvent Event(nullptr);
	{
		FPCGEntityChangeOriginScope ChangeOrigin(Source);
		FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(Entity, Event);
		UTEST_FALSE("Unattached entity does not dirty its generating graph", Source->bDirtyGenerated);
		FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(Component, Event);
		UTEST_FALSE("Unattached component does not dirty its generating graph", Source->bDirtyGenerated);
	}

	FCoreUObjectDelegates::OnObjectPropertyChanged.Broadcast(Entity, Event);
	UTEST_FALSE("Worldless entity changes do not dirty an unrelated world", Source->bDirtyGenerated);
	return true;
}

namespace PCGEntityFrameworkInteropTests
{
	/** Checks that the batch queries of Resource answer for each object what IsManaging answers for it. */
	static bool BatchQueriesAgreeWithIsManaging(FAutomationTestBase& Test, const UPCGManagedResource& Resource, TConstArrayView<const UObject*> Objects, const FString& What)
	{
		bool bAgree = true;
		bool bAnyManaged = false;

		TBitArray<> Mask(false, Objects.Num());
		Resource.GetManagedMask(Objects, Mask);

		for (int32 Index = 0; Index < Objects.Num(); ++Index)
		{
			const bool bManaged = Resource.IsManaging(Objects[Index]);
			bAnyManaged |= bManaged;
			bAgree &= Test.TestEqual(FString::Printf(TEXT("%s: mask of object %d"), *What, Index), static_cast<bool>(Mask[Index]), bManaged);
			bAgree &= Test.TestEqual(FString::Printf(TEXT("%s: any of object %d alone"), *What, Index), Resource.IsManagingAny(MakeArrayView(&Objects[Index], 1)), bManaged);
		}

		bAgree &= Test.TestEqual(FString::Printf(TEXT("%s: any of all objects"), *What), Resource.IsManagingAny(Objects), bAnyManaged);

		TBitArray<> AllSet(true, Objects.Num());
		Resource.GetManagedMask(Objects, AllSet);
		bAgree &= Test.TestEqual(FString::Printf(TEXT("%s: set bits stay set"), *What), AllSet.CountSetBits(), Objects.Num());
		return bAgree;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPCGManagedEntitiesBatchQueriesTest, "Plugins.PCG.SceneGraph.ManagedEntityBatchQueries", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FPCGManagedEntitiesBatchQueriesTest::RunTest(const FString& Parameters)
{
	using PCGEntityFrameworkInteropTests::BatchQueriesAgreeWithIsManaging;

	UObject* ExecutionSource = NewObject<UPCGGraph>();
	UPCGManagedEntities* Resource = NewObject<UPCGManagedEntities>(ExecutionSource);
	verse::entity* Root = NewObject<verse::entity>();
	verse::entity* Deep = UE::SceneGraphAPI::CreateEntity(Root);
	verse::entity* DeepChild = UE::SceneGraphAPI::CreateEntity(Deep);
	verse::entity* DeepGrandchild = UE::SceneGraphAPI::CreateEntity(DeepChild);
	verse::transform_component* DeepComponent = UE::SceneGraphAPI::AddTransformComponent(DeepGrandchild);
	verse::entity* Flat = UE::SceneGraphAPI::CreateEntity(Root);
	verse::entity* Unrelated = UE::SceneGraphAPI::CreateEntity(Root);
	verse::entity* UnrelatedChild = UE::SceneGraphAPI::CreateEntity(Unrelated);
	verse::transform_component* UnrelatedComponent = UE::SceneGraphAPI::AddTransformComponent(UnrelatedChild);
	verse::entity* Garbage = UE::SceneGraphAPI::CreateEntity(Root);
	verse::entity* GarbageChild = UE::SceneGraphAPI::CreateEntity(Garbage);
	verse::entity* Late = UE::SceneGraphAPI::CreateEntity(Root);
	UObject* NotAnEntity = NewObject<UPCGGraph>();

	Resource->RootEntity = Root;
	Resource->GeneratedEntities.Emplace(Deep);
	Resource->GeneratedEntities.Emplace(Flat);
	Resource->GeneratedEntities.Emplace(Garbage);
	Garbage->MarkAsGarbage();

	const TArray<const UObject*> Objects = { Root, Deep, DeepChild, DeepGrandchild, DeepComponent, Flat, Unrelated, UnrelatedChild, UnrelatedComponent, Garbage, GarbageChild, Late, NotAnEntity, nullptr };

	UTEST_TRUE("Generated subtrees", Resource->IsManaging(DeepGrandchild) && Resource->IsManaging(DeepComponent) && Resource->IsManaging(Flat));
	UTEST_FALSE("A garbage generated entity is not managed", Resource->IsManaging(GarbageChild));
	BatchQueriesAgreeWithIsManaging(*this, *Resource, Objects, TEXT("Generated"));

	const TArray<const UObject*> Unmanaged = { Root, Unrelated, UnrelatedChild, UnrelatedComponent, NotAnEntity, nullptr };
	UTEST_FALSE("No object of an unmanaged batch is managed", Resource->IsManagingAny(Unmanaged));
	UTEST_FALSE("Nothing is managed in an empty batch", Resource->IsManagingAny({}));

	Resource->GeneratedEntities.Emplace(Late);
	UTEST_TRUE("An entity added after a query is managed", Resource->IsManagingAny(Objects) && Resource->IsManaging(Late));
	BatchQueriesAgreeWithIsManaging(*this, *Resource, Objects, TEXT("After an add"));

	TSet<TSoftObjectPtr<AActor>> ActorsToDelete;
	Resource->Release(true, ActorsToDelete);
	UTEST_FALSE("Nothing is managed once released", Resource->IsManagingAny(Objects));
	BatchQueriesAgreeWithIsManaging(*this, *Resource, Objects, TEXT("Released"));

	// UPCGManagedActors only overrides IsManaging, so it answers the batch queries with the defaults.
	PCGEntityFrameworkInteropTests::FWorldHarness Harness;
	FActorSpawnParameters SpawnParams;
	SpawnParams.ObjectFlags = RF_Transient;
	AActor* GeneratedActor = Harness.World->SpawnActor<AActor>(SpawnParams);
	AActor* OtherActor = Harness.World->SpawnActor<AActor>(SpawnParams);
	UPCGManagedActors* ManagedActors = NewObject<UPCGManagedActors>(ExecutionSource);
	ManagedActors->GetMutableGeneratedActors().Emplace(GeneratedActor);

	const TArray<const UObject*> ActorObjects = { OtherActor, GeneratedActor, Deep, nullptr };
	UTEST_TRUE("The default any query finds the generated actor", ManagedActors->IsManagingAny(ActorObjects));
	BatchQueriesAgreeWithIsManaging(*this, *ManagedActors, ActorObjects, TEXT("Defaults"));
	UTEST_FALSE("The default any query ignores other objects", ManagedActors->IsManagingAny({ OtherActor, Deep, nullptr }));
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

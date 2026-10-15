// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "PCGEntityManagedResource.h"
#include "PCGComponentLite.h"
#include "PCGGraph.h"
#include "PCGGraphExecutionStateInterface.h"
#include "Elements/PCGDataFromEntity.h"
#include "Helpers/PCGEntityChangeOrigin.h"
#include "Subsystems/PCGSubsystem.h"

#include "Component.h"
#include "Entity.h"
#include "TransformEntityComponent.h"
#include "Components/BoxComponent.h"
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

#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

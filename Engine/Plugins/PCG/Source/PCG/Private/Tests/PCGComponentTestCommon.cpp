// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/PCGComponentTestCommon.h"

#if WITH_EDITOR

#include "PCGGraph.h"
#include "PCGManagedISMComponent.h"
#include "PCGNode.h"
#include "PCGSubsystem.h"
#include "Elements/PCGStaticMeshSpawner.h"
#include "MeshSelectors/PCGMeshDescriptorWrapper.h"
#include "MeshSelectors/PCGMeshSelectorWeightedStruct.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "UObject/Package.h"

namespace PCGComponentTestCommon
{
	UPCGGraph* MakePointsGraph(TConstArrayView<FTransform> InTransforms)
	{
		UPCGGraph* Graph = NewObject<UPCGGraph>();
		UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Graph, InTransforms);
		Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
		return Graph;
	}

	UPCGGraph* MakePointsGraph(int32 InNumPoints)
	{
		TArray<FTransform> Transforms;
		for (int32 Index = 0; Index < InNumPoints; ++Index)
		{
			Transforms.Emplace(FVector(100.0 * Index, 0.0, 0.0));
		}

		return MakePointsGraph(Transforms);
	}

	UPCGGraph* MakeMeshGraph()
	{
		UPCGGraph* Graph = NewObject<UPCGGraph>();
		UPCGNode* PointsNode = PCGTestsCommon::AddCreatePointsNode(Graph, { FTransform::Identity });

		UPCGStaticMeshSpawnerSettings* SpawnerSettings = nullptr;
		UPCGNode* SpawnerNode = Graph->AddNodeOfType<UPCGStaticMeshSpawnerSettings>(SpawnerSettings);
		FPCGMeshSelectorWeightedStruct& MeshSelector = SpawnerSettings->SetMeshSelector<FPCGMeshSelectorWeightedStruct>();
		FPCGMeshSelectorWeightedStructEntry& MeshEntry = MeshSelector.MeshEntries.Emplace_GetRef();
		MeshEntry.Descriptor.InitializeAs<FPCGStaticMeshDescriptorWrapper>();
		MeshEntry.Descriptor.GetMutable<FPCGStaticMeshDescriptorWrapper>().Descriptor.StaticMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));

		Graph->AddEdge(PointsNode, PCGPinConstants::DefaultOutputLabel, SpawnerNode, PCGPinConstants::DefaultInputLabel);
		Graph->AddEdge(SpawnerNode, PCGPinConstants::DefaultOutputLabel, Graph->GetOutputNode(), PCGPinConstants::DefaultOutputLabel);
		return Graph;
	}

	UInstancedStaticMeshComponent* FindSpawnedMeshComponent(UPCGComponentBase* InComponent)
	{
		UPCGManagedISMComponent* Resource = FindManagedResource<UPCGManagedISMComponent>(InComponent);
		return Resource ? Resource->GetComponent() : nullptr;
	}

	FWorldHarness::FWorldHarness(EWorldType::Type InWorldType)
	{
		UWorld::InitializationValues WorldInitialization;
		WorldInitialization.CreateNavigation(false).CreateAISystem(false);

		const FName WorldName = MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), TEXT("PCGComponentTestWorld"));
		FWorldContext& WorldContext = GEngine->CreateNewWorldContext(InWorldType);
		World = UWorld::CreateWorld(InWorldType, /*bInformEngineOfWorld=*/false, WorldName, GetTransientPackage(), /*bAddToRoot=*/true, SP_NumPlatforms, &WorldInitialization);
		check(World);
		WorldContext.SetCurrentWorld(World);

		Subsystem = UPCGSubsystem::GetInstance(World);
		check(Subsystem);
		GenerationDoneHandle = Subsystem->GetOnPCGSourceGenerationDone().AddLambda([this](IPCGBaseSubsystem*, IPCGGraphExecutionSource*, EPCGGenerationStatus InStatus)
		{
			GenerationStatuses.Add(InStatus);
		});
	}

	FWorldHarness::~FWorldHarness()
	{
		Subsystem->GetOnPCGSourceGenerationDone().Remove(GenerationDoneHandle);

		GEngine->ShutdownWorldNetDriver(World);
		World->DestroyWorld(/*bInformEngineOfWorld=*/true);
		GEngine->DestroyWorldContext(World);
		World->RemoveFromRoot();
	}

	AActor* FWorldHarness::SpawnActor(TConstArrayView<FName> InTags, const FVector& InExtent)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.ObjectFlags = RF_Transient;
		AActor* Actor = World->SpawnActor<AActor>(SpawnParams);
		Actor->Tags.Append(InTags.GetData(), InTags.Num());

		// Registration reads the actor bounds: the root exists before any PCG component.
		UBoxComponent* Bounds = NewObject<UBoxComponent>(Actor, TEXT("Bounds"), RF_Transient);
		Bounds->SetBoxExtent(InExtent);
		Bounds->SetMobility(EComponentMobility::Static);
		Bounds->RegisterComponent();
		Actor->AddInstanceComponent(Bounds);
		Actor->SetRootComponent(Bounds);

		return Actor;
	}

	void FWorldHarness::RegisterComponent(UPCGComponentBase* InComponent, bool bCreatedByConstructionScript)
	{
		if (bCreatedByConstructionScript)
		{
			InComponent->CreationMethod = EComponentCreationMethod::SimpleConstructionScript;
		}
		else
		{
			InComponent->GetOwner()->AddInstanceComponent(InComponent);
		}

		InComponent->RegisterComponent();
		Components.Add(InComponent);
	}

	void FWorldHarness::AssignGraph(UPCGComponentBase* InComponent, UPCGGraph* InGraph)
	{
		InComponent->SetGraphInterface(InGraph);
		TickUntilIdle();
	}

	bool FWorldHarness::IsIdle() const
	{
		if (Subsystem->IsAnyGraphCurrentlyExecuting())
		{
			return false;
		}

		for (const UPCGComponentBase* Component : Components)
		{
			if (IsValid(Component) && (Component->IsGenerating() || Component->IsCleaningUp() || Component->IsRefreshInProgress()))
			{
				return false;
			}
		}

		return true;
	}

	bool FWorldHarness::TickUntilIdle()
	{
		for (int32 Tick = 0; Tick < MaxTicks; ++Tick)
		{
			Subsystem->Tick(TickDeltaSeconds);
			FTSTicker::GetCoreTicker().Tick(TickDeltaSeconds);

			if (IsIdle())
			{
				return true;
			}
		}

		return false;
	}

	bool FComponentAutomationTest::TestGenerationStatuses(const TCHAR* What, TConstArrayView<EPCGGenerationStatus> InActual, std::initializer_list<EPCGGenerationStatus> InExpected)
	{
		const TArray<EPCGGenerationStatus> Actual(InActual.GetData(), InActual.Num());
		const TArray<EPCGGenerationStatus> Expected(InExpected);
		return TestTrue(What, Actual == Expected);
	}
}

#endif // WITH_EDITOR

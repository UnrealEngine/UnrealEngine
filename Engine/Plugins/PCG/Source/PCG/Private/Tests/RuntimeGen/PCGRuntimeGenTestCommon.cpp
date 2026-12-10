// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tests/RuntimeGen/PCGRuntimeGenTestCommon.h"

#if WITH_EDITOR

#include "PCGComponent.h"
#include "PCGGraph.h"
#include "PCGSubsystem.h"
#include "PCGWorldActor.h"
#include "Grid/PCGPartitionActor.h"
#include "RuntimeGen/GenSources/PCGGenSourceComponent.h"
#include "RuntimeGen/SchedulingPolicies/PCGSchedulingPolicyDistanceAndDirection.h"

#include "Components/BoxComponent.h"
#include "Components/SceneComponent.h"
#include "Containers/Ticker.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "RHI.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "UObject/UObjectGlobals.h"

namespace PCGTestsCommon
{

namespace
{
	void SetBoolProperty(UObject* Object, FName PropertyName, bool bValue)
	{
		FBoolProperty* Property = FindFProperty<FBoolProperty>(Object->GetClass(), PropertyName);
		check(Property);
		Property->SetPropertyValue_InContainer(Object, bValue);
	}
}

void SetComponentGridCellOffset(UPCGComponent* Component, const FVector& Offset, bool bNotifyChange)
{
	Component->GridCellOffset = Offset;

	if (bNotifyChange)
	{
		FProperty* Property = FindFProperty<FProperty>(UPCGComponent::StaticClass(), GET_MEMBER_NAME_CHECKED(UPCGComponent, GridCellOffset));
		check(Property);

		FPropertyChangedEvent Event(Property);
		static_cast<UObject*>(Component)->PostEditChangeProperty(Event);
	}
}

FRuntimeGenTestWorld::FRuntimeGenTestWorld(const FRuntimeGenTestWorldConfig& Config)
{
	// Default to a game world to exercise runtime scheduling; editor worlds also allow testing serialized partition lifecycles.
	const EWorldType::Type WorldType = Config.bCreateEditorWorld ? EWorldType::Editor : EWorldType::Game;
	const FName WorldName = MakeUniqueObjectName(GetTransientPackage(), UWorld::StaticClass(), "PCGRuntimeGenTestWorld");
	const UWorld::InitializationValues InitializationValues = UWorld::InitializationValues()
		.InitializeScenes(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false)
		.ShouldSimulatePhysics(false).CreateFXSystem(false).AllowAudioPlayback(false)
		.CreateWorldPartition(Config.bCreateWorldPartition);

	World = UWorld::CreateWorld(WorldType, false, WorldName, GetTransientPackage(), false, GMaxRHIShaderPlatform, &InitializationValues);
	check(World);

	GEngine->CreateNewWorldContext(WorldType).SetCurrentWorld(World.Get());

	Subsystem = UPCGSubsystem::GetInstance(World.Get());
	check(Subsystem);

	APCGWorldActor* WorldActor = Subsystem->GetPCGWorldActor();
	check(WorldActor);

	WorldActor->bTreatEditorViewportAsGenerationSource = false;
	WorldActor->bTreatPlayerControllersAsGenerationSources = false;

	// Supply spatial bounds before registering PCG so the scheduler can find overlapping cells.
	FActorSpawnParameters SpawnParameters;
	SpawnParameters.ObjectFlags = RF_Transient;

	AActor* Actor = World->SpawnActor<AActor>(SpawnParameters);
	check(Actor);

	UBoxComponent* Bounds = NewObject<UBoxComponent>(Actor, NAME_None, RF_Transient);
	Bounds->SetBoxExtent(Config.BoundsExtent);

	Actor->SetRootComponent(Bounds);
	Actor->AddInstanceComponent(Bounds);
	Bounds->RegisterComponent();
	Actor->SetActorLocation(Config.BoundsCenter);

	Component = NewObject<UPCGComponent>(Actor, NAME_None, RF_Transient);
	Actor->AddInstanceComponent(Component.Get());

	Component->GenerationTrigger = EPCGComponentGenerationTrigger::GenerateAtRuntime;
	Component->SetSchedulingPolicyClass(UPCGSchedulingPolicyDistanceAndDirection::StaticClass());

	Component->SetIsPartitioned(true);

	Graph = NewObject<UPCGGraph>(GetTransientPackage(), NAME_None, RF_Transient);
	SetBoolProperty(Graph.Get(), "bUseHierarchicalGeneration", true);

	FEnumProperty* GridProperty = FindFProperty<FEnumProperty>(UPCGGraph::StaticClass(), "HiGenGridSize");
	check(GridProperty);

	GridProperty->GetUnderlyingProperty()->SetIntPropertyValue(GridProperty->ContainerPtrToValuePtr<void>(Graph.Get()), static_cast<int64>(Config.GridSize));
	SetBoolProperty(Graph.Get(), "bUse2DGrid", Config.bUse2DGrid);
}

FRuntimeGenTestWorld::~FRuntimeGenTestWorld()
{
	Subsystem->CancelAllGeneration();
	World->DestroyWorld(false);
	GEngine->DestroyWorldContext(World.Get());
}

void FRuntimeGenTestWorld::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(World);
	Collector.AddReferencedObject(Graph);
	Collector.AddReferencedObject(Component);
	Collector.AddReferencedObject(Subsystem);
	Collector.AddReferencedObject(GenerationSourceActor);
}

FString FRuntimeGenTestWorld::GetReferencerName() const
{
	return TEXT("PCGTestsCommon::FRuntimeGenTestWorld");
}

void FRuntimeGenTestWorld::Start()
{
	check(!Component->IsRegistered());
	Component->SetGraph(Graph.Get());
	Component->RegisterComponent();
	Subsystem->RegisterOrUpdateExecutionSource(Component.Get());
}

void FRuntimeGenTestWorld::SetGenerationSourceLocation(const FVector& Location)
{
	if (!GenerationSourceActor)
	{
		FActorSpawnParameters SpawnParameters;
		SpawnParameters.ObjectFlags = RF_Transient;

		GenerationSourceActor = World->SpawnActor<AActor>(SpawnParameters);

		// The source reads its owner's location, so the actor needs a movable root.
		USceneComponent* Root = NewObject<USceneComponent>(GenerationSourceActor.Get(), NAME_None, RF_Transient);
		GenerationSourceActor->SetRootComponent(Root);
		GenerationSourceActor->AddInstanceComponent(Root);
		Root->RegisterComponent();

		// Registration makes this source visible to the world's runtime scheduler.
		UPCGGenSourceComponent* Source = NewObject<UPCGGenSourceComponent>(GenerationSourceActor.Get(), NAME_None, RF_Transient);
		GenerationSourceActor->AddInstanceComponent(Source);
		Source->RegisterComponent();
	}

	GenerationSourceActor->SetActorLocation(Location);
}

void FRuntimeGenTestWorld::Tick()
{
	constexpr float DeltaSeconds = 1.0f / 30.0f;
	// PCG elements can yield until the module's next core ticker callback.
	FTSTicker::GetCoreTicker().Tick(DeltaSeconds);
	Subsystem->Tick(DeltaSeconds);
	FPlatformProcess::SleepNoStats(0.0f);
}

bool FRuntimeGenTestWorld::TickUntil(FAutomationTestBase& Test, const TCHAR* Description, TFunctionRef<bool()> Predicate)
{
	const double Deadline = FPlatformTime::Seconds() + 30.0;

	// Use wall time so stalled asynchronous work cannot keep the test spinning indefinitely.
	while (FPlatformTime::Seconds() < Deadline)
	{
		Tick();

		if (Predicate())
		{
			return true;
		}
	}

	const TArray<UPCGComponent*> LocalComponents = GetLocalComponents();
	int32 GeneratingCount = 0;

	for (const UPCGComponent* LocalComponent : LocalComponents)
	{
		GeneratingCount += LocalComponent->IsGenerating() ? 1 : 0;
	}

	Test.AddError(FString::Printf(TEXT("Timed out waiting for %s (%d local components, %d generating)"), Description, LocalComponents.Num(), GeneratingCount));

	return false;
}

TArray<UPCGComponent*> FRuntimeGenTestWorld::GetLocalComponents() const
{
	TArray<UPCGComponent*> Result;
	for (TActorIterator<APCGPartitionActor> It(World.Get()); It; ++It)
	{
		if (UPCGComponentBase* LocalComponentBase = It->GetLocalComponentBase(Component.Get()))
		{
			if (UPCGComponent* LocalComponent = Cast<UPCGComponent>(LocalComponentBase))
			{
				Result.Add(LocalComponent);
			}
		}
	}
	return Result;
}

}

#endif // WITH_EDITOR

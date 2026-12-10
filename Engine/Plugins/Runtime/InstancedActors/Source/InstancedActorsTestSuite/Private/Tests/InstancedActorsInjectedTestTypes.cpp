// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InstancedActorsInjectedTestTypes.h"
#include "InstancedActorsInjectedTestFixture.h"
#include "AITestsCommon.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameplayTagsManager.h"
#include "InstancedActorsTypes.h"
#include "MassActorSubsystem.h"
#include "MassCommonFragments.h"
#include "MassEntityTemplate.h"
#include "Mass/ExecutionContext.h"
#include "UObject/ConstructorHelpers.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(InstancedActorsInjectedTestTypes)

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
namespace UE::InstancedActorsTestSuite::Private
{
	FGameplayTag GetInjectedTestTag(FName TagName)
	{
		// Register on demand during test runs instead of static initialization in an UncookedOnly module
		return UGameplayTagsManager::Get().AddNativeGameplayTag(TagName);
	}
}
#endif

TWeakObjectPtr<UWorld> UInstancedActorsInjectedTestSubsystem::CreationWorld;
TFunction<void(UInstancedActorsInjectedTestData&)> UInstancedActorsInjectedTestData::ConstructionCallback;

bool UInstancedActorsInjectedTestSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	return Outer == CreationWorld.Get() && Super::ShouldCreateSubsystem(Outer);
}

void UInstancedActorsInjectedTestData::PostInitProperties()
{
	Super::PostInitProperties();
	if (!IsTemplate() && ConstructionCallback)
	{
		ConstructionCallback(*this);
	}
}

void UInstancedActorsInjectedTestData::ModifyEntityTemplate(FMassEntityTemplateData& ModifiedTemplate, const AActor& ExemplarActor)
{
	ObservedExemplar = &ExemplarActor;
	Super::ModifyEntityTemplate(ModifiedTemplate, ExemplarActor);
	if (bAddGuidFragment)
	{
		ModifiedTemplate.AddFragment<FMassGuidFragment>();
	}
}

void UInstancedActorsInjectedTestData::OnInjectedInstanceBatchSpawned()
{
	++BatchHookCount;
	BoundsAtBatchHook.Add(Bounds);
	EntitySlotsAtBatchHook.Add(Entities.Num());
	if (BatchHookCallback)
	{
		BatchHookCallback();
	}
}

void UInstancedActorsInjectedTestData::ApplyInstanceDelta(FMassEntityManager& EntityManager, const FInstancedActorsDelta& Delta, TArray<FInstancedActorsInstanceIndex>& OutEntitiesToRemove)
{
	Super::ApplyInstanceDelta(EntityManager, Delta, OutEntitiesToRemove);
	if (ApplyDeltaCallback)
	{
		ApplyDeltaCallback();
	}
}

void UInstancedActorsInjectedTestData::SetTestCollisionMapping(UInstancedStaticMeshComponent& Component, uint16 TouchCounter, int32 InstanceIndex)
{
	// Seed an already built cache to isolate manager routing from physics and Mass materialization
	FInstancedActorsVisualizationInfo& Visualization = InstanceVisualizations.AddDefaulted_GetRef();
	Visualization.ISMComponents.Add(&Component);
	Visualization.CachedTouchCounter = TouchCounter;
	Visualization.CollisionIndexToEntityIndexMap = { INDEX_NONE, InstanceIndex };
}

AInstancedActorsInjectedTestManager::AInstancedActorsInjectedTestManager()
{
	InstancedActorsDataClass = UInstancedActorsInjectedTestData::StaticClass();
}

void AInstancedActorsInjectedTestManager::SetTestCell(const FBox& Bounds, const FTransform& ManagerToCell, const FGuid& GridGuid, FName InRuntimeGrid, TOptional<bool> bHasSavedRuntimeGrid)
{
	// Transient fixtures supply the properties normally populated by cooking
	*FindFieldChecked<FStructProperty>(AInstancedActorsManager::StaticClass(), TEXT("ManagerCellBounds"))->ContainerPtrToValuePtr<FBox>(this) = Bounds;
	*FindFieldChecked<FStructProperty>(AInstancedActorsManager::StaticClass(), TEXT("ManagerToCellTransform"))->ContainerPtrToValuePtr<FTransform>(this) = ManagerToCell;
#if WITH_EDITOR
	SetGridGuid(GridGuid);
#else
	*FindFieldChecked<FStructProperty>(AInstancedActorsManager::StaticClass(), TEXT("ManagerGridGuid"))->ContainerPtrToValuePtr<FGuid>(this) = GridGuid;
#endif
	*FindFieldChecked<FNameProperty>(AInstancedActorsManager::StaticClass(), TEXT("ManagerRuntimeGrid"))->ContainerPtrToValuePtr<FName>(this) = InRuntimeGrid;
	FindFieldChecked<FBoolProperty>(AInstancedActorsManager::StaticClass(), TEXT("bHasSavedManagerRuntimeGrid"))->SetPropertyValue_InContainer(this, bHasSavedRuntimeGrid.Get(GridGuid.IsValid()));
}

UInstancedActorsData* AInstancedActorsInjectedTestManager::SeedInjectedTransforms(TSubclassOf<AActor> SourceActorClass, const FInstancedActorsTagSet& AdditionalInstanceTags,
	TConstArrayView<FTransform> LocalTransforms, FInstancedActorsInstanceIndex& OutFirstInstanceIndex)
{
	FTestConsoleVariable EnableInjection(TEXT("IA.EnableExperimentalInstanceInjection"));
	EnableInjection.Set(TEXT("1"));
	const TArray<FInstancedActorsInstanceHandle> Handles = InjectActorInstances(SourceActorClass, LocalTransforms, false, AdditionalInstanceTags);
	if (Handles.IsEmpty() || !Handles[0].IsValid())
	{
		return nullptr;
	}
	OutFirstInstanceIndex = Handles[0].GetInstanceIndex();
	return Handles[0].GetInstanceActorData();
}

void AInstancedActorsInjectedTestManager::PostActorCreated()
{
	Super::PostActorCreated();
	SetTestCell(FBox(FVector(-HALF_WORLD_MAX), FVector(HALF_WORLD_MAX)));
}

void AInstancedActorsInjectedTestManager::OnInitializeModifyAndSpawnEntities()
{
	++InitialPopulationCount;
	if (InitializationCallback)
	{
		InitializationCallback();
	}
	Super::OnInitializeModifyAndSpawnEntities();
}

UInstancedActorsInjectedTestObserver::UInstancedActorsInjectedTestObserver() : EntityQuery(*this)
{
	bAutoRegisterWithProcessingPhases = false;
	ExecutionFlags = int32(EProcessorExecutionFlags::All);
}

void UInstancedActorsInjectedTestObserver::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FInstancedActorsFragment>(EMassFragmentAccess::ReadOnly);
}

void UInstancedActorsInjectedTestObserver::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext& ChunkContext)
	{
		if (Observe)
		{
			Observe(ChunkContext);
		}
	});
}

UInstancedActorsInjectedBoundaryObserver::UInstancedActorsInjectedBoundaryObserver() : EntityQuery(*this)
{
	bAutoRegisterWithProcessingPhases = false;
	ExecutionFlags = int32(EProcessorExecutionFlags::All);
}

void UInstancedActorsInjectedBoundaryObserver::ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager)
{
	EntityQuery.AddRequirement<FInstancedActorsInjectedBoundaryFragment>(EMassFragmentAccess::ReadOnly);
}

void UInstancedActorsInjectedBoundaryObserver::Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context)
{
	EntityQuery.ForEachEntityChunk(Context, [this](FMassExecutionContext& ChunkContext)
	{
		if (Observe)
		{
			Observe();
		}
	});
}

AInstancedActorsInjectedTestMeshActor::AInstancedActorsInjectedTestMeshActor()
{
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Mesh(TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (Mesh.Succeeded())
	{
		GetStaticMeshComponent()->SetStaticMesh(Mesh.Object);
	}
	GetStaticMeshComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

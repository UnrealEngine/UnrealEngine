// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionCluster.h"

#include "Components/SceneComponent.h"
#include "Editor/ActorLabelUtilities.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "MeshPartition.h"
#include "MeshPartitionClusterActorDesc.h"
#include "MeshPartitionClusterRegistry.h"
#include "MeshPartitionDefinition.h"
#include "MeshPartitionEditorSubsystem.h"

namespace UE::MeshPartition
{
AMeshPartitionCluster::AMeshPartitionCluster()
{
	PrimaryActorTick.bCanEverTick = false;

	// Clusters are an editor-only authoring construct
	bIsEditorOnlyActor = true;

#if WITH_EDITOR
	// Shared settings come from the actor descriptor; only need to load the actor if editing settings/transform
	SetIsSpatiallyLoaded(true);
#endif // WITH_EDITOR

	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("SceneComponent"));
	RootComponent->SetMobility(EComponentMobility::Static);
}

AMeshPartitionCluster* AMeshPartitionCluster::Spawn(ULevel& InLevel, const FVector& InLocation, const FString& InLabel,
	const FName& InPriorityLayer, const double InSubPriority, AMeshPartition* InMeshPartition)
{
	UWorld* World = InLevel.GetWorld();
	if (World == nullptr)
	{
		return nullptr;
	}

	FActorSpawnParameters SpawnParams;
	SpawnParams.bCreateActorPackage = true;
	SpawnParams.OverrideLevel = &InLevel;

	AMeshPartitionCluster* Cluster = World->SpawnActor<AMeshPartitionCluster>(StaticClass(), FTransform(InLocation), SpawnParams);
	if (Cluster == nullptr)
	{
		return nullptr;
	}

	Cluster->Modify();
	Cluster->SetPriorityLayer(InPriorityLayer);
	Cluster->SetSubPriority(InSubPriority);
	FActorLabelUtilities::SetActorLabelUnique(Cluster, InLabel);
	if (InMeshPartition != nullptr)
	{
		Cluster->SetAffectedMeshPartition(InMeshPartition);
		Cluster->AttachToActor(InMeshPartition, FAttachmentTransformRules::KeepWorldTransform);
	}

	return Cluster;
}

AMeshPartition* AMeshPartitionCluster::GetAffectedMeshPartition() const
{
	return AffectedMeshPartition.Get();
}

void AMeshPartitionCluster::SetAffectedMeshPartition(AMeshPartition* InMeshPartition)
{
	AffectedMeshPartition = InMeshPartition;
}

TArray<FName> AMeshPartitionCluster::GetDefinitionPriorityLayers() const
{
	if (const AMeshPartition* MeshPartition = GetAffectedMeshPartition())
	{
		if (const UMeshPartitionDefinition* Definition = MeshPartition->GetMeshPartitionDefinition())
		{
			return TArray<FName>(Definition->GetModifierTypePriorities());
		}
	}
	return TArray<FName>();
}

#if WITH_EDITOR
void AMeshPartitionCluster::PostRegisterAllComponents()
{
	Super::PostRegisterAllComponents();

	if (!HasAnyFlags(EObjectFlags::RF_ClassDefaultObject | EObjectFlags::RF_ArchetypeObject))
	{
		if (FClusterRegistry* Registry = UMeshPartitionEditorSubsystem::GetClusterRegistry())
		{
			Registry->Add(*this);
		}
	}
}

void AMeshPartitionCluster::PostUnregisterAllComponents()
{
	if (FClusterRegistry* Registry = UMeshPartitionEditorSubsystem::GetClusterRegistry())
	{
		Registry->Remove(*this);
	}

	Super::PostUnregisterAllComponents();
}

TUniquePtr<FWorldPartitionActorDesc> AMeshPartitionCluster::CreateClassActorDesc() const
{
	return TUniquePtr<FWorldPartitionActorDesc>(new MeshPartition::FClusterActorDesc());
}

AActor* AMeshPartitionCluster::GetSceneOutlinerParent() const
{
	// Nest the cluster under its MeshPartition in the World Outliner.
	if (AMeshPartition* MeshPartition = GetAffectedMeshPartition())
	{
		return MeshPartition;
	}
	return Super::GetSceneOutlinerParent();
}

void AMeshPartitionCluster::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// Broadcast changes only for the shared settings that affect cluster members (e.g. that affect layer/order)
	static const TSet<FName> SharedSettingsProperties =
	{
		GET_MEMBER_NAME_CHECKED(AMeshPartitionCluster, PriorityLayer),
		GET_MEMBER_NAME_CHECKED(AMeshPartitionCluster, SubPriority),
		GET_MEMBER_NAME_CHECKED(AMeshPartitionCluster, AffectedMeshPartition)
	};

	// Skip interactive changes, as cluster updates can be relatively expensive (finding + invalidating all cluster members)
	const FName MemberPropertyName = PropertyChangedEvent.MemberProperty ? PropertyChangedEvent.MemberProperty->GetFName() : NAME_None;
	if (SharedSettingsProperties.Contains(MemberPropertyName)
		&& PropertyChangedEvent.ChangeType != EPropertyChangeType::Interactive
		&& !HasAnyFlags(EObjectFlags::RF_ClassDefaultObject | EObjectFlags::RF_ArchetypeObject))
	{
		FClusterRegistry::OnClusterResolutionChanged.Broadcast(*this);
	}
}

void AMeshPartitionCluster::Destroyed()
{
	Super::Destroyed();

	// Unregister before the below broadcast, so new un-clustered state of modifiers is picked up by editor views
	// (Without this, DestroyActor would still unregister the cluster automatically, but well after this broadcast)
	if (FClusterRegistry* Registry = UMeshPartitionEditorSubsystem::GetClusterRegistry())
	{
		Registry->Remove(*this);
	}

	FClusterRegistry::OnClusterResolutionChanged.Broadcast(*this);
}

void AMeshPartitionCluster::PostEditUndo()
{
	Super::PostEditUndo();

	FClusterRegistry::OnClusterResolutionChanged.Broadcast(*this);
}

#endif // WITH_EDITOR
} // namespace UE::MeshPartition

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Engine/CollisionProfile.h"
#include "Hash/Blake3.h"
#include "MeshPartitionCollisionGeneration.h"
#include "MeshPartitionTransformer.h"
#include "Tasks/Task.h"

#include "MeshPartitionCollisionTransformer.generated.h"

#define UE_API MESHPARTITIONEDITOR_API

namespace UE::DerivedData { class FRequestOwner; }

namespace UE::MeshPartition::CollisionTransformerPrivate
{
struct FBuildEntry;
}

namespace UE::MeshPartition
{

/**
 * Mesh Partition Transformer producing and attaching a collision component for each transformer unit present in the execution context.
 */
USTRUCT(MinimalAPI)
struct FCollisionTransformer : public MeshPartition::FTransformer
{
	GENERATED_BODY()

public:
	FCollisionTransformer() = default;

	UE_API virtual void Initialize(const MeshPartition::UMeshPartitionDefinition* InDefinition, const MeshPartition::FCommonBuildVariant& InVariant, MeshPartition::ETransformerMode InMode) override;

	UE_API virtual bool Execute(MeshPartition::FTransformerContext& InTransformerContext) const override;

	UE_API virtual void GatherDependencies(MeshPartition::IDependencyInterface& InDependencies) const override;

private:
	Collision::FMeshToCollisionSettings MakeCollisionSettings(const MeshPartition::FTransformerUnit& InTransformerUnit) const;

	/**
	 * Computes the entry's build key and either issues a non-blocking DDC get on InDDCRequestOwner or launches the
	 * build as a plain task. Never blocks. Must be called while a request barrier on InDDCRequestOwner is alive.
	 *
	 * @return A task that completes when the entry's collision data is ready to finalize, or an invalid task if the
	 *         entry was skipped.
	 */
	UE::Tasks::FTask StartCollisionDataBuild(const MeshPartition::FTransformerContext& InTransformerContext, UE::DerivedData::FRequestOwner& InDDCRequestOwner, const int32 InEntryIndex, TArray<CollisionTransformerPrivate::FBuildEntry>& InOutBuildEntries) const;

	void BuildCollisionData(const MeshPartition::FTransformerContext& InTransformerContext, const MeshPartition::FTransformerUnit& InTransformerUnit, const Collision::FMeshToCollisionSettings& InSettings, const FBlake3Hash& InBuildKey, const bool bInAllowDDCWrite, CollisionTransformerPrivate::FBuildEntry& InOutBuildEntry) const;

	void FinalizeCollisionData(const MeshPartition::FTransformerContext& InTransformerContext, TArray<CollisionTransformerPrivate::FBuildEntry>& InOutBuildEntries) const;

protected:
	UPROPERTY()
	TArray<MeshPartition::FPhysicalMaterialChannel> PhysicalMaterialChannels;

	UPROPERTY()
	TObjectPtr<UPhysicalMaterial> DefaultPhysicalMaterial;

	UPROPERTY(EditAnywhere, AdvancedDisplay, Category = "Simplification")
	MeshPartition::Collision::FCollisionSimplificationSettings CollisionSimplificationSettings;

	UPROPERTY(EditAnywhere, Category = "Collision")
	FCollisionProfileName CollisionProfile = UCollisionProfile::BlockAll_ProfileName;

	UPROPERTY(EditAnywhere, Category = "Collision|Navigation")
	bool bCanEverAffectNavigation = true;

	/** When set, navigation system will not be dirtied when the collision component is added or removed from the scene. */
	UPROPERTY(EditAnywhere, Category = "Collision|Navigation")
	bool bShouldSkipDirtyNavOnAddOrRemove = false;

	UPROPERTY(EditAnywhere, Category = "Collision")
	bool bFastCook = false; //todo(luc.eygasier): should be true for preview sections  Or we could pass the execution type in the context and the transformer adapts.

	UPROPERTY(EditAnywhere, Category = "Collision")
	bool bDisableActiveEdgePrecompute = false; //todo(luc.eygasier):  should be true for preview sections  Or we could pass the execution type in the context and the transformer adapts.
};

} // namespace UE::MeshPartition

#undef UE_API

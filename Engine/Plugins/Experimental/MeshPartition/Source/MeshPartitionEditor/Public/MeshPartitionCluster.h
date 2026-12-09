// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "GameFramework/Actor.h"
#include "MeshPartitionModifierComponent.h" // FPriorityLayerName
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPtr.h"
#include "WorldPartition/WorldPartitionActorDescType.h"

#include "MeshPartitionCluster.generated.h"

#define UE_API MESHPARTITIONEDITOR_API

class ULevel;

namespace UE::MeshPartition
{
class AMeshPartition;
class FClusterActorDesc;

/**
* Editor-only actor giving a group of clusterable modifiers a shared priority layer and sub-priority.
*
* Spatially loaded, instantiated on demand for transform and settings edits, and never cooked. 
* Its shared settings are mirrored into its World Partition actor descriptor (FClusterActorDesc) so they can be read without loading it.
*
* Membership and resolution live with the modifiers and the descriptor cache, not here.
*/
UCLASS(MinimalAPI, NotPlaceable)
class AMeshPartitionCluster : public AActor
{
	GENERATED_BODY()

public:
	UE_API AMeshPartitionCluster();

	/**
	* Spawns a cluster with the given shared settings in InLevel and its own actor package, attached to InMeshPartition.
	* The caller assigns its members.
	* @param InLevel The level its member modifiers live in; a cluster can only be authored into one level.
	* @param InLabel Editor label to give the cluster, made unique if it is taken.
	* @return The new cluster, or null if it could not be spawned.
	*/
	[[nodiscard]] static UE_API AMeshPartitionCluster* Spawn(ULevel& InLevel, const FVector& InLocation, const FString& InLabel,
		const FName& InPriorityLayer, const double InSubPriority, AMeshPartition* InMeshPartition);

	const FName& GetPriorityLayer() const { return PriorityLayer.GetName(); }
	void SetPriorityLayer(const FName& InPriorityLayer) { PriorityLayer = InPriorityLayer; }

	/** Sub-priority within the layer; higher is applied later. */
	double GetSubPriority() const { return SubPriority; }
	void SetSubPriority(const double InSubPriority) { SubPriority = InSubPriority; }

	/** @return The MeshPartition this cluster targets, or null if unset/unloaded. */
	UE_API AMeshPartition* GetAffectedMeshPartition() const;

	/** Sets the MeshPartition this cluster targets. */
	UE_API void SetAffectedMeshPartition(AMeshPartition* InMeshPartition);

	/** Priority layers declared in the targeted MeshPartition's definition. Options for the Priority Layer dropdown. */
	UFUNCTION()
	UE_API TArray<FName> GetDefinitionPriorityLayers() const;

#if WITH_EDITOR
	// AActor
	UE_API virtual TUniquePtr<FWorldPartitionActorDesc> CreateClassActorDesc() const override;
	UE_API virtual AActor* GetSceneOutlinerParent() const override;
	UE_API virtual void Destroyed() override;
	UE_API virtual void PostRegisterAllComponents() override;
	UE_API virtual void PostUnregisterAllComponents() override;

	// UObject
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
	UE_API virtual void PostEditUndo() override;
#endif // WITH_EDITOR

private:
	/** Shared priority layer for every modifier in this cluster. */
	UPROPERTY(EditAnywhere, Category = "Cluster", meta = (GetOptions = "GetDefinitionPriorityLayers"))
	FPriorityLayerName PriorityLayer;

	/** Shared sub-priority ordering within the priority layer (higher is applied later). */
	UPROPERTY(EditAnywhere, Category = "Cluster", meta = (DisplayName = "Sub-Priority"))
	double SubPriority = 0.0;

	/** MeshPartition affected by the modifiers in this cluster. */
	UPROPERTY(EditInstanceOnly, Category = "Cluster", meta = (DisplayName = "Affected Mesh Partition"))
	TSoftObjectPtr<AMeshPartition> AffectedMeshPartition;
};
} // namespace UE::MeshPartition

DEFINE_ACTORDESC_TYPE(UE::MeshPartition::AMeshPartitionCluster, UE::MeshPartition::FClusterActorDesc);

#undef UE_API

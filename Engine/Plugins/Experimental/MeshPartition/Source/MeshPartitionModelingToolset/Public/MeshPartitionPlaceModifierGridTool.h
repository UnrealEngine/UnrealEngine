// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "BaseTools/SingleSelectionMeshEditingTool.h"
#include "InteractiveToolBuilder.h"
#include "MeshPartitionModifierComponent.h"

#include "MeshPartitionPlaceModifierGridTool.generated.h"

#define UE_API MESHPARTITIONMODELINGTOOLSET_API

class UCombinedTransformGizmo;
class UDragAlignmentMechanic;

namespace UE::MeshPartition
{
class UPlaceModifierGridTool;
class AMeshPartition;
class UModifierComponent;

UCLASS(MinimalAPI)
class UPlaceModifierGridToolBuilder : public USingleSelectionMeshEditingToolBuilder
{
	GENERATED_BODY()

public:
	UE_API virtual USingleSelectionMeshEditingTool* CreateNewTool(const FToolBuilderState& SceneState) const override;
	UE_API virtual const FToolTargetTypeRequirements& GetTargetRequirements() const override;
};

// -------------------------------------------------------------------------------------------------------------------------

UCLASS(MinimalAPI)
class UPlaceModifierGridToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:

	/** Total world-space size of the modifier grid (X, Y, Z). Z is the total vertical extent split equally above and below. */
	UPROPERTY(EditAnywhere, Category = "Grid", meta = (DisplayName = "Grid Size", DisplayPriority = 1, ClampMin = 0))
	FVector GridSize = FVector(100000.0, 100000.0, 20000.0);

	/** Number of modifiers in X/Y. */
	UPROPERTY(EditAnywhere, Category = "Grid", meta = (DisplayName = "Grid Resolution", DisplayPriority = 2, ClampMin = 1, UIMax = 20))
	FInt32Point GridResolution = FInt32Point(3, 3);

	/** Auto-fill grid size and resolution to match the selected Mesh Partition's base section layout. */
	UFUNCTION(CallInEditor, Category = "Grid", meta = (DisplayName = "Match Mesh Partition Layout", DisplayPriority = 3, EditCondition = "bCanMatchLayout"))
	UE_API void MatchMeshPartitionLayout();

	/** When enabled, created modifiers are nested under a single parent actor in the outliner. Will be the cluster actor, if a cluster is created. */
	UPROPERTY(EditAnywhere, Category = "Grid", meta = (DisplayName = "Group Under Parent Actor", DisplayPriority = 4))
	bool bGroupUnderParentActor = true;

	/** When enabled, the created modifiers share one cluster, which holds the priority layer and sub-priority for the whole grid. */
	UPROPERTY(EditAnywhere, Category = "Grid", meta = (DisplayName = "Create As Cluster", DisplayPriority = 5))
	bool bCreateAsCluster = true;

	/** Priority layer to assign the new modifiers to. */
	UPROPERTY(EditAnywhere, Category = "Layer", meta = (DisplayName = "Priority Layer", GetOptions = "GetDefinitionPriorityLayers"))
	FPriorityLayerName PriorityLayer;

	/** Sub-priority within the priority layer (higher is applied later). */
	UPROPERTY(EditAnywhere, Category = "Layer", meta = (DisplayName = "Sub-Priority"))
	double SubPriority = 0.0;

	UFUNCTION()
	UE_API TArray<FName> GetDefinitionPriorityLayers() const;

	// Set by the tool so properties can access the MeshPartition for queries
	void SetTargetMeshPartition(AMeshPartition* const InMeshPartition) { TargetMeshPartition = InMeshPartition; }
	AMeshPartition* GetTargetMeshPartition() const { return TargetMeshPartition.Get(); }

	// Set by the tool so MatchMeshPartitionLayout can reset the gizmo
	TFunction<void(const FVector&)> OnMatchLayoutApplied;  // Reposition and reset rotation

	// When true, MatchMeshPartitionLayout silently returns on failure instead of showing a toast
	bool bSuppressMatchLayoutWarning = false;

private:
	bool EvaluateCanMatchLayout() const;

	UPROPERTY()
	bool bCanMatchLayout = false;

	TWeakObjectPtr<AMeshPartition> TargetMeshPartition;
};

// -------------------------------------------------------------------------------------------------------------------------

UCLASS(MinimalAPI)
class UPlaceModifierGridTool : public USingleSelectionMeshEditingTool
{
	GENERATED_BODY()

public:

	UE_API UPlaceModifierGridTool();

	UE_API virtual void Setup() override;
	UE_API virtual void Shutdown(EToolShutdownType InShutdownType) override;

	UE_API void Render(IToolsContextRenderAPI* RenderAPI) override;

	virtual bool HasCancel() const override { return true; }
	virtual bool HasAccept() const override { return true; }
	virtual bool CanAccept() const override { return TargetMeshPartition.IsValid(); }

protected:

	TWeakObjectPtr<AMeshPartition> TargetMeshPartition;

	UPROPERTY()
	TObjectPtr<UPlaceModifierGridToolProperties> Settings;

	UPROPERTY()
	TObjectPtr<UCombinedTransformGizmo> Gizmo;

	UPROPERTY()
	TObjectPtr<UDragAlignmentMechanic> DragAlignmentMechanic;

private:
	void RenderGrid(IToolsContextRenderAPI* RenderAPI) const;
};
} // namespace UE::MeshPartition

#undef UE_API

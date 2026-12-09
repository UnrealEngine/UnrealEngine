// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "BaseTools/SingleClickTool.h"
#include "InteractiveToolBuilder.h"
#include "BaseBehaviors/BehaviorTargetInterfaces.h" // IHoverBehaviorTarget, IMouseWheelBehaviorTarget
#include "UObject/SoftObjectPath.h"

#include "MeshPartitionSelectModifiersTool.generated.h"

#define UE_API MESHPARTITIONMODELINGTOOLSET_API

class IToolsContextRenderAPI;
class UMaterialInterface;
class UPrimitiveComponent;

namespace UE::MeshPartition
{
class AMeshPartition;
class FIsolationShading;
class UModifierComponent;

// -------------------------------------------------------------------------------------------------------------------------

/** Shape used to define the selection volume. All shapes are world-axis-aligned (no rotation). */
UENUM()
enum class EMeshPartitionSelectionShape : uint8
{
	Box = 0,
	Sphere = 1,
	Cylinder = 2,
	Point = 3,
};

// -------------------------------------------------------------------------------------------------------------------------

/** What a selection entry targets: one priority layer, one cluster, or one of the two pseudo-layers. */
UENUM()
enum class EModifierSelectionType : uint8
{
	/** Every modifier resolving to Layer, which includes the members of any cluster filed under it. */
	PriorityLayer = 0,
	/** Every modifier belonging to the cluster at ClusterPath. */
	Cluster = 1,
	/** The section base meshes, which belong to no layer of their own. */
	BaseProviders = 2,
	/** Modifiers resolving to no layer at all. */
	Unassigned = 3,
};

// -------------------------------------------------------------------------------------------------------------------------

/** What the selection tool selects, and the form that persists across tool activations. */
USTRUCT()
struct FModifierSelectionTarget
{
	GENERATED_BODY()

	/** Which of the fields below apply. */
	UPROPERTY()
	MeshPartition::EModifierSelectionType SelectionType = MeshPartition::EModifierSelectionType::PriorityLayer;

	/** The priority layer for PriorityLayer, or the cluster's own layer for Cluster. Unset otherwise. */
	UPROPERTY()
	FName Layer;

	/** The selected cluster, for Cluster only. Matched with FClusterRegistry::RefersToSameCluster, never by label. */
	UPROPERTY()
	FSoftObjectPath ClusterPath;
};

// -------------------------------------------------------------------------------------------------------------------------

/** One row of the selection picker: what it selects, how it reads, and how deeply it nests (0 = layer, 1 = cluster). */
struct FModifierSelectionEntry
{
	FModifierSelectionTarget Target;
	FText DisplayName;
	int32 Depth = 0;
};

/**
* @return Whether both targets select the same thing. Clusters compare by path rather than label, so relabeling one
*         doesn't lose a persisted selection.
*/
UE_API bool RefersToSameSelection(const FModifierSelectionTarget& InTarget, const FModifierSelectionTarget& InOtherTarget);

// -------------------------------------------------------------------------------------------------------------------------

/** Builder for USelectModifiersTool. */
UCLASS(MinimalAPI)
class USelectModifiersToolBuilder : public UInteractiveToolBuilder
{
	GENERATED_BODY()

public:
	UE_API virtual bool CanBuildTool(const FToolBuilderState& InSceneState) const override;
	UE_API virtual UInteractiveTool* BuildTool(const FToolBuilderState& InSceneState) const override;
};

// -------------------------------------------------------------------------------------------------------------------------

/** User-editable settings for the modifier selection tool. */
UCLASS(MinimalAPI)
class USelectModifiersToolProperties : public UInteractiveToolPropertySet
{
	GENERATED_BODY()

public:
	/**
	* The Mesh Partition actor whose modifier stack is queried. Prefilled with the last one picked here, else the one
	* active in the Mesh Partition outliner, else the first one found in the level.
	*/
	UPROPERTY(EditAnywhere, Category = Target, meta = (TransientToolProperty))
	TObjectPtr<MeshPartition::AMeshPartition> TargetMeshPartition = nullptr;

	/**
	* The last TargetMeshPartition picked in the details panel. Weak, so the property cache neither keeps its level alive
	* nor hands it back from an unloaded world; the cache itself is transient, so this lasts the editor session only.
	*/
	UPROPERTY()
	TWeakObjectPtr<MeshPartition::AMeshPartition> PickedMeshPartition;

	/** Which stack layer or cluster to select. Edited through FModifierSelectionTargetCustomization, which lists the
	    layers with their clusters nested beneath them. Ctrl + Mouse Wheel in the viewport steps to the next or previous entry. */
	UPROPERTY(EditAnywhere, Category = Target, meta = (DisplayName = "Layer or Cluster"))
	MeshPartition::FModifierSelectionTarget SelectionTarget;

	/** Shape of the selection volume. */
	UPROPERTY(EditAnywhere, Category = Selection)
	MeshPartition::EMeshPartitionSelectionShape SelectionShape = MeshPartition::EMeshPartitionSelectionShape::Box;

	/** Full world-space extents of the selection box (centered on the cursor). Shift + Mouse Wheel in the viewport resizes it uniformly. */
	UPROPERTY(EditAnywhere, Category = Selection, meta = (EditCondition = "SelectionShape == EMeshPartitionSelectionShape::Box", UIMin = "1.0", ClampMin = "1.0"))
	FVector BoxSize = FVector(2500.0, 2500.0, 2500.0);

	/** World-space radius of the selection sphere or cylinder (centered on the cursor). Shift + Mouse Wheel in the viewport resizes it uniformly. */
	UPROPERTY(EditAnywhere, Category = Selection, meta = (EditCondition = "SelectionShape == EMeshPartitionSelectionShape::Sphere || SelectionShape == EMeshPartitionSelectionShape::Cylinder", UIMin = "1.0", ClampMin = "1.0"))
	double Radius = 2500.0;

	/** Full world-space height of the selection cylinder (Z-axis aligned, centered on the cursor). Shift + Mouse Wheel in the viewport resizes it uniformly. */
	UPROPERTY(EditAnywhere, Category = Selection, meta = (EditCondition = "SelectionShape == EMeshPartitionSelectionShape::Cylinder", UIMin = "1.0", ClampMin = "1.0"))
	double CylinderHeight = 5000.0;

	/** @return Every row the picker offers for the target Mesh Partition, rebuilt on each call since clusters stream in and out. */
	UE_API TArray<FModifierSelectionEntry> GetSelectionEntries() const;
};

// -------------------------------------------------------------------------------------------------------------------------

/**
* Selection tool for Mesh Terrain Mode: a world-axis-aligned selection volume (box, sphere, cylinder or point) follows the mouse
* cursor and, on click, picks every modifier of the chosen stack layer or cluster whose bounds intersect it. A click
* replaces the pending selection, Shift + click adds to it, and Accept makes it the editor selection. The edit regions of
* the pending modifiers and of the hovered ones are tinted on the preview sections, in two colors.
*/
UCLASS(MinimalAPI)
class USelectModifiersTool : public USingleClickTool, public IHoverBehaviorTarget, public IMouseWheelBehaviorTarget
{
	GENERATED_BODY()

public:
	// Out of line: TUniquePtr<FIsolationShading> needs the complete type, which is private to this module.
	UE_API USelectModifiersTool();
	UE_API virtual ~USelectModifiersTool() override;

	UE_API virtual void SetWorld(UWorld* InWorld);

	/**
	* Identifier of the tool the host launches once the selection is accepted ("select-then-edit" flow). Empty (the
	* default) launches nothing. Shutdown clears it unless it selected something, so the host, which reads it after
	* Shutdown without knowing the shutdown type, launches nothing on Cancel.
	*/
	void SetNextToolIdentifier(const FString& InNextToolIdentifier) { NextToolIdentifier = InNextToolIdentifier; }
	const FString& GetNextToolIdentifier() const { return NextToolIdentifier; }

	// UInteractiveTool
	UE_API virtual void Setup() override;
	UE_API virtual void Shutdown(EToolShutdownType InShutdownType) override;
	UE_API virtual void OnTick(float InDeltaTime) override;
	UE_API virtual void Render(IToolsContextRenderAPI* InRenderAPI) override;
	UE_API virtual void OnPropertyModified(UObject* InPropertySet, FProperty* InProperty) override;
	virtual bool HasCancel() const override { return true; }
	virtual bool HasAccept() const override { return true; }
	UE_API virtual bool CanAccept() const override;

	// USingleClickTool / IClickBehaviorTarget
	UE_API virtual FInputRayHit IsHitByClick(const FInputDeviceRay& InClickPos) override;
	UE_API virtual void OnClicked(const FInputDeviceRay& InClickPos) override;

	// IHoverBehaviorTarget
	UE_API virtual FInputRayHit BeginHoverSequenceHitTest(const FInputDeviceRay& InPressPos) override;
	UE_API virtual void OnBeginHover(const FInputDeviceRay& InDevicePos) override;
	UE_API virtual bool OnUpdateHover(const FInputDeviceRay& InDevicePos) override;
	UE_API virtual void OnEndHover() override;

	// IMouseWheelBehaviorTarget — Shift + wheel uniformly resizes the selection shape, Ctrl + wheel steps through the
	// layer or cluster picker.
	UE_API virtual FInputRayHit ShouldRespondToMouseWheel(const FInputDeviceRay& InCurrentPos) override;
	UE_API virtual void OnMouseWheelScrollUp(const FInputDeviceRay& InCurrentPos) override;
	UE_API virtual void OnMouseWheelScrollDown(const FInputDeviceRay& InCurrentPos) override;
	UE_API virtual void OnUpdateModifierState(int InModifierID, bool bInIsOn) override;

protected:
	/** Uniformly scale the active selection shape's size by a fixed factor (grow when bInGrow, else shrink). */
	UE_API void ApplyUniformResize(bool bInGrow);

	/** Move SelectionTarget to the next picker row (previous when !bInForward), stopping at the first and last rows. */
	UE_API void StepSelectionTarget(bool bInForward);

	/** Raycast the cursor ray into the scene (with ground-plane fallback) and cache the resulting box center. */
	UE_API void UpdateBoxCenter(const FInputDeviceRay& InDevicePos);

	/** World-space AABB enclosing the current selection shape (the broad-phase query bounds). */
	UE_API FBox GetQueryBounds() const;

	/** Pick the modifiers in the current shape + selection target: they replace the pending selection, or join it when bInAdd. */
	UE_API void UpdatePendingSelection(bool bInAdd);

	/**
	* Make the pending selection the editor selection.
	* @return False, leaving the editor selection alone, when no pending modifier is still alive.
	*/
	UE_API bool CommitPendingSelection();

	/** Gray out everything but the target Mesh Partition's preview sections (everything while it has none); nothing without a target. */
	UE_API void UpdateIsolationShading();

	/** Tint on the preview sections the edit regions of the pending modifiers and of the ones a click would pick now. */
	UE_API void UpdateRegionHighlight();

	/** Pick the target AMeshPartition (see TargetMeshPartition) and seed Properties (target + selection entry). */
	UE_API void InitializeDefaultTarget();

	/**
	* Fall back to the default target when the target Mesh Partition doesn't offer the current one.
	* @return Whether SelectionTarget was changed.
	*/
	UE_API bool ResetSelectionTargetIfUnavailable();

private:
	UPROPERTY()
	TObjectPtr<USelectModifiersToolProperties> Properties = nullptr;

	UPROPERTY()
	TObjectPtr<UWorld> World = nullptr;

	/** Translucent material used to render the solid selection shape preview. Loaded once in Setup. */
	UPROPERTY()
	TObjectPtr<UMaterialInterface> SelectionMaterial = nullptr;

	FVector CurrentBoxCenter = FVector::ZeroVector;
	bool bHasValidPosition = false;

	// Updated by the wheel behavior right before each scroll; picks between stepping the picker and resizing.
	bool bCtrlKeyDown = false;

	// Updated by the hover behavior; a click with it held adds to the pending selection instead of replacing it.
	bool bShiftKeyDown = false;

	// Picked by the clicks so far, made the editor selection on Accept. All of the target Mesh Partition, and never mixing
	// base and non-base modifiers, which no edit tool opens together.
	TArray<TWeakObjectPtr<UModifierComponent>> PendingModifiers;

	// Non-empty in the mode-driven "select-then-edit" flow; see SetNextToolIdentifier.
	FString NextToolIdentifier;

	// Grays out everything but the target Mesh Partition's preview sections while the tool is active, and tints the
	// regions of the pending and hovered modifiers.
	TUniquePtr<FIsolationShading> IsolationShading;

	// Scratch for UpdateIsolationShading, empty outside it but kept allocated to avoid reallocating every tick.
	TArray<UPrimitiveComponent*> IsolatedComponents;
};

} // namespace UE::MeshPartition

#undef UE_API

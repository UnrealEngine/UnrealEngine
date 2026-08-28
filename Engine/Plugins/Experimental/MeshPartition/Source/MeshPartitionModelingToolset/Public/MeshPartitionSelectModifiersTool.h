// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BaseTools/SingleClickTool.h"
#include "InteractiveToolBuilder.h"
#include "BaseBehaviors/BehaviorTargetInterfaces.h" // IHoverBehaviorTarget, IMouseWheelBehaviorTarget

#include "MeshPartitionSelectModifiersTool.generated.h"

#define UE_API MESHPARTITIONMODELINGTOOLSET_API

class IToolsContextRenderAPI;
class UMaterialInterface;

namespace UE::MeshPartition
{
class AMeshPartition;

// -------------------------------------------------------------------------------------------------------------------------

/** Shape used to define the selection volume. All shapes are world-axis-aligned (no rotation). */
UENUM()
enum class EMeshPartitionSelectionShape : uint8
{
	Box = 0,
	Sphere = 1,
	Cylinder = 2,
};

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
	/** The Mesh Partition actor whose modifier stack is queried. Prefilled with the first one found in the level. */
	UPROPERTY(EditAnywhere, Category = Target, meta = (TransientToolProperty))
	TObjectPtr<MeshPartition::AMeshPartition> TargetMeshPartition = nullptr;

	/** Which layer of the stack (modifier priority type) to select. Options come from the target's definition, plus
	    "None" for modifiers with no layer assigned and BaseProviderLayerOption for the section base meshes. */
	UPROPERTY(EditAnywhere, Category = Target, meta = (GetOptions = "GetLayerOptions"))
	FName SelectionLayer;

	/** Shape of the selection volume. */
	UPROPERTY(EditAnywhere, Category = Selection)
	MeshPartition::EMeshPartitionSelectionShape SelectionShape = MeshPartition::EMeshPartitionSelectionShape::Box;

	/** Full world-space extents of the selection box (centered on the cursor). */
	UPROPERTY(EditAnywhere, Category = Selection, meta = (EditCondition = "SelectionShape == EMeshPartitionSelectionShape::Box", UIMin = "1.0", ClampMin = "1.0"))
	FVector BoxSize = FVector(2500.0, 2500.0, 2500.0);

	/** World-space radius of the selection sphere or cylinder (centered on the cursor). */
	UPROPERTY(EditAnywhere, Category = Selection, meta = (EditCondition = "SelectionShape == EMeshPartitionSelectionShape::Sphere || SelectionShape == EMeshPartitionSelectionShape::Cylinder", UIMin = "1.0", ClampMin = "1.0"))
	double Radius = 2500.0;

	/** Full world-space height of the selection cylinder (Z-axis aligned, centered on the cursor). */
	UPROPERTY(EditAnywhere, Category = Selection, meta = (EditCondition = "SelectionShape == EMeshPartitionSelectionShape::Cylinder", UIMin = "1.0", ClampMin = "1.0"))
	double CylinderHeight = 5000.0;

	/** Returns the layer names declared by the target Mesh Partition's definition, plus the "None" and BaseProviderLayerOption
	    pseudo-layers (drives the SelectionLayer dropdown). */
	UFUNCTION()
	UE_API TArray<FName> GetLayerOptions() const;
};

// -------------------------------------------------------------------------------------------------------------------------

/**
* Selection tool for Mesh Terrain Mode: draws a world-axis-aligned selection volume (box, sphere or cylinder) that
* follows the mouse cursor and, on click, selects every modifier of the chosen stack layer whose bounds intersect it.
*/
UCLASS(MinimalAPI)
class USelectModifiersTool : public USingleClickTool, public IHoverBehaviorTarget, public IMouseWheelBehaviorTarget
{
	GENERATED_BODY()

public:
	UE_API virtual void SetWorld(UWorld* InWorld);

	/**
	* Identifier of the tool the host launches once a selection is committed ("select-then-edit" flow). When set, this
	* tool is one-shot: it requests its own shutdown after selecting. Empty (the default) keeps it active for repeated
	* clicks and launches nothing.
	*/
	void SetNextToolIdentifier(const FString& InNextToolIdentifier) { NextToolIdentifier = InNextToolIdentifier; }
	const FString& GetNextToolIdentifier() const { return NextToolIdentifier; }

	// UInteractiveTool
	UE_API virtual void Setup() override;
	UE_API virtual void Shutdown(EToolShutdownType InShutdownType) override;
	UE_API virtual void Render(IToolsContextRenderAPI* InRenderAPI) override;
	virtual bool HasCancel() const override { return false; }
	virtual bool HasAccept() const override { return false; }
	virtual bool CanAccept() const override { return false; }

	// USingleClickTool / IClickBehaviorTarget
	UE_API virtual FInputRayHit IsHitByClick(const FInputDeviceRay& InClickPos) override;
	UE_API virtual void OnClicked(const FInputDeviceRay& InClickPos) override;

	// IHoverBehaviorTarget
	UE_API virtual FInputRayHit BeginHoverSequenceHitTest(const FInputDeviceRay& InPressPos) override;
	UE_API virtual void OnBeginHover(const FInputDeviceRay& InDevicePos) override;
	UE_API virtual bool OnUpdateHover(const FInputDeviceRay& InDevicePos) override;
	UE_API virtual void OnEndHover() override;

	// IMouseWheelBehaviorTarget — Shift + wheel uniformly resizes the selection shape.
	UE_API virtual FInputRayHit ShouldRespondToMouseWheel(const FInputDeviceRay& InCurrentPos) override;
	UE_API virtual void OnMouseWheelScrollUp(const FInputDeviceRay& InCurrentPos) override;
	UE_API virtual void OnMouseWheelScrollDown(const FInputDeviceRay& InCurrentPos) override;

protected:
	/** Uniformly scale the active selection shape's size by a fixed factor (grow when bInGrow, else shrink). */
	UE_API void ApplyUniformResize(bool bInGrow);

	/** Raycast the cursor ray into the scene (with ground-plane fallback) and cache the resulting box center. */
	UE_API void UpdateBoxCenter(const FInputDeviceRay& InDevicePos);

	/** World-space AABB enclosing the current selection shape (the broad-phase query bounds). */
	UE_API FBox GetQueryBounds() const;

	/** Perform the selection for the current shape + layer. */
	UE_API void SelectModifiersInShape();

	/** Pick the first AMeshPartition in the world and seed Properties (target + default layer). */
	UE_API void InitializeDefaultTarget();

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

	// Non-empty in the mode-driven "select-then-edit" flow; see SetNextToolIdentifier.
	FString NextToolIdentifier;
};

} // namespace UE::MeshPartition

#undef UE_API

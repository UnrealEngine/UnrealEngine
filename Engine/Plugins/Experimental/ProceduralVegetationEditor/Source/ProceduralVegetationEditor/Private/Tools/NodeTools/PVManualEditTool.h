// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "EditorUndoClient.h"
#include "InputCoreTypes.h"

#include "BaseBehaviors/BehaviorTargetInterfaces.h"

#include "Helpers/PVPlantTraversalHelper.h"

#include "Nodes/PVManualEditSettings.h"

#include "Tools/PVBaseInteractiveTool.h"
#include "Tools/Helpers/PVManualEditToolHelpers.h"
#include "Tools/Helpers/PVSkeletonPointsSelection.h"

#include "PVManualEditTool.generated.h"

class FPrimitiveDrawInterface;
class UCombinedTransformGizmo;
class UPVSkeletonVisualizerComponent;
class UTransformProxy;

UCLASS()
class UPVManualEditTool
	: public UPVBaseInteractiveTool,
	  public IClickBehaviorTarget,
	  public IHoverBehaviorTarget,
	  public IKeyInputBehaviorTarget,
	  public IMouseWheelBehaviorTarget,
	  public FSelfRegisteringEditorUndoClient
{
	GENERATED_BODY()

	PCG_DECLARE_SUPPORTED_NODES(
		UPVManualEditSettings
	)

public:
	UPVManualEditTool();

	// ~Begin UInteractiveTool Interface
	virtual void Setup() override;
	virtual void OnTick(float DeltaTime) override;
	virtual void Render(IToolsContextRenderAPI* RenderAPI) override;
	virtual void Shutdown(EToolShutdownType ShutdownType) override;
	// ~Begin UInteractiveTool Interface

	// ~Begin IClickBehaviorTarget Interface
	virtual FInputRayHit IsHitByClick(const FInputDeviceRay& ClickPos) override;
	virtual void OnClicked(const FInputDeviceRay& ClickPos) override;
	// ~End IClickBehaviorTarget Interface

	// ~Begin IHoverBehaviorTarget Interface
	virtual FInputRayHit BeginHoverSequenceHitTest(const FInputDeviceRay& PressPos) override;
	virtual void OnBeginHover(const FInputDeviceRay& DevicePos) override;
	virtual bool OnUpdateHover(const FInputDeviceRay& DevicePos) override;
	virtual void OnEndHover() override;
	// ~End IHoverBehaviorTarget Interface

	// ~Begin IKeyInputBehaviorTarget Interface
	virtual void OnKeyPressed(const FKey& KeyID) override;
	// ~End IKeyInputBehaviorTarget Interface

	// ~Begin IMouseWheelBehaviorTarget Interface
	virtual FInputRayHit ShouldRespondToMouseWheel(const FInputDeviceRay& CurrentPos) override;
	virtual void OnMouseWheelScrollUp(const FInputDeviceRay& CurrentPos) override;
	virtual void OnMouseWheelScrollDown(const FInputDeviceRay& CurrentPos) override;
	// ~End IMouseWheelBehaviorTarget Interface

	// ~Begin FEditorUndoClient Interface
	virtual bool MatchesContext(
		const FTransactionContext& InContext,
		const TArray<TPair<UObject*, FTransactionObjectEvent>>& TransactionObjectContexts
	) const override;
	virtual void PostUndo(bool bSuccess) override;
	// ~End FEditorUndoClient Interface

protected:
	// ~Begin UPCGAssetEditorInteractiveTool Interface
	virtual void OnNodeSettingsChanged(UPCGSettings* InNodeSettings, EPCGChangeType InChangeType) override;
	// ~End UPCGAssetEditorInteractiveTool Interface

	// ~Begin UPVBaseInteractiveTool Interface
	virtual void OnNodeExecuted() override;
	// ~End UPVBaseInteractiveTool Interface

private:
	void InitializeTool();
	bool IsToolInitialized() const;

	void OnGizmoTransformBegin(UTransformProxy* TransformProxy);
	void OnGizmoTransformChanged(UTransformProxy* TransformProxy, FTransform Transform);
	void OnGizmoTransformEnd(UTransformProxy* TransformProxy);

	/**
	 * True while a gizmo edit is still in flight, either mid-drag or with its transaction still open. Writing to the
	 * node settings in that window discards the edit being made.
	 */
	bool HasPendingTransform() const;

	/** Switch the active transform and re-extend the selection, since Rotate constrains the grow mode. */
	void SetTransformEditMode(ETransformEditMode InTransformEditMode);

	/** Grow or shrink the selection by one wheel notch, stepping whichever size property the active mode reads. */
	void StepSelectionSize(bool bGrow);

	/** Show only the sub-gizmo matching the active transform. Applied by the gizmo on its next tick. */
	void ApplyTransformEditMode();

	/**
	 * Selection params as the active transform needs them. Rotate forces growth toward the tips: the gizmo rotates
	 * a point's descendants about it, so an ascendant selection would swing the plant around the picked point.
	 */
	FPVSkeletonSelectionParams GetEffectiveSelectionParams() const;

	/** Bud number a selection entry writes its edits to, or INDEX_NONE for a branch root point already covered by its parent. */
	int32 GetEditableBudNumber(const FSkeletonPointsSelection::FSelectedPoint& SelectedPoint) const;

	// --- Render passes ---
	void RenderSelectionHighlights(FPrimitiveDrawInterface* PDI, const UPVManualEditSettings* ManualEditSettings);
	void RenderHoverHighlight(FPrimitiveDrawInterface* PDI);
	void RenderInfluenceRadius(FPrimitiveDrawInterface* PDI, const float Radius);

	// --- OnClicked mode dispatch ---
	void ApplySelectionAtClick(int32 HitBranchIndex, int32 HitBranchPointIndex);
	void ApplyBranchRemovalAtClick(int32 HitBranchIndex, int32 HitBranchPointIndex);

	/**
	 * Resolve which points a rotate drag moves and how strongly, ramping up across the selected band and carrying the
	 * band's outermost strength through everything past it so branches never tear. Neither the skeleton's topology nor
	 * the selection can change mid-drag, so this runs once and Apply just replays it.
	 */
	void BuildSoftRotationPoints();

	/** Rotate the points resolved by BuildSoftRotationPoints about the anchor. */
	void ApplySoftRotation(const FQuat4f& TotalRotation, TArray<FVector3f>& Offsets) const;

	/** Compute the world-space position and per-point scale for (BranchIndex, BranchPointIndex). Mirrors RebuildPreviewMesh's lookup. */
	bool GetPointWorldPositionAndScale(
		int32 BranchIndex,
		int32 BranchPointIndex,
		FVector& OutPosition,
		float& OutScale
	);

protected:
	UPROPERTY(Transient)
	TObjectPtr<UTransformProxy> TransformProxy = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<UCombinedTransformGizmo> CombinedGizmo = nullptr;
	
	UPROPERTY(Transient)
	TObjectPtr<UPVSkeletonVisualizerComponent> PreviewComponent = nullptr;

	TUniquePtr<FSkeletonPointsSelection> Selection;

	PV::Tools::FManualEditAttributes Attributes;

private:
	/**
	 * Gizmo scale and affected scale edits captured when a drag begins. Scale is re-derived from these every update
	 * instead of accumulated, because the scale handles are free to run through zero into negative values. Kept per
	 * axis so a drag on any one of them can be told apart from the two that did not move.
	 */
	FVector GizmoScaleAtDragStart = FVector::OneVector;
	TMap<int32, float> RelativeScalesAtDragStart;

	/** One point moved by a rotate drag, with everything needed to place it resolved up front. */
	struct FSoftRotationPoint
	{
		int32 BudNumber = INDEX_NONE;
		FVector3f StartPosition = FVector3f::ZeroVector;
		float Strength = 0.0f;
	};

	/**
	 * Rotation state captured when a drag begins. Offsets are re-derived from these every update instead of
	 * accumulated, so a bend neither drifts over a long drag nor depends on the path the gizmo took to get there.
	 */
	TArray<FSoftRotationPoint> SoftRotationPoints;
	TArray<FVector3f> OffsetsAtDragStart;
	FQuat4f RotationAtDragStart = FQuat4f::Identity;
	FVector3f PivotAtDragStart = FVector3f::ZeroVector;

	PV::PlantTraversalHelper::FBranchNumberToIndexTable BranchNumberToIndex;

	/** Last hovered (BranchIndex, BranchPointIndex) and whether the hit was a sphere or a cylinder triangle. */
	int32 HoveredBranchIndex = INDEX_NONE;
	int32 HoveredBranchPointIndex = INDEX_NONE;
	PV::Tools::ESkeletonHoverType HoveredType = PV::Tools::ESkeletonHoverType::None;

	bool bIsTransforming = false;

	/**
	 * Switching gizmo mode only toggles sub-gizmo visibility, which redraws the viewport but leaves its hit proxy map
	 * stale. Spans two frames because the gizmo applies the mode on its own tick, after this one.
	 */
	int32 PendingHitProxyInvalidations = 0;
};

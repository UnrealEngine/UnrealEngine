// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

// InteractiveToolsFramework
#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "InputState.h"
#include "InteractionMechanic.h"

// Core
#include "Containers/Array.h"
#include "Delegates/IDelegateInstance.h"
#include "Math/Ray.h"
#include "Math/Vector.h"

// CoreUObject
#include "UObject/ObjectPtr.h"

// MetaHumanCoreTechLib
#include "MetaHumanCharacterIdentity.h"

#include "MetaHumanSkeletalMeshEditManipulatorMechanic.generated.h"

class AInternalToolFrameworkActor;
class UMetaHumanSkeletalMeshEditTool;
class UStaticMeshComponent;
struct FHitResult;

/** Which face manipulator set a UMetaHumanSkeletalMeshEditManipulatorMechanic renders and drags. */
UENUM()
enum class EMetaHumanSkeletalMeshEditManipulatorMode : uint8
{
	/** Landmark handles, read from UMetaHumanSkeletalMeshEditTool::GetFaceLandmarks(). */
	Sculpt,
	/** Gizmo handles, read from UMetaHumanSkeletalMeshEditTool::GetFaceGizmos(). */
	Move,
};

/**
 * Renders a draggable handle per face manipulator and forwards drags into a host-owned
 * UMetaHumanSkeletalMeshEditTool: the mechanic owns the handle visuals and input, the model owns the editable
 * identity state. Registers its own click-drag and hover behaviors on the parent tool and is their target.
 * The mechanic stores no reference of its own: GetEditTool() reaches the model through GetParentTool() on each
 * access, so the shell tool's pointer (resolved once, in its Setup) is the only stored copy.
 */
UCLASS()
class UMetaHumanSkeletalMeshEditManipulatorMechanic
	: public UInteractionMechanic
	, public IClickDragBehaviorTarget
	, public IHoverBehaviorTarget
{
	GENERATED_BODY()

public:
	//~Begin UInteractionMechanic interface
	virtual void Setup(UInteractiveTool* InParentTool) override;
	virtual void Shutdown() override;
	virtual void Tick(float DeltaTime) override;
	//~End UInteractionMechanic interface

	/**
	 * Sets the active manipulator mode, builds the handles for it, and starts tracking the model's live preview.
	 * The mode selects the handle position source, mesh, and default scale. The model itself is not passed in —
	 * see GetEditTool(). Call exactly once, from the parent tool's Setup: this asserts that it has not already
	 * subscribed, so a second call trips a check() even with no drag in progress. Switching mode later would also
	 * destroy the handles mid-drag and leak the model interaction opened on press.
	 */
	void SetManipulatorMode(EMetaHumanSkeletalMeshEditManipulatorMode InMode);

	/**
	 * Multiplier applied on top of the mode's base handle scale (driven by the tool's Size property). This is the only
	 * external entry point for handle size: the resulting scale is a uniform WORLD scale, so handles are NOT
	 * screen-constant and their apparent size changes with camera distance.
	 */
	void SetSizeMultiplier(float InSizeMultiplier);

	/** Sensitivity applied to the forwarded drag delta (driven by the tool's Speed property). */
	void SetSpeed(float InSpeed);

	/** Whether to hide the non-dragged handles for the duration of a drag (driven by the tool's HideWhileDragging property). */
	void SetHideWhileDragging(bool bInHideWhileDragging);

	/** Whether edits mirror across the face symmetry plane. Forwarded per model call, so it may change mid-session. */
	void SetSymmetric(bool bInSymmetric);

	//~Begin IClickDragBehaviorTarget interface
	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& InPressPos) override;
	virtual void OnClickPress(const FInputDeviceRay& InPressPos) override;
	virtual void OnClickDrag(const FInputDeviceRay& InDragPos) override;
	virtual void OnClickRelease(const FInputDeviceRay& InReleasePos) override;
	virtual void OnTerminateDragSequence() override;
	//~End IClickDragBehaviorTarget interface

	//~Begin IHoverBehaviorTarget interface
	virtual FInputRayHit BeginHoverSequenceHitTest(const FInputDeviceRay& InPressPos) override;
	virtual void OnBeginHover(const FInputDeviceRay& InDevicePos) override;
	virtual bool OnUpdateHover(const FInputDeviceRay& InDevicePos) override;
	virtual void OnEndHover() override;
	//~End IHoverBehaviorTarget interface

private:
	/**
	 * Stores the given uniform world scale and pushes it onto every existing handle. Private so SetSizeMultiplier stays
	 * the single scale authority and the ManipulatorScale == BaseManipulatorScale * SizeMultiplier invariant holds.
	 */
	void SetManipulatorScale(float InScale);

	/**
	 * Applies the drag delta accumulated since the last frame (called from Tick and on release), then clears it.
	 * A still-sub-threshold delta is left in place to keep accumulating rather than being applied and discarded.
	 */
	void ApplyPendingDrag();

	/**
	 * Warps the OS cursor onto the screen projection of the given world position, so the cursor stays anchored to a
	 * handle after a drag (called once on release, never per drag tick — that would create an input feedback loop).
	 * No-ops if there is no focused viewport, or if the position is behind the camera / projects outside the viewport.
	 */
	void WarpCursorToWorldPosition(const FVector& InWorldPosition) const;

	/** Hides every handle except the one being dragged (bInHidden), or restores per-handle visibility (!bInHidden). */
	void SetManipulatorsHiddenForDrag(bool bInHidden);

	/** (Re)creates one static-mesh handle per manipulator from the model's current positions. */
	void CreateManipulators();

	/** Repositions the existing handles to the model's current manipulator positions (rebuilds if the count changed). */
	void UpdateManipulatorPositions();

	/** Destroys the handles and their container actor. */
	void DestroyManipulators();

	/** Ray-tests the visible handles; returns the index of the nearest hit (INDEX_NONE if none) and fills OutHit. */
	int32 FindManipulatorUnderRay(const FRay& InWorldRay, FHitResult& OutHit) const;

	/** The model's handle positions for the active mode (landmarks for Sculpt, gizmos for Move). */
	TArray<FVector3f> GetActiveManipulatorPositions() const;

	/**
	 * The host-owned edit model the handles visualize and the drags mutate, resolved from the parent tool (a
	 * UMetaHumanSkeletalMeshEditInteractiveTool) rather than cached on the mechanic. Null before the parent tool's
	 * Setup has run, if the parent is not that concrete type, or if the host has not published a model.
	 */
	UMetaHumanSkeletalMeshEditTool* GetEditTool() const;

	/** Which manipulator set this mechanic renders and drags (selects positions, mesh, and default scale). */
	EMetaHumanSkeletalMeshEditManipulatorMode ManipulatorMode = EMetaHumanSkeletalMeshEditManipulatorMode::Sculpt;

	/** Transient, non-selectable container actor that owns the handle components in the preview world. */
	UPROPERTY()
	TObjectPtr<AInternalToolFrameworkActor> ManipulatorsActor;

	/** One static-mesh handle per manipulator, parented to ManipulatorsActor. */
	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> ManipulatorComponents;

	/** Subscription to the model's OnFaceStateChanged, keeping handle positions in sync with the live preview. */
	FDelegateHandle OnFaceStateChangedHandle;

	/** Uniform world scale applied to each handle mesh. */
	float ManipulatorScale = 0.0017f;

	/** The mode's base handle scale (sculpt vs move), set in SetManipulatorMode; ManipulatorScale = this * SizeMultiplier. */
	float BaseManipulatorScale = 0.0017f;

	/** Multiplier on top of BaseManipulatorScale, driven by the tool's Size property (default matches Size = 1.0). */
	float SizeMultiplier = 1.0f;

	/** Sensitivity applied to the forwarded drag delta, driven by the tool's Speed property (default matches Speed = 0.2). */
	float DragSpeed = 0.2f;

	/**
	 * Whether non-dragged handles are hidden during a drag, driven by the tool's HideWhileDragging property. Read
	 * at press to decide whether to hide, but release/terminate restore unconditionally regardless of its value at
	 * that point - see OnClickRelease - since it is live-bound to the details panel and may change mid-drag.
	 */
	bool bHideWhileDragging = true;

	/** Whether edits mirror across the face symmetry plane; forwarded to each model op. */
	bool bSymmetric = false;

	/** Index of the handle currently under the cursor, or INDEX_NONE. */
	int32 HoveredManipulator = INDEX_NONE;

	/** Index of the handle currently being dragged, or INDEX_NONE. */
	int32 DraggingManipulator = INDEX_NONE;

	/** Camera-facing plane (origin + normal) through the grabbed handle; the drag ray is intersected against it. */
	FVector DragPlaneOrigin = FVector::ZeroVector;
	FVector DragPlaneNormal = FVector::ZeroVector;

	/** Last solved world point on the drag plane; successive points yield the incremental translation delta. */
	FVector LastDragPoint = FVector::ZeroVector;

	/** World-space drag delta accumulated from OS mouse-move events since the last frame; applied once per Tick. */
	FVector PendingDragDelta = FVector::ZeroVector;

	/**
	 * Face state frozen at press, and the total scaled delta since. Each frame re-derives the edit from this
	 * snapshot plus the running total; re-deriving from the live (already-edited) state instead makes the handle
	 * drift and pin, because the solve compounds on its own previous output every frame.
	 */
	TSharedPtr<const FMetaHumanCharacterIdentity::FState> DragStartFaceState;
	FVector3f TotalDragDelta = FVector3f::ZeroVector;

	/** Move only: grabbed gizmo's press-time position and position bounds, both read from DragStartFaceState. */
	FVector3f DragStartGizmoPosition = FVector3f::ZeroVector;
	FVector3f DragGizmoMinBounds = FVector3f::ZeroVector;
	FVector3f DragGizmoMaxBounds = FVector3f::ZeroVector;
};
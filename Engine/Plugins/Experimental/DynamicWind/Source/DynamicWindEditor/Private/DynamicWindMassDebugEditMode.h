// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AnimationEditMode.h"
#include "Containers/Array.h"
#include "CoreMinimal.h"
#include "Math/Transform.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"

class FPrimitiveDrawInterface;
class FSceneView;
class UDynamicWindSkeletalData;
class USkeletalMesh;

/** Which set of baked per-bone physics fields the viewer reads and draws. */
enum class EDynamicWindMassViewerField : uint8
{
	/** Per-bone (self) mass / drag area / centroids. */
	Self,

	/** Aggregated subtree fields: this bone plus all its descendants. The runtime resolves drag, CoP
	 *  and inertia from these, for branch bones as well as trunk. */
	Subtree
};

/**
 * Shared, mutable view state owned by the viewer tab panel and read by the edit mode each frame.
 * Held by TSharedPtr so the Slate panel and the viewport edit mode observe the same toggles
 * without either owning the other.
 */
struct FDynamicWindMassViewerState
{
	/** Field set to visualize. */
	EDynamicWindMassViewerField Field = EDynamicWindMassViewerField::Self;

	/** Draw the center-of-mass gizmo. */
	bool bShowCenterOfMass = true;

	/** Draw the center-of-pressure gizmo. */
	bool bShowCenterOfPressure = true;

	/** Draw the inertia gizmo: a sphere at the center of mass whose radius is the radius of gyration,
	 *  sqrt(I/m). That is a true length, so it is drawn at world scale and reads directly as the
	 *  effective lever arm the inertia implies. */
	bool bShowInertia = false;

	/** Draw a disc at the center of pressure whose AREA equals the bone's drag area, so its radius is
	 *  sqrt(A/pi). Drawn at world scale, facing along the bone axis. */
	bool bShowDragAreaDisc = false;

	/** Draw the bone's measured cross-section as a ring in its own section plane, at true geometric
	 *  scale so it can be compared against the mesh silhouette. */
	bool bShowSectionRing = false;

	/** Draw gizmos for every bone, not just the selected one. Non-selected bones are dimmed only while
	 *  a bone is selected; with no selection every bone draws at full strength. */
	bool bShowAllBones = true;

	/** Multiplier on the mapped gizmo radius (magnitude -> cm). Applies only to the mass and
	 *  center-of-pressure spheres; the inertia, drag-area and section-ring gizmos are true scale. */
	float SphereScale = 5.0f;
};

class FDynamicWindMassDebugEditMode : public FAnimationEditMode
{
public:
	static const FEditorModeID ModeId;

	FDynamicWindMassDebugEditMode() = default;

	void SetViewerState(const TSharedPtr<FDynamicWindMassViewerState>& InState) { ViewerState = InState; }
	bool IsViewerState(const TSharedPtr<FDynamicWindMassViewerState>& InState) const { return ViewerState.HasSameObject(InState.Get()); }

	// FEdMode interface
	virtual bool IsCompatibleWith(FEditorModeID OtherModeID) const override { return true; }
	virtual void Render(const FSceneView* View, FViewport* Viewport, FPrimitiveDrawInterface* PDI) override;
	virtual void DrawHUD(FEditorViewportClient* ViewportClient, FViewport* Viewport, const FSceneView* View, FCanvas* Canvas) override;
	virtual bool GetCameraTarget(FSphere& OutTarget) const override;
	virtual bool HandleClick(FEditorViewportClient* InViewportClient, HHitProxy* HitProxy, const FViewportClick& Click) override;
	virtual class IPersonaPreviewScene& GetAnimPreviewScene() const override;

private:
	const UDynamicWindSkeletalData* ResolveSkeletalData(USkeletalMesh*& OutMesh) const;

	void EnsureRefPose(USkeletalMesh* Mesh) const;

	FVector ComputeGizmoWorldPosition(int32 BoneIndex, const FTransform& LiveBoneWorld, const FVector& BindPoseComponentSpaceOffset) const;

	TWeakPtr<FDynamicWindMassViewerState> ViewerState;

	mutable TArray<FTransform> CachedRefPoseComponentSpace;
};

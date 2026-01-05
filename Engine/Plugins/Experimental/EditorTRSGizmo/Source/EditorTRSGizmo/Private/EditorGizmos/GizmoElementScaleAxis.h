// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "BaseGizmos/GizmoElementGroup.h"
#include "EditorGizmoElementInterfaces.h"
#include "EditorGizmos/GizmoElementScale.h"
#include "FrameTypes.h"

#include "GizmoElementScaleAxis.generated.h"

class IToolkitHost;
class UGizmoElementValueWidget;
class UGizmoElementRoundedRectangle;
class UGizmoElementArc;
class UGizmoElementArrow;
class UGizmoElementArrowHead;
class UGizmoElementBox;
class UGizmoElementCircle;
class UGizmoElementCylinder;
class UGizmoElementDashedLine;
class UGizmoElementLineStrip;
class UGizmoElementRectangle;
class UGizmoElementSphere;
class UGizmoElementText;
class UGizmoElementTorus;
class UGizmoViewContext;

/**
 * Combines the various visual elements of a Scale Axis gizmo, include the main ring and delta arc.
 */
UCLASS(Transient, MinimalAPI)
class UGizmoElementScaleAxis
	: public UGizmoElementGroupBase
	, public UE::Editor::InteractiveToolsFramework::IPlaneProvider
{
	GENERATED_BODY()

	friend class UGizmoElementScaleGroup;

public:
	/** Shared between both Start and Update calls. */
	struct FDeltaParameters
	{
		FTransform Transform = FTransform::Identity;
		FVector2D TransformLocation2D = FVector2D::ZeroVector; // The transforms' location in 2D screen-space
		EToolContextCoordinateSystem CoordinateSystem = EToolContextCoordinateSystem::World;
		FVector AxisDirection = FVector::ZeroVector;
		FVector PlaneNormal = FVector::UpVector;
		FVector PlaneIntersectionPoint = FVector::ZeroVector;
		double Scale = 1.0;
		bool bIsCursorInViewport = true; // Whether the cursor is currently within the viewport (determines some visibility)
		bool bIsIndirectInteraction = false;
		bool bIsTrustworthy = true;
		EAxisList::Type AxisList = EAxisList::None;
	};

public:
	UGizmoElementScaleAxis();

	//~ Begin UGizmoElementBase
	virtual void Render(IToolsContextRenderAPI* RenderAPI, const FRenderTraversalState& RenderState) override;
	virtual void DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI, const FRenderTraversalState& RenderState) override;
	//~ End UGizmoElementBase

	/** Renders various debug visualizations, if enabled. */
	void DrawDebug(IToolsContextRenderAPI* RenderAPI, const FGizmoDebugSettings& InSettings);

	/** Sets the Gizmo view context, needed for screen space interactions */
	void SetGizmoViewContext(UGizmoViewContext* InGizmoViewContext);

	/** Sets the host to add/remove a widget to.
	* Currently, this is a Toolkit host, but it could be abstracted to an ISlateWidgetHost (see IEditorViewportClientProxy). */
	void SetWidgetHost(IToolkitHost* const InWidgetHost);

	const FGizmoElementScaleAxisStyle& GetStyle() const;

	/** Sets and applies the given Style. */
	void SetStyle(const FGizmoElementScaleAxisStyle& InStyle);

	const FGizmoElementScaleInteraction& GetInteraction() const;

	/** Sets and applies the given Interaction options. */
	void SetInteraction(const FGizmoElementScaleInteraction& InInteraction);

	//~ Begin IPlaneProvider
	virtual UE::Geometry::FFrame3d MakePlane(const FTransform& InTransform, const UGizmoViewContext* InViewContext, const EToolContextCoordinateSystem InCoordinateSystem, const EAxisList::Type InAxisList) const override;
	//~ End IPlaneProvider

	void Setup(
		const uint32 InPartId,
		const EAxisList::Type InAxis,
		const FGizmoElementScaleAxisStyle& InStyle);

	void UpdateElements();

	/** Begin delta operation with start transform and angle (as radians). */
    void BeginDelta(const FDeltaParameters& InParameters);

    /** Update with the current transform and angle (as radians). */
    void UpdateDelta(const FDeltaParameters& InParameters);

    void EndDelta();

private:
	/** Style contains various uniform and varying properties that affect the appearance of this gizmo element. */
	UPROPERTY()
	FGizmoElementScaleAxisStyle Style;

	UPROPERTY()
	FGizmoElementScaleInteraction Interaction;

	/** Scale Axis Body. */
	UPROPERTY()
	TObjectPtr<UGizmoElementCylinder> ArrowBodyElement;

	/** Scale Axis Head. */
	UPROPERTY()
	TObjectPtr<UGizmoElementArrowHead> ArrowHeadElement;

	/** Dashed Line. */
	UPROPERTY()
	TObjectPtr<UGizmoElementCylinder> DeltaLineElement;

	UPROPERTY()
	TObjectPtr<UGizmoElementValueWidget> DeltaWidgetElement;

private:
	void ApplyStyle();
	void ApplyInteraction();

	FVector GetHeadCenter(const float InPixelToWorldScale = 1.0f) const;
	float GetAxisLength() const;

	/** Get the axis length with offset-from-center. */
	float GetTotalAxisLength() const;

	float GetDeltaAxisLength(const FTransform& InTransform) const;

	FVector GetSignedDeltaDirection() const;

	// Update render state for delta elements during render traversal, using the start transform rather than the current
	// @return view dependent visibility, true if this element is visible in the current view.
	bool UpdateDeltaRenderState(IToolsContextRenderAPI* RenderAPI, const FVector& InLocalOrigin, FRenderTraversalState& InOutRenderState);

private:
	/** Flag indicating element validity - generally true after Setup is called. */
	std::atomic_bool bIsValid = false;
	
	/** Gizmo view context, needed for screen space interactions */
	UPROPERTY(Setter)
	TObjectPtr<UGizmoViewContext> GizmoViewContext;

	EAxisList::Type Axis = EAxisList::None;

	FVector NormalDirection = FVector::ForwardVector;
	FVector UpDirection = FVector::UpVector;
	FVector SideDirection = FVector::RightVector;

	FNumberFormattingOptions TextNumberFormattingOptions;

	struct FState
	{
		FTransform Transform = FTransform::Identity;
		FVector2D TransformLocation2D = FVector2D::ZeroVector; // The transforms' location in 2D screen-space
		double DeltaRadius = 0.0; // Unsigned (always positive)
		int8 DeltaSign = 1; // Relative to the start of the operation/arrow head
		int8 AxisSign = 1; // Relative to the actual object origin
		bool bIsSingleAxis = false;
		FVector PlaneIntersectionPoint = FVector::ZeroVector;

		void Initialize(const FDeltaParameters& InParameters);
		void Update(const FDeltaParameters& InParameters);
		void Reset();
	};

	FState StartState;
	FState CurrentState;

	bool bIsShowingDelta = false;

	struct FGizmoDebugData
	{
		/** Determines whether certain data is displayed, ie. drag operation deltas. */
		bool bIsEditing = false;

		FTransform TransformStart;
		FTransform TransformCurrent;

		FTransform InteractionStart;
		FTransform InteractionCurrent;
		FVector InteractionPlaneNormal;

		/** Can indicate a 2D drag direction, etc. */
		FVector2D InteractionScreenDirection;

		/** Debug attributes to display the pull direction */
		bool bDebugTranslate = false;
		FVector DebugDirection = FVector::ZeroVector;
		FVector DebugClosest = FVector::ZeroVector;
		FVector DebugNormalRemoved = FVector::ZeroVector;
		FVector DebugNormalSkip = FVector::ZeroVector;
		double InteractionAngleStart;
		double InteractionAngleCurrent;
		double InteractionRadius;
	} DebugData;
};

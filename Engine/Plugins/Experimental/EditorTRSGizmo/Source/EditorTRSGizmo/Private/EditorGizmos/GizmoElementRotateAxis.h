// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseGizmos/GizmoElementGroup.h"
#include "EditorGizmoElementInterfaces.h"
#include "EditorGizmos/EditorGizmoElementShared.h"
#include "EditorGizmos/GizmoElementRotate.h"
#include "FrameTypes.h"

#include "GizmoElementRotateAxis.generated.h"

class IToolkitHost;
class SGizmoCursor;
class UGizmoElementRoundedRectangle;
class UGizmoElementDashedLine;
class UGizmoElementRectangle;
class UGizmoElementBox;
class UGizmoElementCylinder;
class UGizmoElementLineStrip;
class UGizmoElementCircle;
class UGizmoElementSphere;
class UGizmoElementArc;
class UGizmoElementValueWidget;
class UGizmoElementTorus;
class UGizmoViewContext;

/**
 * Combines the various visual elements of a Rotation Axis gizmo, include the main ring and delta arc.
 */
UCLASS(Transient, MinimalAPI)
class UGizmoElementRotateAxis
	: public UGizmoElementGroupBase
	, public UE::Editor::InteractiveToolsFramework::IPlaneProvider
{
	GENERATED_BODY()

public:
	/** Shared between both Start and Update calls. */
	struct FDeltaParameters
	{
		FTransform Transform = FTransform::Identity;
		EToolContextCoordinateSystem CoordinateSystem = EToolContextCoordinateSystem::World;
		FRotationContext RotationContext = FRotationContext();
		FVector PlaneNormal = FVector::UpVector;
		double Angle = 0.0;
		int8 DisplaySign = 1; // In general, we ensure a clockwise rotation appears clockwise to the axis, but the actual angle applied might be the opposite (for X, Y).
		bool bIsIndirectManipulation = false;
		bool bIsCursorInViewport = true; // Whether the cursor is currently within the viewport (determines some visibility)
		FVector CursorLocation = FVector::ZeroVector;
		FVector2D CursorLocation2D = FVector2D::ZeroVector;
		EAxisRotateMode::Type RotateMode = EAxisRotateMode::Type::Pull;
	};

public:
	UGizmoElementRotateAxis();

	virtual void Render(IToolsContextRenderAPI* RenderAPI, const FRenderTraversalState& RenderState) override;
	virtual void DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI, const FRenderTraversalState& RenderState) override;

	virtual void SetViewAlignType(EGizmoElementViewAlignType InViewAlignType) override;
	virtual void SetViewAlignNormal(FVector InAxis) override;
	virtual void SetViewAlignAxis(FVector InAxis) override;

	const FGizmoElementRotateAxisStyle& GetStyle() const;

	/** Sets and applies the given Style. */
	void SetStyle(const FGizmoElementRotateAxisStyle& InStyle);

	//~ Begin IPlaneProvider
	virtual UE::Geometry::FFrame3d MakePlane(
		const FTransform& InTransform,
		const UGizmoViewContext* InViewContext,
		const EToolContextCoordinateSystem InCoordinateSystem,
		const EAxisList::Type InAxisList = EAxisList::None) const override;

	virtual UE::Geometry::FFrame3d MakePlane(
		const FTransform& InTransform,
		const UGizmoViewContext* InViewContext,
		const EToolContextCoordinateSystem InCoordinateSystem,
		const FRotationContext& InRotationContext,
		const EAxisList::Type InAxisList = EAxisList::None) const override;
	//~ End IPlaneProvider

	/** Renders various debug visualizations, if enabled. */
	void DrawDebug(IToolsContextRenderAPI* RenderAPI, const FGizmoDebugSettings& InSettings);

	/** Sets the Gizmo view context, needed for screen space interactions */
	void SetGizmoViewContext(UGizmoViewContext* InGizmoViewContext);

	/** Sets the host to add/remove a widget to.
	* Currently, this is a Toolkit host, but it could be abstracted to an ISlateWidgetHost (see IEditorViewportClientProxy). */
	void SetWidgetHost(IToolkitHost* const InWidgetHost);

	void Setup(
		const uint32 InPartId,
		const EAxisList::Type InAxis,
		const FGizmoElementRotateAxisStyle& InStyle);

	void UpdateElements();

	void BeginDelta(const FDeltaParameters& InParameters);

	/** Update with the current angle and cursor location (in world space). */
	void UpdateDelta(const FDeltaParameters& InParameters);

	void EndDelta();

private:
	/** Style contains various uniform and varying properties that affect the appearance of this gizmo element. */
	UPROPERTY(Getter, Setter)
	FGizmoElementRotateAxisStyle Style;

	/** Rotate Axis. */
	UPROPERTY()
	TObjectPtr<UGizmoElementTorus> AxisRingElement;

	UPROPERTY()
	TObjectPtr<UGizmoElementArc> DeltaArcElement;

	UPROPERTY()
	TObjectPtr<UGizmoElementValueWidget> DeltaWidgetElement;

	UPROPERTY()
	TObjectPtr<UGizmoElementCircle> OriginElement;

	UPROPERTY()
	TObjectPtr<UGizmoElementDashedLine> OriginToCursorLineElement;

private:
	void ApplyStyle();

	// Update render state for delta elements during render traversal, using the start transform rather than the current
	// @return view dependent visibility, true if this element is visible in the current view.
	bool UpdateDeltaRenderState(IToolsContextRenderAPI* RenderAPI, const FVector& InLocalOrigin, FRenderTraversalState& InOutRenderState);

private:
	/** Flag indicating element validity - generally true after Setup is called. */
	std::atomic_bool bIsValid = false;
	
	/** Gizmo view context, needed for screen space interactions */
	UPROPERTY(Setter)
	TObjectPtr<UGizmoViewContext> GizmoViewContext;

	/** The represented axis. */
	EAxisList::Type Axis;
	int32 AxisIndex = 0; // 0-2

	FVector NormalAxis;
	FVector SideAxis;
	FVector UpAxis;

	FNumberFormattingOptions TextNumberFormattingOptions;

	struct FState
	{
		FTransform Transform;
		FTransform RotatedTransform;
		FRotationContext RotationContext;
		double Angle = 0.0;
		FVector PlaneNormal = FVector::UpVector;
		bool bShowCursor = false;
		int8 DisplaySign = 1;

		void Initialize(const FDeltaParameters& InParameters, const int32 InAxisIndex);
		void Update(const FDeltaParameters& InParameters);
	};

	FState StartState;
	FState CurrentState;

	bool bIsShowingDelta = false;

	struct FGizmoDebugData
	{
		FTransform TransformStart;
		FTransform TransformCurrent;

		FTransform LastRenderTransform = FTransform::Identity;
		FTransform LastDeltaTransform = FTransform::Identity;

		FVector HitPointStart = FVector::ZeroVector;
		FVector HitPointCurrent = FVector::ZeroVector;

		FVector CursorDirection;
	} DebugData;
};

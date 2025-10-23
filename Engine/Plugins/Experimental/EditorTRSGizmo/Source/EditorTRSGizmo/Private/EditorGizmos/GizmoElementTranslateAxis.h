// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "BaseGizmos/GizmoElementGroup.h"
#include "EditorGizmoElementInterfaces.h"
#include "EditorGizmos/GizmoElementTranslate.h"
#include "FrameTypes.h"

#include "GizmoElementTranslateAxis.generated.h"

class IToolkitHost;
class UGizmoElementValueWidget;
class UGizmoElementArrow;
class UGizmoElementDashedLine;
class UGizmoElementRectangle;
class UGizmoElementRoundedRectangle;
class UGizmoElementBox;
class UGizmoElementCylinder;
class UGizmoElementLineStrip;
class UGizmoElementCircle;
class UGizmoElementSphere;
class UGizmoElementArc;
class UGizmoElementText;
class UGizmoElementTorus;
class UGizmoViewContext;

/**
 * Combines the various visual elements of a Translation Axis gizmo, include the main ring and delta arc.
 */
UCLASS(Transient, MinimalAPI)
class UGizmoElementTranslateAxis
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
		FVector2D TransformLocation2D = FVector2D::ZeroVector; // The transforms' location in 2D screen-space
		FVector AxisDirection = FVector::ZeroVector;
		FVector PlaneNormal = FVector::UpVector;
		FVector Translation = FVector::ZeroVector;
		bool bIsCursorInViewport = true; // Whether the cursor is currently within the viewport (determines some visibility)
		bool bIsIndirectInteraction = false;
		EAxisList::Type AxisList = EAxisList::None;
	};

public:
	UGizmoElementTranslateAxis();

	//~ Begin UGizmoElementBase
	virtual void Render(IToolsContextRenderAPI* RenderAPI, const FRenderTraversalState& RenderState) override;
	virtual void DrawHUD(FCanvas* Canvas, IToolsContextRenderAPI* RenderAPI, const FRenderTraversalState& RenderState) override;
	//~ End UGizmoElementBase

	const FGizmoElementTranslateAxisStyle& GetStyle() const;

	/** Sets and applies the given Style. */
	void SetStyle(const FGizmoElementTranslateAxisStyle& InStyle);

	//~ Begin IPlaneProvider
	virtual UE::Geometry::FFrame3d MakePlane(const FTransform& InTransform, const UGizmoViewContext* InViewContext, const EToolContextCoordinateSystem InCoordinateSystem, const EAxisList::Type InAxisList) const override;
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
		const FGizmoElementTranslateAxisStyle& InStyle);

	void UpdateElements();

	/** Begin delta operation with start translation. */
	void BeginDelta(const FDeltaParameters& InParameters);

	/** */
	void UpdateDelta(const FDeltaParameters& InParameters);

	void EndDelta();

private:
	/** Style contains various uniform and varying properties that affect the appearance of this gizmo element. */
	UPROPERTY(Getter, Setter)
	FGizmoElementTranslateAxisStyle Style;

	/** Translate Axis. */
	UPROPERTY()
	TObjectPtr<UGizmoElementArrow> ArrowElement;

	UPROPERTY()
	TObjectPtr<UGizmoElementValueWidget> DeltaWidgetElement;

private:
	void ApplyStyle();

private:
	/** Flag indicating element validity - generally true after Setup is called. */
	std::atomic_bool bIsValid = false;
	
	/** Gizmo view context, needed for screen space interactions */
	UPROPERTY(Setter)
	TObjectPtr<UGizmoViewContext> GizmoViewContext;

	EAxisList::Type Axis;
	FVector ForwardDirection;
	FVector UpDirection;
	FVector SideDirection;

	FNumberFormattingOptions TextNumberFormattingOptions;

	struct FState
	{
		FTransform Transform;
		FVector2D TransformLocation2D = FVector2D::ZeroVector; // The transforms' location in 2D screen-space
		FVector Translation = FVector::ZeroVector;
		FVector AxisDirection = FVector::ZeroVector;
		FVector PlaneNormal = FVector::UpVector;
		bool bIsSingleAxis = false;

		void Initialize(const FDeltaParameters& InParameters);
		void Update(const FDeltaParameters& InParameters);
	};

	FState StartState;
	FState CurrentState;

	bool bIsShowingDelta = false;
};

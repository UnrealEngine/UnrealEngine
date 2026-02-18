// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseGizmos/GizmoElementGroup.h"
#include "EditorGizmoElementInterfaces.h"
#include "EditorGizmos/GizmoElementTranslate.h"
#include "FrameTypes.h"

#include "GizmoElementTranslateGroup.generated.h"

class IToolkitHost;
class UGizmoElementBox;
class UGizmoElementCircle;
class UGizmoElementCylinder;
class UGizmoElementRectangle;
class UGizmoElementSphere;
class UGizmoElementTranslateAxis;

/** This style contains optional per-axis overrides. FGizmoElementTranslateAxisStyle is used for the shared style. */
USTRUCT(MinimalAPI)
struct FGizmoElementTranslateAxisStyleOverride
{
	GENERATED_BODY()

	/** The Axis color, usually Red for X, etc. */
	UPROPERTY()
	TOptional<FGizmoPerStateValueLinearColor> Colors;

	UPROPERTY()
	TOptional<FGizmoPerStateValueMaterialVariant> Materials;

	UPROPERTY()
	TOptional<TObjectPtr<UMaterialInterface>> DeltaMaterial;

	UPROPERTY()
	TOptional<TObjectPtr<UMaterialInterface>> VertexColorMaterial;

	/** Applies the overrides, if set, to the given Style. */
	void ApplyTo(FGizmoElementTranslateAxisStyle& InOutStyle) const;
};

/** This style contains optional per-planar overrides. FGizmoElementTranslatePlanarStyle is used for the shared style. */
USTRUCT(MinimalAPI)
struct FGizmoElementTranslatePlanarStyleOverride
{
	GENERATED_BODY()

	/** The Plane color, usually Red for YZ, etc. */
	UPROPERTY()
	TOptional<FGizmoPerStateValueLinearColor> Colors;

	UPROPERTY()
	TOptional<FGizmoPerStateValueMaterialVariant> Materials;

	UPROPERTY()
	TOptional<TObjectPtr<UMaterialInterface>> VertexColorMaterial;

	/** Applies the overrides, if set, to the given Style. */
	void ApplyTo(FGizmoElementTranslatePlanarStyle& InOutStyle) const;
};

/**
 * 
 */
UCLASS(Transient, MinimalAPI)
class UGizmoElementTranslateGroup
	: public UGizmoElementGroupBase
	, public UE::Editor::InteractiveToolsFramework::IPlaneProvider
{
	GENERATED_BODY()

public:
	/** Per-Axis parameters. */
	struct FAxisParameters
	{
		uint32 PartId = 0;
		EAxisList::Type Axis = EAxisList::None;
		FGizmoElementTranslateAxisStyleOverride StyleOverride;
	};

	/** Per-Plane parameters. */
	struct FPlanarParameters
	{
		uint32 PartId = 0;
		EAxisList::Type Axis = EAxisList::None;
		FGizmoElementTranslatePlanarStyleOverride StyleOverride;
	};

	/** Shared between both Start and Update calls. */
	struct FDeltaParameters
	{
		FTransform Transform = FTransform::Identity;
		FVector2D TransformLocation2D = FVector2D::ZeroVector; // The transforms' location in 2D screen-space
		EToolContextCoordinateSystem CoordinateSystem = EToolContextCoordinateSystem::World;
		FVector PlaneNormal = FVector::UpVector;
		EAxisList::Type AxisList = EAxisList::None;
		bool bIsIndirectInteraction = false;
	};

public:
	//~ Begin UGizmoElementBase
	virtual void Render(IToolsContextRenderAPI* RenderAPI, const FRenderTraversalState& RenderState) override;
	//~ End UGizmoElementBase

	/** Renders various debug visualizations, if enabled. */
	void DrawDebug(IToolsContextRenderAPI* RenderAPI, const FGizmoDebugSettings& InSettings, const uint32 InPartId = 0);

	/** Sets the Gizmo view context, needed for screen space interactions */
	void SetGizmoViewContext(UGizmoViewContext* InGizmoViewContext);

	/** Sets the host to add/remove a widget to.
	* Currently, this is a Toolkit host, but it could be abstracted to an ISlateWidgetHost (see IEditorViewportClientProxy). */
	void SetWidgetHost(IToolkitHost* const InWidgetHost);

	/** Sets a function that provides the current snapping settings to use during interaction. */
	void SetGetCurrentSnappingSettingsFunction(const TFunction<FToolContextSnappingConfiguration()>& InFunction);

	/** Enables the elements specified in the provided AxisList, and disables those that aren't.. */
	void SetAxisEnabled(const EAxisList::Type InAxisListToEnable);

	/** Enables the planar elements specified in the provided AxisList and disables those that aren't. */
	void SetPlanarEnabled(const EAxisList::Type InAxisListToEnable);

	/** Enables the uniform screen-space element. */
	void SetUniformEnabled(const bool bInEnable);

	const FGizmoElementTranslateStyle& GetStyle() const;

	/** Sets and applies the given Style + Overrides. */
	void SetStyle(
		const FGizmoElementTranslateStyle& InStyle,
		const FGizmoElementTranslateAxisStyleOverride& InAxisStyleX,
		const FGizmoElementTranslateAxisStyleOverride& InAxisStyleY,
		const FGizmoElementTranslateAxisStyleOverride& InAxisStyleZ,
		const FGizmoElementTranslatePlanarStyleOverride& InPlanarStyleXY,
		const FGizmoElementTranslatePlanarStyleOverride& InPlanarStyleYZ,
		const FGizmoElementTranslatePlanarStyleOverride& InPlanarStyleXZ);

	//~ Begin IPlaneProvider
	virtual UE::Geometry::FFrame3d MakePlane(const FTransform& InTransform, const UGizmoViewContext* InViewContext, const EToolContextCoordinateSystem InCoordinateSystem, const EAxisList::Type InAxisList) const override;
	//~ End IPlaneProvider

	void Setup(
		const uint32 InPartId,
		const EAxisList::Type InAxisList,
		const FGizmoElementTranslateStyle& InStyle,
		const FAxisParameters& InAxisX,
		const FAxisParameters& InAxisY,
		const FAxisParameters& InAxisZ,
		const FPlanarParameters& InPlanarXY,
		const FPlanarParameters& InPlanarYZ,
		const FPlanarParameters& InPlanarXZ,
		const uint32 InUniformPartId);

	void UpdateElements();

	void BeginDelta(const FDeltaParameters& InParameters);
	void UpdateDelta(const FDeltaParameters& InParameters);
	void EndDelta();

	UGizmoElementTranslateAxis* GetAxisElement(const EAxis::Type InAxis) const;
	UGizmoElementBox* GetPlanarElement(const EAxisList::Type InAxis) const;

private:
	void ApplyStyle();

	void ForEachAxisElement(const TFunctionRef<void(UGizmoElementTranslateAxis* InElement)>& InFunc) const;
	void ForEachAxisElementByList(const TFunctionRef<void(UGizmoElementTranslateAxis* InElement, const EAxis::Type InAxis)>& InFunc, const EAxisList::Type InAxisList) const;

	// Update render state for delta elements during render traversal, using the start transform rather than the current
	// @return view dependent visibility, true if this element is visible in the current view.
	bool UpdateDeltaRenderState(IToolsContextRenderAPI* RenderAPI, const FVector& InLocalOrigin, FRenderTraversalState& InOutRenderState);

	bool IsInteracting() const;

	// Applies and propagates the current GetCurrentSnappingSettingsFunction, if set
	void ApplyGetCurrentSnappingSettingsFunction();

private:
	/** Flag indicating element validity - generally true after Setup is called. */
	std::atomic_bool bIsValid = false;

	/** Style contains various uniform and varying properties that affect the appearance of this gizmo element. */
	UPROPERTY()
	FGizmoElementTranslateStyle Style;

	/** Optional overrides for the X axis. */
	UPROPERTY()
	FGizmoElementTranslateAxisStyleOverride StyleX;

	/** Optional overrides for the Y axis. */
	UPROPERTY()
	FGizmoElementTranslateAxisStyleOverride StyleY;

	/** Optional overrides for the Z axis. */
	UPROPERTY()
	FGizmoElementTranslateAxisStyleOverride StyleZ;

	/** Optional overrides for the XY plane. */
	UPROPERTY()
	FGizmoElementTranslatePlanarStyleOverride PlanarXYStyle;

	/** Optional overrides for the YZ plane. */
	UPROPERTY()
	FGizmoElementTranslatePlanarStyleOverride PlanarYZStyle;

	/** Optional overrides for the XZ plane. */
	UPROPERTY()
	FGizmoElementTranslatePlanarStyleOverride PlanarXZStyle;

	/** Axis X element. */
	UPROPERTY()
	TObjectPtr<UGizmoElementTranslateAxis> AxisXElement;

	/** Axis Y element. */
	UPROPERTY()
	TObjectPtr<UGizmoElementTranslateAxis> AxisYElement;
	
	/** Axis Z element. */
	UPROPERTY()
	TObjectPtr<UGizmoElementTranslateAxis> AxisZElement;

	/** Planar XY element. */
	UPROPERTY()
	TObjectPtr<UGizmoElementBox> PlanarXYElement;

	/** Planar YZ element. */
	UPROPERTY()
	TObjectPtr<UGizmoElementBox> PlanarYZElement;

	/** Planar XZ element. */
	UPROPERTY()
	TObjectPtr<UGizmoElementBox> PlanarXZElement;

	/** Uniform element. */
	UPROPERTY()
	TObjectPtr<UGizmoElementRectangle> UniformElement;

	/** Uniform element (alternate). Switches between this and the other Uniform element depending on snap state. */
	UPROPERTY()
	TObjectPtr<UGizmoElementCircle> UniformElementAlternate;

	UPROPERTY()
	TObjectPtr<UGizmoElementCircle> OriginElement;

	UPROPERTY()
	TObjectPtr<UGizmoElementCircle> DeltaOriginElement;

	UPROPERTY()
	TObjectPtr<UGizmoElementCylinder> DeltaLineElement;

    /** Gizmo view context, needed for screen space interactions */
    UPROPERTY(Setter)
    TObjectPtr<UGizmoViewContext> GizmoViewContext;

	TFunction<FToolContextSnappingConfiguration()> GetCurrentSnappingSettingsFunction = nullptr;

private:
	struct FState
	{
		FTransform Transform;
		FVector2D TransformLocation2D = FVector2D::ZeroVector;
		FVector Translation = FVector::ZeroVector;
		FVector PlaneNormal = FVector::UpVector;
		EAxisList::Type AxisList = EAxisList::None;
		bool bIsSingleAxis = false;
		double DistanceFromStart = 0.0;

		void Initialize(const FDeltaParameters& InParameters);
		void Update(const FDeltaParameters& InParameters);
	};

	FState StartState;
	FState CurrentState;

	bool bIsShowingDelta = false;
};

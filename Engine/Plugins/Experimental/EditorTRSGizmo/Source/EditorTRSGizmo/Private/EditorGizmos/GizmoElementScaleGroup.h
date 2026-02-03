// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "BaseGizmos/GizmoElementGroup.h"
#include "EditorGizmoElementInterfaces.h"
#include "EditorGizmos/GizmoElementScale.h"
#include "FrameTypes.h"

#include "GizmoElementScaleGroup.generated.h"

class UGizmoElementSphere;
class IToolkitHost;
class UGizmoElementScaleAxis;
class UGizmoElementBox;

/** This style contains optional per-axis overrides. FGizmoElementScaleAxisStyle is used for the shared style. */
USTRUCT(MinimalAPI)
struct FGizmoElementScaleAxisStyleOverride
{
	GENERATED_BODY()

	/** The Axis color, usually Red for X, etc. */
	UPROPERTY()
	TOptional<FGizmoPerStateValueLinearColor> Colors;

	UPROPERTY()
	TOptional<FGizmoPerStateValueMaterialVariant> Materials;

	UPROPERTY()
	TOptional<TObjectPtr<UMaterialInterface>> VertexColorMaterial;

	/** Applies the overrides, if set, to the given Style. */
	void ApplyTo(FGizmoElementScaleAxisStyle& InOutStyle) const;
};

/** This style contains optional per-planar overrides. FGizmoElementScalePlanarStyle is used for the shared style. */
USTRUCT(MinimalAPI)
struct FGizmoElementScalePlanarStyleOverride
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
	void ApplyTo(FGizmoElementScalePlanarStyle& InOutStyle) const;
};

/**
 * 
 */
UCLASS(Transient, MinimalAPI)
class UGizmoElementScaleGroup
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
		FGizmoElementScaleAxisStyleOverride StyleOverride;
	};

	/** Per-Plane parameters. */
	struct FPlanarParameters
	{
		uint32 PartId = 0;
		EAxisList::Type Axis = EAxisList::None;
		FGizmoElementScalePlanarStyleOverride StyleOverride;
	};

	/** Shared between both Start and Update calls. */
	struct FDeltaParameters
	{
		FTransform Transform = FTransform::Identity;
		FVector2D TransformLocation2D = FVector2D::ZeroVector; // The transforms' location in 2D screen-space
		FVector DeltaScale = FVector::ZeroVector;
		EToolContextCoordinateSystem CoordinateSystem = EToolContextCoordinateSystem::World;
		FVector PlaneNormal = FVector::UpVector;
		FVector PlaneIntersectionPoint = FVector::ZeroVector;
		EAxisList::Type AxisList = EAxisList::None;
		bool bIsIndirectInteraction = false;
		bool bIsTrustworthy = true;
	};

public:
	/** Renders various debug visualizations, if enabled. */
	void DrawDebug(IToolsContextRenderAPI* RenderAPI, const FGizmoDebugSettings& InSettings, const uint32 InPartId = 0);

	/** Sets the Gizmo view context, needed for screen space interactions */
	void SetGizmoViewContext(UGizmoViewContext* InGizmoViewContext);

	/** Sets the host to add/remove a widget to.
	* Currently, this is a Toolkit host, but it could be abstracted to an ISlateWidgetHost (see IEditorViewportClientProxy). */
	void SetWidgetHost(IToolkitHost* const InWidgetHost);

	/** Sets a function that provides the current snapping settings to use during interaction. */
	void SetGetCurrentSnappingSettingsFunction(const TFunction<FToolContextSnappingConfiguration()>& InFunction);

	/** Enables the elements specified in the provided AxisList and disables those that aren't. */
	void SetAxisEnabled(const EAxisList::Type InAxisListToEnable);

	/** Enables the elements specified in the provided AxisList and disables those that aren't. */
	void SetPlanarEnabled(const EAxisList::Type InAxisListToEnable);

	/**  */
	void SetUniformEnabled(const bool bInEnable);

	const FGizmoElementScaleStyle& GetStyle() const;

	/** Sets and applies the given Style + Overrides. */
	void SetStyle(
		const FGizmoElementScaleStyle& InStyle,
		const FGizmoElementScaleAxisStyleOverride& InAxisStyleX,
		const FGizmoElementScaleAxisStyleOverride& InAxisStyleY,
		const FGizmoElementScaleAxisStyleOverride& InAxisStyleZ,
		const FGizmoElementScalePlanarStyleOverride& InPlanarStyleXY,
		const FGizmoElementScalePlanarStyleOverride& InPlanarStyleYZ,
		const FGizmoElementScalePlanarStyleOverride& InPlanarStyleXZ);

	const FGizmoElementScaleInteraction& GetInteraction() const;

	/** Sets and applies the given Interaction options. */
	void SetInteraction(const FGizmoElementScaleInteraction& InInteraction);

	//~ Begin IPlaneProvider
	virtual UE::Geometry::FFrame3d MakePlane(const FTransform& InTransform, const UGizmoViewContext* InViewContext, const EToolContextCoordinateSystem InCoordinateSystem, const EAxisList::Type InAxisList) const override;
	//~ End IPlaneProvider

	void Setup(
		const uint32 InPartId,
		const FGizmoElementScaleStyle& InStyle,
		const FAxisParameters& InAxisX,
		const FAxisParameters& InAxisY,
		const FAxisParameters& InAxisZ,
		const FPlanarParameters& InPlanarXY,
		const FPlanarParameters& InPlanarYZ,
		const FPlanarParameters& InPlanarXZ,
		const uint32 InUniformPartId);

	void UpdateElements();

	UGizmoElementScaleAxis* GetAxisElement(const EAxis::Type InAxis) const;
	UGizmoElementBox* GetPlanarElement(const EAxisList::Type InAxis) const;

	/**  */
	void BeginDelta(const FDeltaParameters& InParameters);

	/**  */
	void UpdateDelta(const FDeltaParameters& InParameters);

	void EndDelta();

private:
	void ForEachAxisElement(const TFunctionRef<void(UGizmoElementScaleAxis* InElement)>& InFunc);
	void ForEachAxisElementByList(const TFunctionRef<void(UGizmoElementScaleAxis* InElement, const EAxis::Type InAxis)>& InFunc, const EAxisList::Type InAxisList) const;

	void ApplyStyle();
	void ApplyInteraction();

	// Applies and propagates the current GetCurrentSnappingSettingsFunction, if set
	void ApplyGetCurrentSnappingSettingsFunction();

private:
	std::atomic_bool bIsValid = false;
	
	/** Style contains various uniform and varying properties that affect the appearance of this gizmo element. */
	UPROPERTY()
	FGizmoElementScaleStyle Style;

	UPROPERTY()
	FGizmoElementScaleInteraction Interaction;

	/** Optional overrides for the X axis. */
	UPROPERTY()
	FGizmoElementScaleAxisStyleOverride AxisXStyle;

	/** Optional overrides for the Y axis. */
	UPROPERTY()
	FGizmoElementScaleAxisStyleOverride AxisYStyle;

	/** Optional overrides for the Z axis. */
	UPROPERTY()
	FGizmoElementScaleAxisStyleOverride AxisZStyle;

	/** Optional overrides for the XY plane. */
	UPROPERTY()
	FGizmoElementScalePlanarStyleOverride PlanarXYStyle;

	/** Optional overrides for the YZ plane. */
	UPROPERTY()
	FGizmoElementScalePlanarStyleOverride PlanarYZStyle;

	/** Optional overrides for the XZ plane. */
	UPROPERTY()
	FGizmoElementScalePlanarStyleOverride PlanarXZStyle;

	/** Axis X element. */
	UPROPERTY()
	TObjectPtr<UGizmoElementScaleAxis> AxisXElement;

	/** Axis Y element. */
	UPROPERTY()
	TObjectPtr<UGizmoElementScaleAxis> AxisYElement;
	
	/** Axis Z element. */
	UPROPERTY()
	TObjectPtr<UGizmoElementScaleAxis> AxisZElement;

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
	TObjectPtr<UGizmoElementBox> UniformElement;
	
	/** Uniform element. */
	UPROPERTY()
	TObjectPtr<UGizmoElementSphere> UniformElementAlternate;

    /** Gizmo view context, needed for screen space interactions */
    UPROPERTY(Setter)
    TObjectPtr<UGizmoViewContext> GizmoViewContext;

	TFunction<FToolContextSnappingConfiguration()> GetCurrentSnappingSettingsFunction = nullptr;

private:
	struct FState
	{
		FTransform Transform = FTransform::Identity;
		FVector2D TransformLocation2D = FVector2D::ZeroVector; // The transforms' location in 2D screen-space
		FVector Scale = FVector::ZeroVector;
		FVector PlaneNormal = FVector::UpVector;
		FVector PlaneIntersectionPoint = FVector::ZeroVector;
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

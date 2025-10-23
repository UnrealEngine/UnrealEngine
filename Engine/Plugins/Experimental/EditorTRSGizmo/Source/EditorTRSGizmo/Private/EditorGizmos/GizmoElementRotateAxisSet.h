// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "BaseGizmos/GizmoElementGroup.h"
#include "GizmoElementRotateAxis.h"

#include "GizmoElementRotateAxisSet.generated.h"

class IToolkitHost;

/** This style contains optional per-axis overrides. FGizmoElementRotateAxisStyle is used for the shared style. */
USTRUCT(MinimalAPI)
struct FGizmoElementRotateAxisStyleOverride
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
	void ApplyTo(FGizmoElementRotateAxisStyle& InOutStyle) const;
};

/** Represents a set of rotate-axis elements used in gizmo rendering. Provides functionality for managing and rendering multiple axis components as a single entity. */
UCLASS(Transient, MinimalAPI)
class UGizmoElementRotateAxisSet : public UGizmoElementGroupBase
{
	GENERATED_BODY()

public:
	/** Per-Axis parameters. */
	struct FAxisParameters
	{
		uint32 PartId;
		EAxisList::Type Axis;
		FGizmoElementRotateAxisStyleOverride StyleOverride;
	};

public:
	/** Renders various debug visualizations, if enabled. */
	void DrawDebug(IToolsContextRenderAPI* RenderAPI, const FGizmoDebugSettings& InSettings, const uint32 InPartId = 0);

	/** Sets the Gizmo view context, needed for screen space interactions */
	void SetGizmoViewContext(UGizmoViewContext* InGizmoViewContext);

	/** Sets the host to add/remove a widget to.
	* Currently, this is a Toolkit host, but it could be abstracted to an ISlateWidgetHost (see IEditorViewportClientProxy). */
	void SetWidgetHost(IToolkitHost* const InWidgetHost);

	/** Enables the elements specified in the provided AxisList, and disables those that aren't. */
	void SetAxisEnabled(const EAxisList::Type InAxisListToEnable);

	const FGizmoElementRotateAxisStyle& GetStyle() const;

	/** Sets and applies the given Style + Overrides. */
	void SetStyle(
		const FGizmoElementRotateAxisStyle& InStyle,
		const FGizmoElementRotateAxisStyleOverride& InAxisStyleX,
		const FGizmoElementRotateAxisStyleOverride& InAxisStyleY,
		const FGizmoElementRotateAxisStyleOverride& InAxisStyleZ);

	void Setup(
		const EAxisList::Type InAxisList,
		const FGizmoElementRotateAxisStyle& InStyle,
		const FAxisParameters& InAxisX,
		const FAxisParameters& InAxisY,
		const FAxisParameters& InAxisZ);

	void UpdateElements();

	UGizmoElementRotateAxis* GetAxisElement(const EAxis::Type InAxis) const;

private:
	void ForEachAxisElement(const TFunctionRef<void(UGizmoElementRotateAxis* InElement)>& InFunc);

	void ApplyStyle();

private:
	/** Flag indicating element validity - generally true after Setup is called. */
	std::atomic_bool bIsValid = false;

	/** Style contains various uniform and varying properties that affect the appearance of this gizmo element. */
	UPROPERTY()
	FGizmoElementRotateAxisStyle Style;

	/** Optional overrides for the X axis. */
	UPROPERTY()
	FGizmoElementRotateAxisStyleOverride StyleX;

	/** Optional overrides for the Y axis. */
	UPROPERTY()
	FGizmoElementRotateAxisStyleOverride StyleY;

	/** Optional overrides for the Z axis. */
	UPROPERTY()
	FGizmoElementRotateAxisStyleOverride StyleZ;

	/** */
	UPROPERTY()
	TObjectPtr<UGizmoElementRotateAxis> AxisElementX;

	/** */
	UPROPERTY()
	TObjectPtr<UGizmoElementRotateAxis> AxisElementY;
	
	/** */
	UPROPERTY()
	TObjectPtr<UGizmoElementRotateAxis> AxisElementZ;

    /** Gizmo view context, needed for screen space interactions. */
    UPROPERTY(Setter)
    TObjectPtr<UGizmoViewContext> GizmoViewContext;
};

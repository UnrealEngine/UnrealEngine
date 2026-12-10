// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/Handles.h"
#include "InteractiveGizmo.h"
#include "Misc/TVariant.h"
#include "PropertyTransformer.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "VisualizerHandleGuides.h"
#include "VisualizerHandles.h"
#include "VisualizerInterfaces.h"

class FPrimitiveDrawInterface;
class IToolsContextRenderAPI;

namespace UE::InteractiveVisualizers
{

/**
 * Properties are the static half of a handle: built once by the visualizer and shared by reference into
 * every preset. They may close over the object (every hook takes UObject&) but must not hold a value read
 * from it at build time; that belongs in the handle params, rebuilt with the placement.
 */
struct FVisualizerScalarProperty
{
	FText TransactionLabel;

	/** Tells a property the object does not carry from one it carries unset. */
	TFunction<bool(UObject&)> IsResolved;

	/** The pair a drag cannot do without: leaving either unset refuses the drag rather than half running it. */
	TFunction<TOptional<double>(UObject&)> Read;
	TFunction<void(UObject&, double, EPropertyWritePhase)> Write;

	/** Evaluated per write, so a limit may depend on the object's state. Unset leaves that end unbounded. */
	TFunction<double(UObject&)> GetMinValue;
	TFunction<double(UObject&)> GetMaxValue;

	/** Runs after every Write, for an edit that moves another property along. The object is already Modified. */
	TFunction<void(UObject&, double, EPropertyWritePhase)> OnWritten;

	double ValueWhenUnset = 0.0;

	/** Identity when unset. Set when the handle measures something other than the property itself. */
	TFunction<double(double)> ToDisplay;
	TFunction<TOptional<double>(double)> FromDisplay;
};

struct FVisualizerDirectionProperty
{
	FText TransactionLabel;

	TFunction<bool(UObject&)> IsResolved;

	/** The pair a drag cannot do without: leaving either unset refuses the drag rather than half running it. */
	TFunction<TOptional<FVector>(UObject&)> Read;
	TFunction<void(UObject&, const FVector&, EPropertyWritePhase)> Write;
	TFunction<void(UObject&, const FVector&, EPropertyWritePhase)> OnWritten;

	/** Runs on the normalized value before Write, e.g. to project onto a plane. Unset allows any unit vector. */
	TFunction<FVector(UObject&, const FVector&)> Constrain;

	FVector DefaultDirection = FVector::DownVector;
};

/** A point moved by the translate gizmo. */
struct FVisualizerPositionProperty
{
	FText TransactionLabel;

	TFunction<bool(UObject&)> IsResolved;

	/** The pair a drag cannot do without: leaving either unset refuses the drag rather than half running it. */
	TFunction<TOptional<FVector>(UObject&)> Read;
	TFunction<void(UObject&, const FVector&, EPropertyWritePhase)> Write;
	TFunction<void(UObject&, const FVector&, EPropertyWritePhase)> OnWritten;

	/** Authored units per local unit, e.g. 0.01 for a value in meters. */
	double ValuePerUnitOffset = 1.0;

	FVector DefaultPosition = FVector::ZeroVector;
};

/** A click is always a finished edit, so there is no phase. */
struct FVisualizerFlagProperty
{
	FText TransactionLabel;

	TFunction<bool(UObject&)> IsResolved;

	TFunction<TOptional<bool>(UObject&)> Read;
	/** False leaves the click's transaction cancelled rather than recorded empty. */
	TFunction<bool(UObject&, bool)> Write;

	bool bValueWhenUnset = false;
};

struct FVisualizerIntProperty
{
	FText TransactionLabel;

	TFunction<bool(UObject&)> IsResolved;

	TFunction<TOptional<int64>(UObject&)> Read;
	/** False leaves a click's transaction cancelled rather than recorded empty. A drag owns its own, so it ignores the result. */
	TFunction<bool(UObject&, int64, EPropertyWritePhase)> Write;

	int64 ValueWhenUnset = 0;

	/**
	 * Evaluated per write, so a limit may depend on the object's state. A click cycles inside the same range a
	 * drag clamps to. Required, unlike a scalar's: a whole value has nowhere to land without a range.
	 */
	TFunction<int64(UObject&)> GetMinValue;
	TFunction<int64(UObject&)> GetMaxValue;
};

using FVisualizerScalarPropertyRef = TSharedRef<const FVisualizerScalarProperty>;
using FVisualizerDirectionPropertyRef = TSharedRef<const FVisualizerDirectionProperty>;
using FVisualizerPositionPropertyRef = TSharedRef<const FVisualizerPositionProperty>;
using FVisualizerFlagPropertyRef = TSharedRef<const FVisualizerFlagProperty>;
using FVisualizerIntPropertyRef = TSharedRef<const FVisualizerIntProperty>;

/** An unset Read reads as the default throughout, so a property built without one still places its handle. */
inline double ReadScalarOrDefault(const FVisualizerScalarProperty& Property, UObject& Object)
{
	return Property.Read ? Property.Read(Object).Get(Property.ValueWhenUnset) : Property.ValueWhenUnset;
}

inline FVector ReadDirectionOrDefault(const FVisualizerDirectionProperty& Property, UObject& Object)
{
	return Property.Read ? Property.Read(Object).Get(Property.DefaultDirection) : Property.DefaultDirection;
}

/** Authored units, not local ones. */
inline FVector ReadPositionOrDefault(const FVisualizerPositionProperty& Property, UObject& Object)
{
	return Property.Read ? Property.Read(Object).Get(Property.DefaultPosition) : Property.DefaultPosition;
}

inline bool ReadFlagOrDefault(const FVisualizerFlagProperty& Property, UObject& Object)
{
	return Property.Read ? Property.Read(Object).Get(Property.bValueWhenUnset) : Property.bValueWhenUnset;
}

inline int64 ReadIntOrDefault(const FVisualizerIntProperty& Property, UObject& Object)
{
	return Property.Read ? Property.Read(Object).Get(Property.ValueWhenUnset) : Property.ValueWhenUnset;
}

/** Unset fields fall back to GetVisualizerHandleStyle(State). */
struct FVisualizerHandleStyleOverride
{
	TOptional<FColor> NormalColor;
	TOptional<FColor> HoveredColor;
	TOptional<FColor> SelectedColor;
	TOptional<double> LogicalRadius;
	TOptional<double> HitLogicalRadius;
	TOptional<bool> bDrawSelectionRing;
};

/**
 * What a handle shows, whatever drives it, so every kind is described the same way. Copied onto the preset
 * by the factories; assigning the preset's own fields afterwards replaces it.
 */
struct FVisualizerHandleDisplay
{
	/** Caption shown while the handle is hovered or dragged. Rebuilt with the preset, so it can track a drag. */
	TOptional<FText> ToolTip;

	FVisualizerHandleStyleOverride Style;
};

struct FVisualizerDistanceHandleParams
{
	double Value = 0.0;
	FVector AnchorLocal = FVector::ZeroVector;
	FVector OutwardAxisLocal = FVector::XAxisVector;

	/** 1 for a full extent, 2 for a handle sitting on a half extent. */
	double ValuePerUnitOffset = 1.0;

	/** Below this the handle parks, while the value keeps going. */
	double MinOffsetForPlacement = 0.0;

	/** The caption reports the property, so it stays right where the placement is parked or clamped. */
	FVisualizerHandleDisplay Display;
};

struct FVisualizerAngleHandleParams
{
	/** Within [-90, 90]. The drag rides the sine of the angle, and Asin only gives that branch back. */
	double AngleDegrees = 0.0;
	FVector AnchorLocal = FVector::ZeroVector;
	FVector SweepFromAxisLocal = FVector::XAxisVector;

	/** Radial direction the handle sits along, which is also the direction it is dragged along. */
	FVector TowardsAxisLocal = FVector::YAxisVector;

	double Radius = 0.0;
	double MinAngleForPlacementDegrees = 0.0;

	/** The guide runs from the handle out to GuideMaxDegrees, not across the whole range. */
	double GuideMinDegrees = 0.0;
	double GuideMaxDegrees = 0.0;

	/** The caption reports the property, so it stays right where the placement is parked or clamped. */
	FVisualizerHandleDisplay Display;
};

struct FVisualizerActionHandleParams
{
	FVector LocalPosition = FVector::ZeroVector;

	/** Set to pick along a segment the visualizer has already drawn rather than at a point. */
	TOptional<FVector> LocalEndPosition;

	FVector OutwardAxisLocal = FVector::XAxisVector;
	TFunction<void()> OnClicked;

	FVisualizerHandleDisplay Display;
};

struct FVisualizerClickHandleParams
{
	FVector LocalPosition = FVector::ZeroVector;
	TOptional<FVector> LocalEndPosition;
	FVector OutwardAxisLocal = FVector::XAxisVector;

	FVisualizerHandleDisplay Display;
};

/** How a handle responds to a press. */
enum class EVisualizerHandleInteraction : uint8
{
	/** Selected, then dragged through its binding. */
	Drag,

	/** Runs OnClicked on release. Never selected, never dragged. */
	Click,

	/** Only raises its gizmo target on hover; the gizmo takes the press. */
	RaiseGizmo
};

/** How a raised gizmo is framed and which parts it shows, apart from where it sits. */
struct FVisualizerGizmoAppearance
{
	/** Unset aligns X with the handle's OutwardAxisLocal. */
	TOptional<FQuat> FrameLocal;

	/**
	 * Narrows the parts the handle's binding can drive. Unset shows all of them. Dropping any rotation axis
	 * also drops the screen space and arcball handles, which the gizmo only builds when every axis is enabled.
	 */
	TOptional<ETransformGizmoSubElements> SubElements;

	/** How far from the pivot the cursor may stray before the gizmo drops. */
	double HoverBoundsLogicalRadius = 32.0;
};

/** Gizmo a handle raises on hover. Which parts it shows follows from the handle's binding. */
struct FVisualizerGizmoTarget
{
	FVector PivotLocal = FVector::ZeroVector;

	FVisualizerGizmoAppearance Appearance;
};

struct FVisualizerDirectionHandleParams
{
	FVector DirectionLocal = FVector::DownVector;
	FVector AnchorLocal = FVector::ZeroVector;

	/** The pickable segment, measured along the direction from the anchor. The visualizer draws it. */
	double SpanBehind = 0.0;
	double SpanAhead = 0.0;

	FVisualizerGizmoTarget Gizmo;

	FVisualizerHandleDisplay Display;
};

struct FVisualizerPositionHandleParams
{
	/** Where the handle and gizmo sit, local units. The gizmo pivots on the handle, so it takes no pivot of its own. */
	FVector PositionLocal = FVector::ZeroVector;

	/** The handle's OutwardAxisLocal is left on X, so an unset FrameLocal aligns the gizmo with the local axes. */
	FVisualizerGizmoAppearance Gizmo;

	FVisualizerHandleDisplay Display;
};

INTERACTIVEVISUALIZERS_API FVisualizerHandleStyle ResolveVisualizerHandleStyle(EVisualizerHandleState State, const FVisualizerHandleStyleOverride& Override);

struct FVisualizerHandleGlyphNone
{
};

struct FVisualizerHandleGlyphSphere
{
};

/** From the placement along OutwardAxisLocal, in world units. */
struct FVisualizerHandleGlyphArrow
{
	double Length = 100.0;
	double HeadSize = 10.0;
};

struct FVisualizerHandleGlyphCustom
{
	TFunction<void(
		FPrimitiveDrawInterface& PDI,
		IToolsContextRenderAPI& RenderAPI,
		const FTransform& HandleToWorld,
		const FVisualizerHandle& Placement,
		EVisualizerHandleState State,
		const FVisualizerHandleStyle& Style)> Draw;
};

using FVisualizerHandleGlyph = TVariant<FVisualizerHandleGlyphNone, FVisualizerHandleGlyphSphere, FVisualizerHandleGlyphArrow, FVisualizerHandleGlyphCustom>;

INTERACTIVEVISUALIZERS_API void DrawVisualizerHandleGlyph(
	FPrimitiveDrawInterface& PDI,
	IToolsContextRenderAPI& RenderAPI,
	const FTransform& HandleToWorld,
	const FVisualizerHandle& Placement,
	const FVisualizerHandleGlyph& Glyph,
	EVisualizerHandleState State,
	const FVisualizerHandleStyle& Style);

enum class EVisualizerDragMapping : uint8
{
	/** An offset becomes a change of value through the gain. */
	Distance,

	/** An offset becomes a change of sine through the radius, over a sweep of [-90, 90]. */
	RadialAngle
};

/** Converts a handle drag into a property value: project onto OutwardAxisLocal, then scale by Kind. */
struct FVisualizerDragMapping
{
	EVisualizerDragMapping Kind = EVisualizerDragMapping::Distance;

	/** Unit direction, in the object's local space, the drag offset is projected onto. */
	FVector OutwardAxisLocal = FVector::XAxisVector;

	/** Distance only. */
	double ValuePerUnitOffset = 1.0;

	/** RadialAngle only. */
	double Radius = 0.0;
};

struct FVisualizerNoBinding
{
};

struct FVisualizerScalarBinding
{
	UE::Editor::DataStorage::RowHandle Row = {};
	FVisualizerScalarPropertyRef Property;
	FVisualizerDragMapping Mapping;
};

/** Integer counterpart of FVisualizerScalarBinding: the drag is rounded to a whole value, so the handle snaps between steps. Requires both bounds. */
struct FVisualizerIntBinding
{
	UE::Editor::DataStorage::RowHandle Row = {};
	FVisualizerIntPropertyRef Property;
	FVisualizerDragMapping Mapping;
};

struct FVisualizerDirectionBinding
{
	UE::Editor::DataStorage::RowHandle Row = {};
	FVisualizerDirectionPropertyRef Property;
};

struct FVisualizerPositionBinding
{
	UE::Editor::DataStorage::RowHandle Row = {};
	FVisualizerPositionPropertyRef Property;
};

using FVisualizerHandleBinding = TVariant<FVisualizerNoBinding, FVisualizerScalarBinding, FVisualizerIntBinding, FVisualizerDirectionBinding, FVisualizerPositionBinding>;

/** One decimal: whole units look stuck on a slow drag. Full precision is unreadable.
* e.g. 5 -> "5.0", 12.34 -> "12.3", 1234.56 -> "1,234.6" (separators follow the current culture). */
INTERACTIVEVISUALIZERS_API FText FormatVisualizerHandleValue(double Value);

/** Represents what a handle looks like, behaves and targets.
* Rebuilt for every placement query, so the transformer is only built from Binding once a drag begins. */
struct FVisualizerHandlePreset
{
	FVisualizerHandle Placement;
	FVisualizerHandleGuide Guide;
	FVisualizerHandleStyleOverride Style;
	FVisualizerHandleGlyph Glyph;
	FVisualizerHandleBinding Binding;
	TOptional<FVisualizerGizmoTarget> GizmoTarget;

	/** Caption shown while the handle is hovered or dragged. Rebuilt with the preset, so it can track a drag. */
	TOptional<FText> ToolTip;

	EVisualizerHandleInteraction Interaction = EVisualizerHandleInteraction::Drag;

	/** Click interaction only. */
	TFunction<void()> OnClicked;
};

/**
 * Preset factories, one per kind of handle. Each fills in the placement, guide, glyph and binding.
 * Params are in the visualized object's local space; Row identifies the object Property is read from and written to.
 * Drag handles edit through the transaction the tool opens for the drag; click handles open their own.
 */

/** Drag: moves a scalar along OutwardAxisLocal from AnchorLocal. */
INTERACTIVEVISUALIZERS_API FVisualizerHandlePreset MakeDistanceHandle(
	UE::Editor::DataStorage::RowHandle Row,
	const FVisualizerDistanceHandleParams& Params,
	const FVisualizerScalarPropertyRef& Property);

/** Drag: MakeDistanceHandle for an integer, rounded to whole values. */
INTERACTIVEVISUALIZERS_API FVisualizerHandlePreset MakeSteppedDistanceHandle(
	UE::Editor::DataStorage::RowHandle Row,
	const FVisualizerDistanceHandleParams& Params,
	const FVisualizerIntPropertyRef& Property);

/** Drag: moves a scalar angle along an arc of Radius around AnchorLocal. */
INTERACTIVEVISUALIZERS_API FVisualizerHandlePreset MakeAngleHandle(
	UE::Editor::DataStorage::RowHandle Row,
	const FVisualizerAngleHandleParams& Params,
	const FVisualizerScalarPropertyRef& Property);

/** Click: calls OnClicked. Binds no property. */
INTERACTIVEVISUALIZERS_API FVisualizerHandlePreset MakeActionHandle(const FVisualizerActionHandleParams& Params);

/** Click: toggles a bool. Place it whatever the flag holds, or it could never be toggled back. */
INTERACTIVEVISUALIZERS_API FVisualizerHandlePreset MakeFlagHandle(
	UE::Editor::DataStorage::RowHandle Row,
	const FVisualizerClickHandleParams& Params,
	const FVisualizerFlagPropertyRef& Property);

/** Click: advances an integer, wrapping from the property's max back to its min. */
INTERACTIVEVISUALIZERS_API FVisualizerHandlePreset MakeCycleHandle(
	UE::Editor::DataStorage::RowHandle Row,
	const FVisualizerClickHandleParams& Params,
	const FVisualizerIntPropertyRef& Property);

/** Hover: raises rotation rings to aim a direction. */
INTERACTIVEVISUALIZERS_API FVisualizerHandlePreset MakeDirectionHandle(
	UE::Editor::DataStorage::RowHandle Row,
	const FVisualizerDirectionHandleParams& Params,
	const FVisualizerDirectionPropertyRef& Property);

/** Hover: raises the translate gizmo. */
INTERACTIVEVISUALIZERS_API FVisualizerHandlePreset MakePositionHandle(
	UE::Editor::DataStorage::RowHandle Row,
	const FVisualizerPositionHandleParams& Params,
	const FVisualizerPositionPropertyRef& Property);

/** The transformer a drag on Binding runs through; null for FVisualizerNoBinding. */
INTERACTIVEVISUALIZERS_API TSharedPtr<ITransformer> MakeTransformerFromBinding(const FVisualizerHandleBinding& Binding);

/** Gizmo parts whose drag the transformer for Binding can map to a value; None when a gizmo would edit nothing. */
INTERACTIVEVISUALIZERS_API ETransformGizmoSubElements GetSupportedGizmoSubElements(const FVisualizerHandleBinding& Binding);

} // namespace UE::InteractiveVisualizers

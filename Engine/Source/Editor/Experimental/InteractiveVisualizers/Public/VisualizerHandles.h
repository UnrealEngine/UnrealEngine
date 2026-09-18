// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BoxTypes.h"
#include "CoreMinimal.h"
#include "FrameTypes.h"
#include "InputState.h"
#include "VisualizerInterfaces.h"

class FPrimitiveDrawInterface;
class IToolsContextQueriesAPI;
class IToolsContextRenderAPI;

struct FInputDeviceRay;

namespace UE::InteractiveVisualizers
{

/** Where one draggable point handle sits, in the visualized object's local space. */
struct FVisualizerHandle
{
	FVector LocalPosition = FVector::ZeroVector;

	/** Signed so dragging along it increases the driven property. */
	FVector OutwardAxisLocal = FVector::XAxisVector;

	/**
	 * Set to pick anywhere along the segment from LocalPosition instead of at a point. Such a handle is a
	 * shape the visualizer has already drawn, so DrawHandles leaves it alone and the visualizer gives its
	 * own hover feedback.
	 */
	TOptional<FVector> LocalEndPosition;

	/** False frees the drag to the screen plane, for a handle that rides a surface rather than a line. */
	bool bConstrainDragToOutwardAxis = true;
};

enum class EVisualizerHandleState : uint8
{
	Normal,
	Hovered,
	Selected
};

/** Shared by every handle guide, so trajectories read the same across visualizers. */
inline constexpr FColor VisualizerHandleGuideColor(140, 140, 140);

/** The default palette: white, hover yellow, selected orange. */
INTERACTIVEVISUALIZERS_API FColor GetVisualizerHandleColor(EVisualizerHandleState State);

/** How one handle looks in one state. Radii are logical pixels, scaled by the display's DPI when used. */
struct FVisualizerHandleStyle
{
	FColor Color = FColor::White;

	double LogicalRadius = 6.0;

	/**
	 * Pick radius, deliberately independent of LogicalRadius: restyling a handle smaller should not make it
	 * harder to click. Picking reads this from the Normal state, so a hit target never changes under hover.
	 */
	double HitLogicalRadius = 7.5;

	bool bDrawSelectionRing = true;
};

/** The shared style for a state: the default palette at the shared size. */
INTERACTIVEVISUALIZERS_API FVisualizerHandleStyle GetVisualizerHandleStyle(EVisualizerHandleState State);

/**
 * Draws a handle in the given style, plus a ring around it while selected.
 * Foreground, so handles stay visible where they overlap the shape they belong to.
 */
INTERACTIVEVISUALIZERS_API void DrawVisualizerHandle(
	FPrimitiveDrawInterface& PDI,
	IToolsContextRenderAPI& RenderAPI,
	const FVector& HandleWorld,
	EVisualizerHandleState State,
	const FVisualizerHandleStyle& Style);

/**
 * World radius a glyph of LogicalRadius spans at a point, so a custom shape can be drawn at the same
 * screen-constant size. Zero when the view is unavailable, which leaves nothing to scale against.
 */
INTERACTIVEVISUALIZERS_API double GetVisualizerHandleWorldRadius(IToolsContextRenderAPI& RenderAPI, const FVector& HandleWorld, double LogicalRadius);

/** The shared selection ring, so a custom shape keeps the same selection feedback as every other handle. */
INTERACTIVEVISUALIZERS_API void DrawVisualizerHandleSelectionRing(
	FPrimitiveDrawInterface& PDI,
	IToolsContextRenderAPI& RenderAPI,
	const FVector& HandleWorld,
	const FColor& Color,
	double LogicalRadius);

/** Angles are radians, measured from AxisU towards AxisV. */
INTERACTIVEVISUALIZERS_API void DrawDashedArc(
	FPrimitiveDrawInterface& PDI,
	const FVector& Center,
	const FVector& AxisU,
	const FVector& AxisV,
	double Radius,
	double MinAngle,
	double MaxAngle,
	const FColor& Color,
	double DashLength,
	uint8 DepthPriority);

/**
 * Analytic ray-vs-primitive against a handle drawn at the shared screen-space size
 */
INTERACTIVEVISUALIZERS_API FInputRayHit HitTestVisualizerHandleSphere(
	const FInputDeviceRay& Ray,
	const IToolsContextQueriesAPI* QueriesAPI,
	const FVector& HandleWorld,
	double HitLogicalRadius);
INTERACTIVEVISUALIZERS_API FInputRayHit HitTestVisualizerHandleSegment(
	const FInputDeviceRay& Ray,
	const IToolsContextQueriesAPI* QueriesAPI,
	const FVector& StartWorld,
	const FVector& EndWorld,
	double HitLogicalRadius);


struct FVisualizerHandlePickTarget
{
	TOptional<FVisualizerHandle> Placement;

	double HitLogicalRadius = 0.0;
};

/** Returns index of the handle the ray picks, or INDEX_NONE. A point handle beats a segment one whichever is nearer. */
INTERACTIVEVISUALIZERS_API int32 FindVisualizerHandleUnderRay(
	const FInputDeviceRay& Ray,
	const IToolsContextQueriesAPI* QueriesAPI,
	const FTransform& HandleToWorld,
	TArrayView<const FVisualizerHandlePickTarget> Targets,
	FInputRayHit& OutHit);

/**
 * ISelector over a fixed set of point handles
 */
template <typename HandleIdType>
class TVisualizerHandleSelector : public ISelector
{
public:
	virtual void DrawHandles(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI) const
	{
		const FTransform HandleToWorld = GetHandleToWorld();

		for (const HandleIdType Handle : GetHandleIds())
		{
			const TOptional<FVisualizerHandle> Placement = GetHandlePlacement(Handle);
			if (!Placement.IsSet())
			{
				continue;
			}

			DrawHandle(PDI, RenderAPI, HandleToWorld, Handle, Placement.GetValue(), GetHandleState(Handle));
		}
	}

	bool IsHandleEngaged(HandleIdType Handle) const
	{
		const HandleIdType Group = GetHandleGroupKey(Handle);

		// At most one handle is hovered and one selected, so the whole group folds without a scan.
		const auto IsGroupEngaged = [this, Group](const TOptional<HandleIdType>& Candidate)
		{
			return Candidate.IsSet() && GetHandleGroupKey(Candidate.GetValue()) == Group;
		};

		return IsGroupEngaged(HoveredHandle) || (bTransformActive && IsGroupEngaged(SelectedHandle));
	}

	//~ Begin ISelector Interface
	virtual void Clear() override
	{
		// bTransformActive belongs to its OnTransformBegin/OnTransformEnd bracket.
		SelectedHandle.Reset();
		HoveredHandle.Reset();
	}

	virtual bool HitTest(const FInputDeviceRay& ClickPos, const IToolsContextQueriesAPI* QueriesAPI) const override
	{
		TOptional<HandleIdType> HitHandle;
		return FindHandleUnderRay(ClickPos, QueriesAPI, HitHandle).bHit;
	}

	virtual bool HandleClick(const FInputDeviceRay& ClickPos, const IToolsContextQueriesAPI* QueriesAPI) override
	{
		TOptional<HandleIdType> ClickedHandle;
		FindHandleUnderRay(ClickPos, QueriesAPI, ClickedHandle);

		if (ClickedHandle.IsSet() && ActionHandleType(ClickedHandle.GetValue()) == EHandleActionType::Click)
		{
			OnActionHandleClicked(ClickedHandle.GetValue());
			return true;
		}

		SelectedHandle = ClickedHandle;
		return SelectedHandle.IsSet();
	}

	virtual bool HandleDelete() override
	{
		return false;
	}

	virtual bool HasSelection() const override
	{
		// Revalidated rather than merely set: an action handle can unplace the selected handle without
		// deselecting it, and EnumerateTransformTargets already drops an unplaced one.
		return GetSelectedHandlePlacement().IsSet();
	}

	virtual UE::Geometry::FFrame3d GetSelectionFrame() const override
	{
		if (const TOptional<FVisualizerHandle> Handle = GetSelectedHandlePlacement(); Handle.IsSet())
		{
			return UE::Geometry::FFrame3d(Handle->LocalPosition);
		}

		return UE::Geometry::FFrame3d();
	}

	virtual UE::Geometry::FAxisAlignedBox3d GetSelectionBounds() const override
	{
		if (const TOptional<FVisualizerHandle> Handle = GetSelectedHandlePlacement(); Handle.IsSet())
		{
			return UE::Geometry::FAxisAlignedBox3d(Handle->LocalPosition, Handle->LocalPosition);
		}

		return UE::Geometry::FAxisAlignedBox3d::Empty();
	}

	virtual FInputRayHit HoverHitTest(const FInputDeviceRay& Ray, const IToolsContextQueriesAPI* QueriesAPI) const override
	{
		TOptional<HandleIdType> HitHandle;
		return FindHandleUnderRay(Ray, QueriesAPI, HitHandle);
	}

	virtual void OnHoverUpdate(const FInputDeviceRay& Ray, const IToolsContextQueriesAPI* QueriesAPI) override
	{
		FindHandleUnderRay(Ray, QueriesAPI, HoveredHandle);
	}

	virtual void OnHoverExit() override
	{
		HoveredHandle.Reset();
	}

	virtual FInputRayHit DragHitTest(const FInputDeviceRay& Ray, const IToolsContextQueriesAPI* QueriesAPI) const override
	{
		TOptional<HandleIdType> Handle;
		const FInputRayHit Hit = FindHandleUnderRay(Ray, QueriesAPI, Handle);

		// Refusing the drag is what makes an action handle fire on click rather than on press.
		if (Handle.IsSet() && ActionHandleType(Handle.GetValue()) == EHandleActionType::Click)
		{
			return FInputRayHit();
		}

		return Hit;
	}

	virtual void OnTransformBegin() override
	{
		bTransformActive = true;
	}

	virtual void OnTransformEnd() override
	{
		bTransformActive = false;
	}

	virtual TOptional<FText> GetHoverToolTipText() const override
	{
		const TOptional<HandleIdType> Handle = bTransformActive ? SelectedHandle : HoveredHandle;

		return Handle.IsSet() ? GetHandleToolTipText(Handle.GetValue()) : TOptional<FText>();
	}

	virtual void EnumerateTransformTargets(TFunctionRef<void(const FTransformTarget&)> Callback) const override
	{
		if (!SelectedHandle.IsSet())
		{
			return;
		}

		const TOptional<FVisualizerHandle> Handle = GetHandlePlacement(SelectedHandle.GetValue());
		if (!Handle.IsSet())
		{
			return;
		}

		FTransformTarget Target
		{
			.MakeTransformer = [this, Id = SelectedHandle.GetValue(), Placement = Handle.GetValue()]() { return MakeHandleTransformer(Id, Placement); },
			.TargetFrame = UE::Geometry::FFrame3d(Handle->LocalPosition, FRotationMatrix::MakeFromX(Handle->OutwardAxisLocal).ToQuat()),
			.TargetBounds = UE::Geometry::FAxisAlignedBox3d(Handle->LocalPosition, Handle->LocalPosition),
			// The handle is the manipulator, so no gizmo widget is wanted.
			.GizmoSubElements = ETransformGizmoSubElements::None,
			.DragConstraintAxis = Handle->bConstrainDragToOutwardAxis
				? TOptional<FVector>(Handle->OutwardAxisLocal)
				: TOptional<FVector>()
		};

		Callback(Target);
	}
	//~ End ISelector Interface

protected:
	virtual TArrayView<const HandleIdType> GetHandleIds() const = 0;

	/** Unset when the handle cannot be placed right now, typically because the object has gone. */
	virtual TOptional<FVisualizerHandle> GetHandlePlacement(HandleIdType Handle) const = 0;

	/** Local to world for every handle position, usually the visualizer's own target transform. */
	virtual FTransform GetHandleToWorld() const = 0;

	virtual TSharedPtr<ITransformer> MakeHandleTransformer(HandleIdType Handle, const FVisualizerHandle& Placement) const = 0;

	/**
	 * Return the main handle of the group the Handle belongs
	 */
	virtual HandleIdType GetHandleGroupKey(HandleIdType Handle) const
	{
		return Handle;
	}


	/*
	* Describe handle action type: click or drag.
	* Click handle is never selected and never
	* begins a drag, so it also never reaches MakeHandleTransformer.
	*/
	enum class EHandleActionType
	{
		Click,
		Drag
	};

	virtual EHandleActionType ActionHandleType(HandleIdType Handle) const
	{
		return EHandleActionType::Drag;
	}

	/** Runs on a click of an action handle. Nothing wraps it, so open a transaction if it edits anything. */
	virtual void OnActionHandleClicked(HandleIdType Handle)
	{
	}

	/**
	 * Defaults to the shared style
	 */
	virtual FVisualizerHandleStyle GetHandleStyle(HandleIdType Handle, EVisualizerHandleState State) const
	{
		return GetVisualizerHandleStyle(State);
	}

	virtual TOptional<FText> GetHandleToolTipText(HandleIdType Handle) const
	{
		return TOptional<FText>();
	}

	/**
	 * Draws one handle with default shape. Apply defined style.
	 */
	virtual void DrawHandle(
		FPrimitiveDrawInterface& PDI,
		IToolsContextRenderAPI& RenderAPI,
		const FTransform& HandleToWorld,
		HandleIdType Handle,
		const FVisualizerHandle& Placement,
		EVisualizerHandleState State) const
	{
		if (Placement.LocalEndPosition.IsSet())
		{
			return;
		}

		DrawVisualizerHandle(PDI, RenderAPI, HandleToWorld.TransformPosition(Placement.LocalPosition), State, GetHandleStyle(Handle, State));
	}

	EVisualizerHandleState GetHandleState(HandleIdType Handle) const
	{
		if (SelectedHandle == Handle)
		{
			return EVisualizerHandleState::Selected;
		}

		return (HoveredHandle == Handle) ? EVisualizerHandleState::Hovered : EVisualizerHandleState::Normal;
	}

private:
	TOptional<FVisualizerHandle> GetSelectedHandlePlacement() const
	{
		return SelectedHandle.IsSet() ? GetHandlePlacement(SelectedHandle.GetValue()) : TOptional<FVisualizerHandle>();
	}

	/** OutHandle is unset when the ray misses every handle. */
	FInputRayHit FindHandleUnderRay(const FInputDeviceRay& Ray, const IToolsContextQueriesAPI* QueriesAPI, TOptional<HandleIdType>& OutHandle) const
	{
		OutHandle.Reset();

		const TArrayView<const HandleIdType> Handles = GetHandleIds();

		// Sized past the largest handle set in the tree, because picking runs twice per selector per mouse move.
		TArray<FVisualizerHandlePickTarget, TInlineAllocator<16>> Targets;
		Targets.Reserve(Handles.Num());

		for (const HandleIdType Handle : Handles)
		{
			// Normal, because a pick target that grew under the cursor would fight the point-beats-segment rule.
			Targets.Add(FVisualizerHandlePickTarget
			{
				.Placement = GetHandlePlacement(Handle),
				.HitLogicalRadius = GetHandleStyle(Handle, EVisualizerHandleState::Normal).HitLogicalRadius
			});
		}

		FInputRayHit Hit;
		const int32 HitIndex = FindVisualizerHandleUnderRay(Ray, QueriesAPI, GetHandleToWorld(), Targets, Hit);
		if (HitIndex != INDEX_NONE)
		{
			OutHandle = Handles[HitIndex];
		}

		return Hit;
	}

	TOptional<HandleIdType> SelectedHandle;
	TOptional<HandleIdType> HoveredHandle;

	bool bTransformActive = false;
};

} // namespace UE::InteractiveVisualizers

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "BoxTypes.h"
#include "CoreMinimal.h"
#include "FrameTypes.h"
#include "InputState.h"
#include "Concepts/CopyConstructible.h"
#include "Concepts/EqualityComparable.h"
#include "Containers/StaticArray.h"
#include "Math/RotationMatrix.h"
#include "Templates/Function.h"
#include "Templates/Models.h"
#include "VisualizerHandleGuides.h"
#include "VisualizerHandlePresets.h"
#include "VisualizerHandles.h"
#include "VisualizerInterfaces.h"

class FPrimitiveDrawInterface;
class IToolsContextQueriesAPI;
class IToolsContextRenderAPI;

struct FInputDeviceRay;

namespace UE::InteractiveVisualizers
{

/** Identity for a handle: need to be copyable and comparable */
template <typename T>
concept CVisualizerHandleId = CCopyConstructible<T> && TModels_V<CEqualityComparable, T>;

template <CVisualizerHandleId IdType>
struct TVisualizerHandleEntry
{
	IdType Id;
	FVisualizerHandlePreset Preset;

	/** Handles sharing a key hover and drag together. Unset stands alone. */
	TOptional<IdType> GroupKey;
};

template <CVisualizerHandleId IdType>
using TVisualizerHandleEntries = TArray<TVisualizerHandleEntry<IdType>, TInlineAllocator<16>>;

/** Identity for one of several handles driving the same value, such as a disk radius grabbed from four points of its perimeter. */
template <typename KindType>
struct TIndexedHandleId
{
	KindType Kind = {};

	/** Index into the axes the handles were appended for. */
	int8 Index = 0;

	bool operator==(const TIndexedHandleId&) const = default;
};

/** Creates two axes of a handle grabbed from either side of a shape. */
inline TStaticArray<FVector, 2> MakeMirroredHandleAxes(const FVector& AxisLocal)
{
	return TStaticArray<FVector, 2>{ AxisLocal, -AxisLocal };
}

/** Creates multiple distance handles for one property. One handle per OutwardAxesLocal, all grouped together. */
template <typename KindType>
void AppendDistanceHandles(
	KindType Kind,
	UE::Editor::DataStorage::RowHandle Row,
	const FVisualizerDistanceHandleParams& Params,
	TConstArrayView<FVector> OutwardAxesLocal,
	const FVisualizerScalarPropertyRef& Property,
	TVisualizerHandleEntries<TIndexedHandleId<KindType>>& OutEntries)
{
	const TIndexedHandleId<KindType> GroupKey{ Kind, 0 };

	for (int32 AxisIndex = 0; AxisIndex < OutwardAxesLocal.Num(); ++AxisIndex)
	{
		FVisualizerDistanceHandleParams AxisParams = Params;
		AxisParams.OutwardAxisLocal = OutwardAxesLocal[AxisIndex];

		OutEntries.Add(TVisualizerHandleEntry<TIndexedHandleId<KindType>>
		{
			.Id = { Kind, static_cast<int8>(AxisIndex) },
			.Preset = MakeDistanceHandle(Row, AxisParams, Property),
			.GroupKey = GroupKey
		});
	}
}

/** Creates multiple angle handles for one property. One handle per TowardsAxesLocal, all grouped together. */
template <typename KindType>
void AppendAngleHandles(
	KindType Kind,
	UE::Editor::DataStorage::RowHandle Row,
	const FVisualizerAngleHandleParams& Params,
	TConstArrayView<FVector> TowardsAxesLocal,
	const FVisualizerScalarPropertyRef& Property,
	TVisualizerHandleEntries<TIndexedHandleId<KindType>>& OutEntries)
{
	const TIndexedHandleId<KindType> GroupKey{ Kind, 0 };

	for (int32 AxisIndex = 0; AxisIndex < TowardsAxesLocal.Num(); ++AxisIndex)
	{
		FVisualizerAngleHandleParams AxisParams = Params;
		AxisParams.TowardsAxisLocal = TowardsAxesLocal[AxisIndex];

		OutEntries.Add(TVisualizerHandleEntry<TIndexedHandleId<KindType>>
		{
			.Id = { Kind, static_cast<int8>(AxisIndex) },
			.Preset = MakeAngleHandle(Row, AxisParams, Property),
			.GroupKey = GroupKey
		});
	}
}

/** The ISelector set implementation to be owned by a visualizer. */
template <CVisualizerHandleId IdType>
class TVisualizerHandleSet : public ISelector
{
public:
	using FEntry = TVisualizerHandleEntry<IdType>;
	using FEntries = TVisualizerHandleEntries<IdType>;
	using FDescribe = TUniqueFunction<void(FEntries& OutEntries)>;

	/**
	 * InDescribe fills in the handles. It runs on every draw, hit test, hover and selection call, often several
	 * times a frame, and its entries are discarded after each call, so it must only read current values and build presets.
	 */
	TVisualizerHandleSet(const IVisualizer& InOwner, FDescribe InDescribe)
		: Owner(InOwner)
		, Describe(MoveTemp(InDescribe))
	{
	}

	/** Composed with the global toggle. */
	void SetEnabledGate(TUniqueFunction<bool()> InGate)
	{
		EnabledGate = MoveTemp(InGate);
	}

	/** Replaces Owner.GetTargetLocalToWorld(). */
	void SetHandleToWorld(TUniqueFunction<FTransform()> InHandleToWorld)
	{
		HandleToWorld = MoveTemp(InHandleToWorld);
	}

	bool AreManipulatorsEnabled() const
	{
		return AreVisualizerManipulatorsEnabled() && (!EnabledGate || EnabledGate());
	}

	void DrawManipulators(FPrimitiveDrawInterface& PDI, IToolsContextRenderAPI& RenderAPI) const
	{
		const FEntries Entries = DescribeHandles();
		if (Entries.IsEmpty())
		{
			return;
		}

		const FTransform LocalToWorld = GetHandleToWorld();

		for (const FEntry& Entry : Entries)
		{
			if (IsHandleEngaged(Entries, Entry.Id))
			{
				DrawVisualizerHandleGuide(PDI, LocalToWorld, Entry.Preset.Guide);
			}
		}

		for (const FEntry& Entry : Entries)
		{
			const EVisualizerHandleState State = GetHandleState(Entry.Id);

			DrawVisualizerHandleGlyph(
				PDI,
				RenderAPI,
				LocalToWorld,
				Entry.Preset.Placement,
				Entry.Preset.Glyph,
				State,
				ResolveVisualizerHandleStyle(State, Entry.Preset.Style));
		}
	}

	/** Hovered, or transformed while a drag is running, itself or through its group. */
	bool IsHandleEngaged(const IdType& Handle) const
	{
		return IsHandleEngaged(DescribeHandles(), Handle);
	}

	EVisualizerHandleState GetHandleState(const IdType& Handle) const
	{
		if (SelectedHandle == Handle)
		{
			return EVisualizerHandleState::Selected;
		}

		return (HoveredHandle == Handle) ? EVisualizerHandleState::Hovered : EVisualizerHandleState::Normal;
	}

	/** State colour for a shape the visualizer draws itself. */
	FColor GetHandleColor(const IdType& Handle, const FColor& BaseColor) const
	{
		if (GetHandleState(Handle) == EVisualizerHandleState::Selected)
		{
			return GetVisualizerHandleColor(EVisualizerHandleState::Selected);
		}

		return IsHandleEngaged(Handle) ? GetVisualizerHandleColor(EVisualizerHandleState::Hovered) : BaseColor;
	}

	//~ Begin ISelector Interface
	virtual void Clear() override
	{
		SelectedHandle.Reset();
		HoveredHandle.Reset();
	}

	virtual bool HitTest(const FInputDeviceRay& ClickPos, const IToolsContextQueriesAPI* QueriesAPI) const override
	{
		TOptional<IdType> HitHandle;
		return FindHandleUnderRay(DescribeHandles(), ClickPos, QueriesAPI, HitHandle).bHit;
	}

	virtual bool HandleClick(const FInputDeviceRay& ClickPos, const IToolsContextQueriesAPI* QueriesAPI) override
	{
		const FEntries Entries = DescribeHandles();

		TOptional<IdType> ClickedHandle;
		FindHandleUnderRay(Entries, ClickPos, QueriesAPI, ClickedHandle);

		const FEntry* Entry = FindEntry(Entries, ClickedHandle);
		if (Entry != nullptr && Entry->Preset.Interaction != EVisualizerHandleInteraction::Drag)
		{
			if (Entry->Preset.Interaction == EVisualizerHandleInteraction::Click && Entry->Preset.OnClicked)
			{
				Entry->Preset.OnClicked();
			}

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
		const FEntries Entries = DescribeHandles();
		return MakeSelectedHandleTarget(Entries).IsSet() || MakeRaisedGizmoTarget(Entries).IsSet();
	}

	virtual UE::Geometry::FFrame3d GetSelectionFrame() const override
	{
		const FEntries Entries = DescribeHandles();

		if (const FEntry* Selected = FindEntry(Entries, SelectedHandle))
		{
			return UE::Geometry::FFrame3d(Selected->Preset.Placement.LocalPosition);
		}

		// Only while the gizmo is up, so the frame never reports a pivot for a selection that is not there.
		if (const TOptional<FVisualizerGizmoTarget> Gizmo = GetGizmoTarget(Entries, RaisedGizmoHandle); Gizmo.IsSet())
		{
			return UE::Geometry::FFrame3d(Gizmo->PivotLocal);
		}

		return UE::Geometry::FFrame3d();
	}

	virtual UE::Geometry::FAxisAlignedBox3d GetSelectionBounds() const override
	{
		const FEntries Entries = DescribeHandles();
		if (const FEntry* Selected = FindEntry(Entries, SelectedHandle))
		{
			const FVector& Position = Selected->Preset.Placement.LocalPosition;
			return UE::Geometry::FAxisAlignedBox3d(Position, Position);
		}

		return UE::Geometry::FAxisAlignedBox3d::Empty();
	}

	virtual FInputRayHit HoverHitTest(const FInputDeviceRay& Ray, const IToolsContextQueriesAPI* QueriesAPI) const override
	{
		const FEntries Entries = DescribeHandles();

		TOptional<IdType> HitHandle;
		const FInputRayHit HandleHit = FindHandleUnderRay(Entries, Ray, QueriesAPI, HitHandle);

		// The gizmo takes hover as soon as the cursor reaches it, so the latch is held by proximity to the pivot.
		FInputRayHit BoundsHit;
		if (const TOptional<FVisualizerGizmoTarget> Gizmo = GetGizmoTarget(Entries, RaisedGizmoHandle); Gizmo.IsSet())
		{
			BoundsHit = HitTestVisualizerHandleSphere(
				Ray,
				QueriesAPI,
				GetHandleToWorld().TransformPosition(Gizmo->PivotLocal),
				Gizmo->Appearance.HoverBoundsLogicalRadius);
		}

		if (!BoundsHit.bHit)
		{
			RaisedGizmoHandle.Reset();
		}

		if (HandleHit.bHit)
		{
			return HandleHit;
		}

		return BoundsHit;
	}

	virtual void OnHoverUpdate(const FInputDeviceRay& Ray, const IToolsContextQueriesAPI* QueriesAPI) override
	{
		const FEntries Entries = DescribeHandles();

		// A stale selection would hijack the gizmo gesture, so it only stands while no handle offers one.
		if (HasGizmoTargetHandle(Entries))
		{
			Clear();
		}

		FindHandleUnderRay(Entries, Ray, QueriesAPI, HoveredHandle);

		// The hovered handle raises its own gizmo, so each one pivots where it asks rather than where the first described one does.
		if (GetGizmoTarget(Entries, HoveredHandle).IsSet())
		{
			RaisedGizmoHandle = HoveredHandle;
		}
		else
		{
			// Reached through a group: the only way a handle raises a gizmo it does not own.
			for (const FEntry& Entry : Entries)
			{
				if (CanRaiseGizmo(Entry) && IsHandleEngaged(Entries, Entry.Id))
				{
					RaisedGizmoHandle = Entry.Id;
					break;
				}
			}
		}
	}

	/** Leaves the gizmo latch alone: this also fires as a gizmo drag captures the mouse, which still needs its target. */
	virtual void OnHoverExit() override
	{
		HoveredHandle.Reset();
	}

	/**
	 * Must not fall back to the base, which polls HoverHitTest: that is where the gizmo latch is dropped, and a
	 * press outside the pivot bounds would drop it before the drag it is about to begin could read it.
	 */
	virtual FInputRayHit DragHitTest(const FInputDeviceRay& Ray, const IToolsContextQueriesAPI* QueriesAPI) const override
	{
		const FEntries Entries = DescribeHandles();

		TOptional<IdType> HitHandle;
		const FInputRayHit Hit = FindHandleUnderRay(Entries, Ray, QueriesAPI, HitHandle);

		// Refusing the drag is what makes a click handle fire on click rather than on press.
		const FEntry* Entry = FindEntry(Entries, HitHandle);
		if (Entry != nullptr && Entry->Preset.Interaction != EVisualizerHandleInteraction::Drag)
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
		// Hover is dropped for the duration of a drag, so the transformed handle stands in for it.
		const TOptional<IdType> Handle = bTransformActive ? GetTransformedHandle() : HoveredHandle;

		const FEntries Entries = DescribeHandles();

		const FEntry* Entry = FindEntry(Entries, Handle);
		return Entry != nullptr ? Entry->Preset.ToolTip : TOptional<FText>();
	}

	virtual void EnumerateTransformTargets(TFunctionRef<void(const FTransformTarget&)> Callback) const override
	{
		const FEntries Entries = DescribeHandles();

		// A selected handle wins over the raised gizmo; a selector reporting two targets gets the full gizmo.
		TOptional<FTransformTarget> Target = MakeSelectedHandleTarget(Entries);
		if (!Target.IsSet())
		{
			Target = MakeRaisedGizmoTarget(Entries);
		}

		if (Target.IsSet())
		{
			Callback(Target.GetValue());
		}
	}
	//~ End ISelector Interface

private:
	/** Empty while disabled, which gates drawing and picking alike. */
	FEntries DescribeHandles() const
	{
		FEntries Entries;

		if (AreManipulatorsEnabled() && Describe)
		{
			Describe(Entries);
		}

		return Entries;
	}

	FTransform GetHandleToWorld() const
	{
		return HandleToWorld ? HandleToWorld() : Owner.GetTargetLocalToWorld();
	}

	static const FEntry* FindEntry(const FEntries& Entries, const TOptional<IdType>& Handle)
	{
		if (!Handle.IsSet())
		{
			return nullptr;
		}

		return Entries.FindByPredicate([&Handle](const FEntry& Entry) { return Entry.Id == Handle.GetValue(); });
	}

	static IdType GetGroupKey(const FEntries& Entries, const IdType& Handle)
	{
		const FEntry* Entry = FindEntry(Entries, Handle);
		return (Entry != nullptr && Entry->GroupKey.IsSet()) ? Entry->GroupKey.GetValue() : Handle;
	}

	bool IsHandleEngaged(const FEntries& Entries, const IdType& Handle) const
	{
		const IdType Group = GetGroupKey(Entries, Handle);

		const auto IsGroupEngaged = [&Entries, &Group](const TOptional<IdType>& Candidate)
		{
			return Candidate.IsSet() && GetGroupKey(Entries, Candidate.GetValue()) == Group;
		};

		return IsGroupEngaged(HoveredHandle) || (bTransformActive && IsGroupEngaged(GetTransformedHandle()));
	}

	/** A raised gizmo's handle is never selected, so its latch is all that names it during the drag. */
	const TOptional<IdType>& GetTransformedHandle() const
	{
		return SelectedHandle.IsSet() ? SelectedHandle : RaisedGizmoHandle;
	}

	/** The gizmo a grabbed handle drives: pinned to the handle, constrained to the axis it slides along. */
	TOptional<FTransformTarget> MakeSelectedHandleTarget(const FEntries& Entries) const
	{
		const FEntry* Selected = FindEntry(Entries, SelectedHandle);
		if (Selected == nullptr)
		{
			return {};
		}

		const FVisualizerHandle& Placement = Selected->Preset.Placement;

		return FTransformTarget
		{
			.MakeTransformer = [Binding = Selected->Preset.Binding]() { return MakeTransformerFromBinding(Binding); },
			.TargetFrame = UE::Geometry::FFrame3d(Placement.LocalPosition, FRotationMatrix::MakeFromX(Placement.OutwardAxisLocal).ToQuat()),
			.TargetBounds = UE::Geometry::FAxisAlignedBox3d(Placement.LocalPosition, Placement.LocalPosition),
			.GizmoSubElements = ETransformGizmoSubElements::None,
			.DragConstraintAxis = Placement.bConstrainDragToOutwardAxis
				? TOptional<FVector>(Placement.OutwardAxisLocal)
				: TOptional<FVector>()
		};
	}

	/** The gizmo a handle raises on hover, pivoted where the handle asks rather than on itself. */
	TOptional<FTransformTarget> MakeRaisedGizmoTarget(const FEntries& Entries) const
	{
		const FEntry* Raised = FindEntry(Entries, RaisedGizmoHandle);
		if (Raised == nullptr)
		{
			return {};
		}

		const ETransformGizmoSubElements SubElements = GetRaisedGizmoSubElements(*Raised);
		if (SubElements == ETransformGizmoSubElements::None)
		{
			return {};
		}

		const FVisualizerGizmoTarget& Gizmo = Raised->Preset.GizmoTarget.GetValue();
		const FQuat Frame = Gizmo.Appearance.FrameLocal.Get(FRotationMatrix::MakeFromX(Raised->Preset.Placement.OutwardAxisLocal).ToQuat());

		return FTransformTarget
		{
			.MakeTransformer = [Binding = Raised->Preset.Binding]() { return MakeTransformerFromBinding(Binding); },
			.TargetFrame = UE::Geometry::FFrame3d(Gizmo.PivotLocal, Frame),
			.TargetBounds = UE::Geometry::FAxisAlignedBox3d(Gizmo.PivotLocal, Gizmo.PivotLocal),
			.GizmoSubElements = SubElements,
			.DragConstraintAxis = TOptional<FVector>()
		};
	}

	/** None when the handle raises no gizmo, or only parts its binding cannot drive. */
	static ETransformGizmoSubElements GetRaisedGizmoSubElements(const FEntry& Entry)
	{
		if (!Entry.Preset.GizmoTarget.IsSet())
		{
			return ETransformGizmoSubElements::None;
		}

		const ETransformGizmoSubElements SupportedSubElements = GetSupportedGizmoSubElements(Entry.Preset.Binding);
		return Entry.Preset.GizmoTarget->Appearance.SubElements.Get(SupportedSubElements) & SupportedSubElements;
	}

	/** An empty gizmo shows nothing to grab, so it must not latch hover or stand in for a selection either. */
	static bool CanRaiseGizmo(const FEntry& Entry)
	{
		return GetRaisedGizmoSubElements(Entry) != ETransformGizmoSubElements::None;
	}

	static TOptional<FVisualizerGizmoTarget> GetGizmoTarget(const FEntries& Entries, const TOptional<IdType>& Handle)
	{
		const FEntry* Entry = FindEntry(Entries, Handle);
		return (Entry != nullptr && CanRaiseGizmo(*Entry)) ? Entry->Preset.GizmoTarget : TOptional<FVisualizerGizmoTarget>();
	}

	static bool HasGizmoTargetHandle(const FEntries& Entries)
	{
		return Entries.ContainsByPredicate([](const FEntry& Entry) { return CanRaiseGizmo(Entry); });
	}

	FInputRayHit FindHandleUnderRay(
		const FEntries& Entries,
		const FInputDeviceRay& Ray,
		const IToolsContextQueriesAPI* QueriesAPI,
		TOptional<IdType>& OutHandle) const
	{
		OutHandle.Reset();

		if (Entries.IsEmpty())
		{
			return FInputRayHit();
		}

		TArray<FVisualizerHandlePickTarget, TInlineAllocator<16>> Targets;
		Targets.Reserve(Entries.Num());

		for (const FEntry& Entry : Entries)
		{
			// Normal state, so a pick target never grows under the cursor.
			Targets.Add(FVisualizerHandlePickTarget
			{
				.Placement = Entry.Preset.Placement,
				.HitLogicalRadius = ResolveVisualizerHandleStyle(EVisualizerHandleState::Normal, Entry.Preset.Style).HitLogicalRadius
			});
		}

		FInputRayHit Hit;
		const int32 HitIndex = FindVisualizerHandleUnderRay(Ray, QueriesAPI, GetHandleToWorld(), Targets, Hit);
		if (HitIndex != INDEX_NONE)
		{
			OutHandle = Entries[HitIndex].Id;
		}

		return Hit;
	}

	const IVisualizer& Owner;
	FDescribe Describe;

	TUniqueFunction<bool()> EnabledGate;
	TUniqueFunction<FTransform()> HandleToWorld;

	TOptional<IdType> SelectedHandle;
	TOptional<IdType> HoveredHandle;

	bool bTransformActive = false;

	/** The handle whose gizmo is up: at most one, as the gizmo drives a single target. */
	mutable TOptional<IdType> RaisedGizmoHandle;
};

} // namespace UE::InteractiveVisualizers

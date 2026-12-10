// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/Handles.h"
#include "FrameTypes.h"
#include "VisualizerInterfaces.h"
#include "UObject/Object.h"
#include "UObject/UnrealType.h"
#include "VisualizerRowUtils.h"

namespace UE::InteractiveVisualizers
{

/**
 * Flag to mark an edit transient or final
 */
enum class EPropertyWritePhase : uint8
{
	Interactive,
	Committed,
};

/** The change type an editor listener expects from a write in this phase. */
inline EPropertyChangeType::Type ToPropertyChangeType(EPropertyWritePhase Phase)
{
	return (Phase == EPropertyWritePhase::Committed) ? EPropertyChangeType::ValueSet : EPropertyChangeType::Interactive;
}

/**
 * Machinery shared by transformers that drive a single property of a visualized object from a constrained
 * drag: pivot capture, offset accumulation and initial-value capture. Subclasses supply only how to read and
 * write the property and how a drag offset maps to a value.
 */
template <typename TObject, typename TValue>
class TPropertyTransformer : public ITransformer
{
public:
	explicit TPropertyTransformer(UE::Editor::DataStorage::RowHandle InRow)
		: Row(InRow)
	{
	}

	//~ Begin ITransformer Interface
	virtual void Begin(const FBeginParams& InParams) override final
	{
		Pivot = InParams.Pivot;
		AccumulatedLocalOffset = FVector::ZeroVector;
		AccumulatedGizmoRotation = FQuat::Identity;
		bAppliedTranslation = false;
		bAppliedRotation = false;
		InitialValue.Reset();

		TObject* Object = ResolveObject();
		if (Object == nullptr || !CanBeginEdit(*Object))
		{
			return;
		}

		InitialValue = ReadValue(*Object);

		// Capture the whole object before any write
		Object->Modify();
	}

	virtual void ApplyTranslation(const FVector& InTranslation) override final
	{
		if (!InitialValue.IsSet())
		{
			return;
		}

		AccumulatedLocalOffset += Pivot.FromFrameVector(InTranslation);
		bAppliedTranslation = true;

		if (TObject* Object = ResolveObject())
		{
			WriteValue(*Object, ComputeDraggedValue(*Object), EPropertyWritePhase::Interactive);
		}
	}

	virtual void ApplyRotation(const FQuat& InRotation) override final
	{
		if (!InitialValue.IsSet())
		{
			return;
		}

		// Kept in the gizmo's frame and converted once, because a rotation drag turns the gizmo.
		AccumulatedGizmoRotation = AccumulatedGizmoRotation * InRotation;
		bAppliedRotation = true;

		if (TObject* Object = ResolveObject())
		{
			// Derived from the value at drag start, so the mapping never compounds rounding.
			WriteValue(*Object, ComputeDraggedValue(*Object), EPropertyWritePhase::Interactive);
		}
	}

	virtual void ApplyScale(const FVector& InScale) override final {}

	virtual void End() override final
	{
		if (!InitialValue.IsSet())
		{
			return;
		}

		if (GetGestureDelta() == EGestureDelta::None)
		{
			return;
		}

		if (TObject* Object = ResolveObject())
		{
			WriteValue(*Object, ComputeDraggedValue(*Object), EPropertyWritePhase::Committed);
		}
	}
	//~ End ITransformer Interface

protected:
	/** Null once the object has gone. Safe to call every frame of a drag. */
	TObject* ResolveObject() const
	{
		return ResolveObjectFromRow<TObject>(Row);
	}

	/** Runs before the initial value is captured. Returning false abandons this transformer's edit, so  object is never modified. */
	virtual bool CanBeginEdit(TObject& Object) const
	{
		return true;
	}

	virtual TValue ReadValue(TObject& Object) const = 0;

	/** LocalOffset is the total drag offset, in the object's local space, since the gesture began. */
	virtual TValue MapOffsetToValue(TObject& Object, const TValue& InInitialValue, const FVector& LocalOffset) const = 0;

	/**
	 * LocalRotation is the total rotation, in the object's local space, since the gesture began.
	 */
	virtual TValue MapRotationToValue(TObject& Object, const TValue& InInitialValue, const FQuat& LocalRotation) const
	{
		return InInitialValue;
	}

	/** The value the gesture has reached, from the delta driving it. */
	TValue ComputeDraggedValue(TObject& Object) const
	{
		switch (GetGestureDelta())
		{
		case EGestureDelta::Translation:
			// Derived from the value at drag start, so the mapping never compounds rounding.
			return MapOffsetToValue(Object, InitialValue.GetValue(), AccumulatedLocalOffset);

		case EGestureDelta::Rotation:
			return MapRotationToValue(Object, InitialValue.GetValue(), GetAccumulatedLocalRotation());

		case EGestureDelta::None:
			return InitialValue.GetValue();
		}

		checkNoEntry();
		return InitialValue.GetValue();
	}

	/**
	 * Sole write path for the drag, so it is also where the property's own range is enforced. An
	 * implementation that cannot express Phase downstream may ignore it.
	 */
	virtual void WriteValue(TObject& Object, const TValue& Value, EPropertyWritePhase Phase) const = 0;

private:
	/** Which of the gizmo's deltas the gesture is driven by. */
	enum class EGestureDelta : uint8
	{
		None,
		Translation,
		Rotation
	};

	/**
	 * A rotation wins where a gesture has fed both, because the tool passes down every delta a gizmo produces
	 * and turning a ring about an offset pivot also translates the gizmo. Only the turn carries the intent.
	 */
	EGestureDelta GetGestureDelta() const
	{
		if (bAppliedRotation)
		{
			return EGestureDelta::Rotation;
		}

		if (bAppliedTranslation)
		{
			return EGestureDelta::Translation;
		}

		return EGestureDelta::None;
	}

	/** The accumulated rotation, carried from the gizmo's frame into the target's. */
	FQuat GetAccumulatedLocalRotation() const
	{
		// A rotation is an operator, so reaching the target's frame is a change of basis rather than the single
		// multiply a vector takes.
		const FQuat PivotRotation = static_cast<FQuat>(Pivot.Rotation);

		return PivotRotation * AccumulatedGizmoRotation * PivotRotation.Inverse();
	}

	const UE::Editor::DataStorage::RowHandle Row;

	UE::Geometry::FFrame3d Pivot;

	FVector AccumulatedLocalOffset = FVector::ZeroVector;

	/** In the gizmo's frame as Begin captured it, not the target's. ComputeDraggedValue converts it. */
	FQuat AccumulatedGizmoRotation = FQuat::Identity;

	bool bAppliedTranslation = false;

	bool bAppliedRotation = false;

	/** An unset means no edit is in flight. */
	TOptional<TValue> InitialValue;
};

} // namespace UE::InteractiveVisualizers

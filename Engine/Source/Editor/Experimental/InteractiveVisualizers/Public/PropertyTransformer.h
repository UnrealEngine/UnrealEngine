// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "DataStorage/Handles.h"
#include "FrameTypes.h"
#include "VisualizerInterfaces.h"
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
 * drag: pivot capture, offset accumulation, initial-value capture, and restore on cancel. Subclasses supply
 * only how to read and write the property and how a drag offset maps to a value.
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
		bAppliedTranslation = false;
		InitialValue.Reset();

		TObject* Object = ResolveObject();
		if (Object == nullptr || !CanBeginEdit(*Object))
		{
			return;
		}

		InitialValue = ReadValue(*Object);
		OnEditBegin(*Object);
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
			// Derived from the value at drag start, so the mapping never compounds rounding.
			WriteValue(*Object, MapOffsetToValue(*Object, InitialValue.GetValue(), AccumulatedLocalOffset), EPropertyWritePhase::Interactive);
		}
	}

	virtual void ApplyRotation(const FQuat& InRotation) override final {}
	virtual void ApplyScale(const FVector& InScale) override final {}

	virtual void End(IToolsContextTransactionsAPI* TransactionsAPI) override final
	{
		if (!InitialValue.IsSet())
		{
			return;
		}

		if (bAppliedTranslation)
		{
			if (TObject* Object = ResolveObject())
			{
				WriteValue(*Object, MapOffsetToValue(*Object, InitialValue.GetValue(), AccumulatedLocalOffset), EPropertyWritePhase::Committed);
			}
		}

		OnEditEnd(/* bCancelled = */ false);
	}

	virtual void Cancel() override final
	{
		if (!InitialValue.IsSet())
		{
			return;
		}

		// As in End: a press that never dragged wrote nothing, so there is nothing to put back.
		if (bAppliedTranslation)
		{
			if (TObject* Object = ResolveObject())
			{
				RestoreInitialValue(*Object, InitialValue.GetValue());
			}
		}

		OnEditEnd(/* bCancelled = */ true);
	}
	//~ End ITransformer Interface

protected:
	/** Null once the object has gone. Safe to call every frame of a drag. */
	TObject* ResolveObject() const
	{
		return ResolveObjectFromRow<TObject>(Row);
	}

	/**
	 * Runs before the initial value is captured. Returning false abandons the gesture, so nothing is written
	 * and OnEditBegin never runs.
	 */
	virtual bool CanBeginEdit(TObject& Object) const
	{
		return true;
	}

	virtual TValue ReadValue(TObject& Object) const = 0;

	/** LocalOffset is the total drag offset, in the object's local space, since the gesture began. */
	virtual TValue MapOffsetToValue(TObject& Object, const TValue& InInitialValue, const FVector& LocalOffset) const = 0;

	/**
	 * Sole write path for the drag, so it is also where the property's own range is enforced. An
	 * implementation that cannot express Phase downstream may ignore it.
	 */
	virtual void WriteValue(TObject& Object, const TValue& Value, EPropertyWritePhase Phase) const = 0;

	/**
	 * Puts the property back as Begin found it. Overridden where the captured value cannot express the
	 * original state, the way no double expresses an optional holding nothing.
	 */
	virtual void RestoreInitialValue(TObject& Object, const TValue& Value) const
	{
		// The restore is the gesture's last write, so it is a completed one.
		WriteValue(Object, Value, EPropertyWritePhase::Committed);
	}

	/** Not called if the object has gone. */
	virtual void OnEditBegin(TObject& Object) {}

	/** Always paired with a preceding OnEditBegin, whether the drag was committed or cancelled. */
	virtual void OnEditEnd(bool bCancelled) {}

private:
	const UE::Editor::DataStorage::RowHandle Row;

	UE::Geometry::FFrame3d Pivot;

	FVector AccumulatedLocalOffset = FVector::ZeroVector;

	bool bAppliedTranslation = false;

	/** An unset means no edit is in flight. */
	TOptional<TValue> InitialValue;
};

} // namespace UE::InteractiveVisualizers

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ComponentVisualizers/VersePropertyAccessors.h"
#include "ComponentVisualizers/VerseTransactedTransformer.h"
#include "CoreMinimal.h"
#include "DataStorage/Handles.h"
#include "PropertyTransformer.h"

namespace UE::InteractiveVisualizers::Entity
{

/**
 * Base for transformers that drag a single scalar property of a verse component. Owns the property accessor
 * and the range; subclasses supply the label and the offset-to-value geometry.
 */
template <typename TComponent>
class TVerseScalarTransformer : public TVerseTransactedTransformer<TComponent, double>
{
public:
	/** VersePropertyName is the verse-side spelling, e.g. TEXT("_AttenuationRadius"). */
	TVerseScalarTransformer(UE::Editor::DataStorage::RowHandle InRow, FStringView VersePropertyName)
		: TVerseTransactedTransformer<TComponent, double>(InRow)
		, Property(VersePropertyName)
	{
	}

protected:
	/** Evaluated per write, not captured at drag start, so a limit may depend on the component's state. */
	virtual double GetMinValue(TComponent& Component) const = 0;
	virtual double GetMaxValue(TComponent& Component) const = 0;

	/** Value a drag starts from when an optional property holds none. */
	virtual double GetValueWhenUnset(TComponent& Component) const
	{
		return GetMinValue(Component);
	}

private:
	virtual bool CanBeginEdit(TComponent& Component) const override final
	{
		bInitialValueWasUnset = !Property.Read(Component).IsSet();

		// Nothing to drive, so the gesture would only leave an empty undo entry behind.
		return Property.IsResolved(Component);
	}

	virtual double ReadValue(TComponent& Component) const override final
	{
		return Property.Read(Component).Get(GetValueWhenUnset(Component));
	}

	virtual void RestoreInitialValue(TComponent& Component, const double& Value) const override final
	{
		// GetValueWhenUnset stood in for "holds nothing", which no double can express on the way back.
		if (bInitialValueWasUnset
			&& Property.WriteUnset(Component, UE::InteractiveVisualizers::ToPropertyChangeType(EPropertyWritePhase::Committed)))
		{
			return;
		}

		WriteValue(Component, Value, EPropertyWritePhase::Committed);
	}

	virtual void WriteValue(TComponent& Component, const double& Value, EPropertyWritePhase Phase) const override final
	{
		Property.Write(Component, FMath::Clamp(Value, GetMinValue(Component), GetMaxValue(Component)),
			UE::InteractiveVisualizers::ToPropertyChangeType(Phase));
	}

	const FVerseScalarAccessor Property;

	mutable bool bInitialValueWasUnset = false;
};

} // namespace UE::InteractiveVisualizers::Entity

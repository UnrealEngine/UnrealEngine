// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ComponentVisualizers/VersePropertyAccessors.h"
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
class TVerseScalarTransformer : public UE::InteractiveVisualizers::TPropertyTransformer<TComponent, double>
{
public:
	/** VersePropertyName is the verse-side spelling, e.g. TEXT("_AttenuationRadius"). */
	TVerseScalarTransformer(UE::Editor::DataStorage::RowHandle InRow, FStringView VersePropertyName)
		: UE::InteractiveVisualizers::TPropertyTransformer<TComponent, double>(InRow)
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
		// Check the property exists
		return Property.IsResolved(Component);
	}

	virtual double ReadValue(TComponent& Component) const override final
	{
		return Property.Read(Component).Get(GetValueWhenUnset(Component));
	}

	virtual void WriteValue(TComponent& Component, const double& Value, EPropertyWritePhase Phase) const override final
	{
		Property.Write(Component, FMath::Clamp(Value, GetMinValue(Component), GetMaxValue(Component)),
			UE::InteractiveVisualizers::ToPropertyChangeType(Phase));
	}

	const FVerseScalarAccessor Property;
};

} // namespace UE::InteractiveVisualizers::Entity

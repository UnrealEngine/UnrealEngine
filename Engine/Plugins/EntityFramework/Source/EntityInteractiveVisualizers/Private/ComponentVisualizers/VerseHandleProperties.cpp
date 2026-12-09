// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ComponentVisualizers/VerseHandleProperties.h"

#include "ComponentVisualizers/VersePropertyAccessors.h"

namespace UE::InteractiveVisualizers::Entity
{

FVisualizerScalarPropertyRef MakeVerseScalarProperty(FStringView VersePropertyName, const FVerseDragRange& Range, const FText& TransactionLabel)
{
	const FVerseScalarAccessor Accessor(VersePropertyName);

	TSharedRef<FVisualizerScalarProperty> Property = MakeShared<FVisualizerScalarProperty>();
	Property->TransactionLabel = TransactionLabel;
	Property->ValueWhenUnset = Range.ValueWhenUnset;
	Property->IsResolved = [Accessor](UObject& Object) { return Accessor.IsResolved(Object); };
	Property->Read = [Accessor](UObject& Object) { return Accessor.Read(Object); };
	Property->Write = [Accessor](UObject& Object, double Value, EPropertyWritePhase Phase) { Accessor.Write(Object, Value, ToPropertyChangeType(Phase)); };

	// Left unbound where the range declares no limit, which is what leaves that end of the drag unbounded.
	if (Range.GetMinValue)
	{
		Property->GetMinValue = Range.GetMinValue;
	}
	else if (Range.MinValue.IsSet())
	{
		Property->GetMinValue = [MinValue = Range.MinValue.GetValue()](UObject&) { return MinValue; };
	}

	if (Range.GetMaxValue)
	{
		Property->GetMaxValue = Range.GetMaxValue;
	}
	else if (Range.MaxValue.IsSet())
	{
		Property->GetMaxValue = [MaxValue = Range.MaxValue.GetValue()](UObject&) { return MaxValue; };
	}

	Property->ToDisplay = Range.ToDisplay;
	Property->FromDisplay = Range.FromDisplay;

	return Property;
}

FVisualizerDirectionPropertyRef MakeVerseDirectionProperty(
	FStringView VersePropertyName,
	const FVector& DefaultDirection,
	const FText& TransactionLabel,
	EVerseVectorConvention Convention)
{
	const FVerseVectorAccessor Accessor(VersePropertyName, Convention);

	TSharedRef<FVisualizerDirectionProperty> Property = MakeShared<FVisualizerDirectionProperty>();
	Property->TransactionLabel = TransactionLabel;
	Property->DefaultDirection = DefaultDirection;
	Property->IsResolved = [Accessor](UObject& Object) { return Accessor.IsResolved(Object); };
	Property->Read = [Accessor](UObject& Object) { return Accessor.Read(Object); };
	Property->Write = [Accessor](UObject& Object, const FVector& Value, EPropertyWritePhase Phase) { Accessor.Write(Object, Value, ToPropertyChangeType(Phase)); };

	return Property;
}

FVisualizerPositionPropertyRef MakeVersePositionProperty(
	FStringView VersePropertyName,
	double ValuePerUnitOffset,
	const FVector& DefaultPosition,
	const FText& TransactionLabel)
{
	const FVerseVectorAccessor Accessor(VersePropertyName);

	TSharedRef<FVisualizerPositionProperty> Property = MakeShared<FVisualizerPositionProperty>();
	Property->TransactionLabel = TransactionLabel;
	Property->ValuePerUnitOffset = ValuePerUnitOffset;
	Property->DefaultPosition = DefaultPosition;
	Property->IsResolved = [Accessor](UObject& Object) { return Accessor.IsResolved(Object); };
	Property->Read = [Accessor](UObject& Object) { return Accessor.Read(Object); };
	Property->Write = [Accessor](UObject& Object, const FVector& Value, EPropertyWritePhase Phase) { Accessor.Write(Object, Value, ToPropertyChangeType(Phase)); };

	return Property;
}

FVisualizerFlagPropertyRef MakeVerseFlagProperty(FStringView VersePropertyName, bool bValueWhenUnset, const FText& TransactionLabel)
{
	const FVerseBoolAccessor Accessor(VersePropertyName);

	TSharedRef<FVisualizerFlagProperty> Property = MakeShared<FVisualizerFlagProperty>();
	Property->TransactionLabel = TransactionLabel;
	Property->bValueWhenUnset = bValueWhenUnset;
	Property->IsResolved = [Accessor](UObject& Object) { return Accessor.IsResolved(Object); };
	Property->Read = [Accessor](UObject& Object) { return Accessor.Read(Object); };
	Property->Write = [Accessor](UObject& Object, bool bNewValue) { return Accessor.Write(Object, bNewValue, EPropertyChangeType::ValueSet); };

	return Property;
}

FVisualizerIntPropertyRef MakeVerseIntProperty(
	FStringView VersePropertyName,
	int64 ValueCount,
	int64 ValueWhenUnset,
	const FText& TransactionLabel)
{
	const FVerseIntegerAccessor Accessor(VersePropertyName);

	TSharedRef<FVisualizerIntProperty> Property = MakeShared<FVisualizerIntProperty>();
	Property->TransactionLabel = TransactionLabel;
	Property->ValueWhenUnset = ValueWhenUnset;
	Property->GetMinValue = [](UObject&) { return static_cast<int64>(0); };
	Property->GetMaxValue = [ValueCount](UObject&) { return ValueCount - 1; };
	Property->IsResolved = [Accessor](UObject& Object) { return Accessor.IsResolved(Object); };
	Property->Read = [Accessor](UObject& Object) { return Accessor.Read(Object); };
	Property->Write = [Accessor](UObject& Object, int64 NewValue, EPropertyWritePhase Phase) { return Accessor.Write(Object, NewValue, ToPropertyChangeType(Phase)); };

	return Property;
}

} // namespace UE::InteractiveVisualizers::Entity

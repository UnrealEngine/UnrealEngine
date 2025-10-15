// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/Attributes/Transformers/Transformer.h"

namespace UE::UAF
{
	FAttributeValueTransformerList::FAttributeValueTransformerList() = default;

	FAttributeValueTransformerList::FAttributeValueTransformerList(FName InTransformerName)
		: TransformerName(InTransformerName)
	{
	}

	bool FAttributeValueTransformerList::AddTransformer(UScriptStruct* ValueType, FRawTransformerFunc TransformerFunc)
	{
		const int32 EntryIndex = Algo::LowerBound(ValueTypes, ValueType);
		if (EntryIndex < ValueTypes.Num() && ValueTypes[EntryIndex] == ValueType)
		{
			// A transformer for this value type has already been registered
			return false;
		}

		ValueTypes.Insert(ValueType, EntryIndex);
		Transformers.Insert(TransformerFunc, EntryIndex);

		return true;
	}
}

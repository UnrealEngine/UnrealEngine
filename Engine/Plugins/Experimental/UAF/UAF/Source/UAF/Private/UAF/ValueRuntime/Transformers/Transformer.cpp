// Copyright Epic Games, Inc. All Rights Reserved.

#include "UAF/ValueRuntime/Transformers/Transformer.h"

namespace UE::UAF
{
	FAttributeValueTransformerList::FAttributeValueTransformerList() = default;

	FAttributeValueTransformerList::FAttributeValueTransformerList(FName InTransformerName)
		: TransformerName(InTransformerName)
	{
	}

	FName FAttributeValueTransformerList::GetTransformerName() const
	{
		return TransformerName;
	}

	bool FAttributeValueTransformerList::AddSetMapTransformer(UScriptStruct* ValueType, FRawTransformerFunc TransformerFunc)
	{
		const int32 EntryIndex = Algo::LowerBound(MakeArrayView(ValueTypes.GetData(), NumSetMapTransformers()), ValueType);
		if (EntryIndex < ValueTypes.Num() && ValueTypes[EntryIndex] == ValueType)
		{
			// A transformer for this value type has already been registered
			return false;
		}

		ValueTypes.Insert(ValueType, EntryIndex);
		Transformers.Insert(TransformerFunc, EntryIndex);
		SetMapTransformerCount++;

		return true;
	}

	bool FAttributeValueTransformerList::AddMapTransformer(UScriptStruct* ValueType, FRawTransformerFunc TransformerFunc)
	{
		const int32 NumSetMapEntries = NumSetMapTransformers();
		const int32 NumMapEntries = NumMapTransformers();

		const int32 PerContainerEntryIndex = Algo::LowerBound(MakeArrayView(ValueTypes.GetData() + NumSetMapEntries, NumMapEntries), ValueType);

		// Fixup our index
		const int32 EntryIndex = PerContainerEntryIndex + NumSetMapEntries;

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

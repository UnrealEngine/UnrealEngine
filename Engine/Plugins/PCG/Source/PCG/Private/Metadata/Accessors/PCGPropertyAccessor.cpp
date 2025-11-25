// Copyright Epic Games, Inc. All Rights Reserved.

#include "Metadata/Accessors/PCGPropertyAccessor.h"

#include "UObject/EnumProperty.h"

IPCGPropertyChain::IPCGPropertyChain(const FProperty* Property, TArray<const FProperty*>&& ExtraProperties)
	: PropertyChain(std::move(ExtraProperties))
{
	// Fix property chain
	if (PropertyChain.IsEmpty() || PropertyChain.Last() != Property)
	{
		PropertyChain.Add(Property);
	}
}

const UStruct* IPCGPropertyChain::GetTopPropertyStruct() const
{
	if (!PropertyChain.IsEmpty() && PropertyChain[0])
	{
		return PropertyChain[0]->GetOwnerStruct();
	}
	else
	{
		return nullptr;
	}
}

FPCGEnumPropertyAccessor::FPCGEnumPropertyAccessor(const FEnumProperty* InProperty, TArray<const FProperty*>&& ExtraProperties)
	: Super(/*bInReadOnly=*/ false)
	, IPCGPropertyChain(InProperty, std::move(ExtraProperties))
	, Property(InProperty)
{
	check(Property);

	const UEnum* Enum = Property->GetEnum();
	bHasMaxValue = Enum && Enum->ContainsExistingMax();
	EnumMaxValue = bHasMaxValue ? Enum->GetMaxEnumValue() : -1;
}


bool FPCGEnumPropertyAccessor::GetRangeImpl(TArrayView<int64> OutValues, int32 Index, const IPCGAttributeAccessorKeys& Keys) const
{
	return PCGPropertyAccessor::IterateGet(GetPropertyChain(), OutValues, Index, Keys, [this](const void* PropertyAddressData) -> Type
	{
		return Property->GetUnderlyingProperty()->GetSignedIntPropertyValue(PropertyAddressData);
	});
}

bool FPCGEnumPropertyAccessor::SetRangeImpl(TArrayView<const int64> InValues, int32 Index, IPCGAttributeAccessorKeys& Keys, EPCGAttributeAccessorFlags)
{
	bool bWriteOK = true;
	const UEnum* Enum = Property->GetEnum();

	const bool bIterateOK = PCGPropertyAccessor::IterateSet(GetPropertyChain(), InValues, Index, Keys, [this, &bWriteOK, Enum](void* PropertyAddressData, const int64& Value) -> void
	{
		if (Enum && (!Enum->IsValidEnumValue(Value) || (bHasMaxValue && Value == EnumMaxValue)))
		{
			UE_LOG(LogPCG, Error, TEXT("[FPCGEnumPropertyAccessor::SetRange] Try to write into an Enum \"%s\" a value \"%lld\" that is not a valid value for this enum."), *Enum->GetName(), Value);
			bWriteOK = false;
			return;
		}
		
		Property->GetUnderlyingProperty()->SetIntPropertyValue(PropertyAddressData, Value);
	});

	return bIterateOK && bWriteOK;
}
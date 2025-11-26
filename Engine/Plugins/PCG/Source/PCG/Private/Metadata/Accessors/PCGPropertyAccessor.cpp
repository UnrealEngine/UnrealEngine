// Copyright Epic Games, Inc. All Rights Reserved.

#include "Metadata/Accessors/PCGPropertyAccessor.h"

#include "UObject/EnumProperty.h"

#define LOCTEXT_NAMESPACE "PCGPropertyAccessor"

namespace PCGPropertyAccessor
{
	void LogErrorForInvalidObjectWrite(const UClass* PropertyClass, const UClass* ObjectClass, const FSoftObjectPath& Value)
	{
#if !NO_LOGGING
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("ObjectSetRangeError", "[FPCGPropertyObjectPtrAccessor::SetRange] Tried to write into an Object property of class \"{0}\" with an object of class \"{1}\" ({2}). This is invalid."),
			FText::FromString(PropertyClass->GetName()),
			FText::FromString(ObjectClass->GetName()),
			FText::FromString(Value.ToString())));
#endif // !NO_LOGGING
	}

	void LogErrorForInvalidClassWrite(const UClass* MetaClass, const UClass* ObjectMetaClass, const FSoftClassPath& Value)
	{
#if !NO_LOGGING
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("ClassSetRangeError", "[FPCGPropertyObjectPtrAccessor::SetRange] Tried to write into an Class property of metaclass \"{0}\" with a class of metaclass \"{1}\" ({2}). This is invalid."),
			FText::FromString(MetaClass->GetName()),
			FText::FromString(ObjectMetaClass->GetName()),
			FText::FromString(Value.ToString())));
#endif // !NO_LOGGING
	}
	
	void LogErrorForInvalidEnumWrite(const UEnum* Enum, const int64 Value)
	{
#if !NO_LOGGING
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("EnumSetRangeError", "[FPCGEnumPropertyAccessor::SetRange] Tried to write into an Enum \"{0}\" a value \"{1}\" that is not a valid value for this enum."),
			FText::FromString(Enum->GetName()),
			Value));
#endif // !NO_LOGGING
	}
}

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
			PCGPropertyAccessor::LogErrorForInvalidEnumWrite(Enum, Value);
			bWriteOK = false;
			return;
		}
		
		Property->GetUnderlyingProperty()->SetIntPropertyValue(PropertyAddressData, Value);
	});

	return bIterateOK && bWriteOK;
}

#undef LOCTEXT_NAMESPACE
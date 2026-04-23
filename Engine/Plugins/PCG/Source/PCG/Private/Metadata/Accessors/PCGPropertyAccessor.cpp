// Copyright Epic Games, Inc. All Rights Reserved.

#include "Metadata/Accessors/PCGPropertyAccessor.h"

#include "Metadata/PCGMetadataAttribute.h"
#include "UObject/EnumProperty.h"

#define LOCTEXT_NAMESPACE "PCGPropertyAccessor"

namespace PCGPropertyAccessor
{
	void LogErrorNotGameThread(const FSoftObjectPath& Value)
	{
#if !NO_LOGGING
		PCGLog::LogErrorOnGraph(FText::Format(
			LOCTEXT("NotGameThread", "[FPCGPropertyObjectPtrAccessor::SetRange] Tried to write '{0}' into an Object property, but it wasn't loaded and it is not on the game thread. We can't load objects outside of the game thread."),
			FText::FromString(Value.ToString())));
#endif // !NO_LOGGING
	}
	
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

FPCGPropertyGenericAccessor::FPCGPropertyGenericAccessor(const FProperty* InProperty, TArray<const FProperty*>&& ExtraProperties)
	: Super(/*bInReadOnly=*/ false, static_cast<int16>(EPCGMetadataTypes::Unknown))
	, IPCGPropertyChain(InProperty, std::move(ExtraProperties))
	, Property(InProperty)
{
	check(Property);
	UnderlyingDesc = FPCGMetadataAttributeDesc::CreateFromProperty(InProperty);
	UnderlyingType = static_cast<int16>(UnderlyingDesc.ValueType);
}

bool FPCGPropertyGenericAccessor::GetRangeVirtual(PCG::Private::FOutValues OutValues, int32 Count, int32 Index, const IPCGAttributeAccessorKeys& Keys) const
{
	TArray<const void*, TInlineAllocator<256>> ContainerKeys;
	PCGPropertyAccessor::GetContainerKeys(Index, Count, Keys, ContainerKeys);
	if (ContainerKeys.IsEmpty())
	{
		return false;
	}

	// Update the addresses of all. We want to ignore the last property to call the getter on the container if it is a single value and it cannot be memcopied.
	const bool bDataCanBeMemcpy = Property->HasAnyPropertyFlags(CPF_IsPlainOldData) && !Property->HasGetter();
	const bool bShouldOperateOnContainer = OutValues.IsType<PCG::Private::FOutValuesByValue>() && !bDataCanBeMemcpy;
	PCGPropertyAccessor::AddressOffset<const void*>(GetPropertyChain(), ContainerKeys, /*bIgnoreLastProperty=*/bShouldOperateOnContainer);
	
	return Visit([this, Count, &ContainerKeys, bDataCanBeMemcpy](auto&& OutValues) -> bool
	{
		using T = std::decay_t<decltype(OutValues)>;
		if constexpr (std::is_same_v<T, PCG::Private::FOutValuesByValue> || std::is_same_v<T, PCG::Private::FOutValuesByPtr>)
		{
			if (!UnderlyingDesc.IsSingleValue())
			{
				return false;
			}
			
			if constexpr(std::is_same_v<T, PCG::Private::FOutValuesByValue>)
			{
				uint8* RawOutValues = static_cast<uint8*>(OutValues.OutValues);
				const int32 StructSize = Property->GetElementSize();
				
				if (bDataCanBeMemcpy)
				{
					for (int32 i = 0; i < Count; ++i)
					{
						FMemory::Memcpy(RawOutValues + i * StructSize, ContainerKeys[i], StructSize);
					}
				}
				else
				{
					for (int32 i = 0; i < Count; ++i)
					{
						Property->GetValue_InContainer(ContainerKeys[i], RawOutValues + i * StructSize);
					}
				}
			}
			else // if constexpr (std::is_same_v<T, PCG::Private::FOutValuesByPtr>)
			{
				FMemory::Memcpy(OutValues.OutValues.GetData(), ContainerKeys.GetData(), sizeof(const void*) * Count);
			}

			return true;
		}
		else if constexpr (std::is_same_v<T, PCG::Private::FOutValuesAsArray>)
		{
			if (!UnderlyingDesc.IsArray())
			{
				return false;
			}
			
			const FArrayProperty* ArrayProperty = CastFieldChecked<const FArrayProperty>(Property);
			for (int32 i = 0; i < Count; ++i)
			{
				FScriptArrayHelper Helper(ArrayProperty, ContainerKeys[i]);
				OutValues.OutValues[i] = {Helper.GetRawPtr(), Helper.Num()};
			}
			
			return true;
		}
		else if constexpr (std::is_same_v<T, PCG::Private::FOutValuesAsSet>)
		{
			if (!UnderlyingDesc.IsSet())
			{
				return false;
			}
			
			for (int32 i = 0; i < Count; ++i)
			{
				new (OutValues.OutValues[i]) FScriptSetHelper(CastFieldChecked<const FSetProperty>(Property), ContainerKeys[i]);
			}
			
			return true;
		}
		else if constexpr (std::is_same_v<T, PCG::Private::FOutValuesAsMap>)
		{
			if (!UnderlyingDesc.IsMap())
			{
				return false;
			}
			
			for (int32 i = 0; i < Count; ++i)
			{
				new (OutValues.OutValues[i]) FScriptMapHelper(CastFieldChecked<const FMapProperty>(Property), ContainerKeys[i]);
			}
			
			return true;
		}
		else
		{
			static_assert(!std::is_same_v<T, T>, "Missing case in the visit");
			return false;
		}
	}, OutValues);
}

bool FPCGPropertyGenericAccessor::SetRangeVirtual(PCG::Private::FInValues InValues, int32 Count, int32 Index, IPCGAttributeAccessorKeys& Keys, EPCGAttributeAccessorFlags Flags)
{
	TArray<void*, TInlineAllocator<256>> ContainerKeys;
	PCGPropertyAccessor::GetContainerKeys(Index, Count, Keys, ContainerKeys);
	if (ContainerKeys.IsEmpty())
	{
		return false;
	}

	// Update the addresses of all. We want to ignore the last property to call the setter on the container if it is a single value and it can not be memcopied.
	const bool bDataCanBeMemcpy = Property->HasAnyPropertyFlags(CPF_IsPlainOldData) && !Property->HasSetter();
	const bool bShouldOperateOnContainer = InValues.IsType<PCG::Private::FInValuesByValue>() && !bDataCanBeMemcpy;
	PCGPropertyAccessor::AddressOffset<void*>(GetPropertyChain(), ContainerKeys, /*bIgnoreLastProperty=*/bShouldOperateOnContainer);
	
	return Visit([this, Count, &ContainerKeys, bDataCanBeMemcpy](auto&& InValues) -> bool
	{
		using T = std::decay_t<decltype(InValues)>;
		if constexpr (std::is_same_v<T, PCG::Private::FInValuesByValue>)
		{
			if (!UnderlyingDesc.IsSingleValue())
			{
				return false;
			}
			
			const uint8* RawInValues = static_cast<const uint8*>(InValues.InValues);
			const int32 StructSize = Property->GetElementSize();
			
			if (bDataCanBeMemcpy)
			{
				for (int32 i = 0; i < Count; ++i)
				{
					FMemory::Memcpy(ContainerKeys[i], RawInValues + i * StructSize, StructSize);
				}
			}
			else
			{
				for (int32 i = 0; i < Count; ++i)
				{
					Property->SetValue_InContainer(ContainerKeys[i], RawInValues + i * StructSize);
				}
			}

			return true;
		}
		else if constexpr (std::is_same_v<T, PCG::Private::FInValuesAsArray>)
		{
			if (!UnderlyingDesc.IsArray())
			{
				return false;
			}
			
			const FArrayProperty* ArrayProperty = CastFieldChecked<const FArrayProperty>(Property);
			for (int32 i = 0; i < Count; ++i)
			{
				FScriptArrayHelper Helper(ArrayProperty, ContainerKeys[i]);
				const int32 Num = InValues.InValues[i].template Get<1>();
				if (ArrayProperty->Inner->HasAnyPropertyFlags(CPF_IsPlainOldData))
				{
					Helper.EmptyAndAddUninitializedValues(Num);
				}
				else
				{
					Helper.EmptyAndAddValues(Num);
				}

				PCG::Private::CopyArray(ArrayProperty, Helper.GetRawPtr(), InValues.InValues[i].template Get<0>(), Num);
			}
			
			return true;
		}
		else if constexpr (std::is_same_v<T, PCG::Private::FInValuesAsSet>)
		{
			if (!UnderlyingDesc.IsSet())
			{
				return false;
			}
			
			const FSetProperty* SetProperty = CastFieldChecked<const FSetProperty>(Property);
			for (int32 i = 0; i < Count; ++i)
			{
				FScriptSetHelper Helper(SetProperty, ContainerKeys[i]);
				const int32 Num = InValues.InValues[i].Num();
				Helper.EmptyElements(Num);

				for (int j = 0; j < Num; ++j)
				{
					Helper.AddElement(InValues.InValues[i][j]);
				}
			}
			
			return true;
		}
		else if constexpr (std::is_same_v<T, PCG::Private::FInValuesAsMap>)
		{
			if (!UnderlyingDesc.IsMap())
			{
				return false;
			}
			
			const FMapProperty* MapProperty = CastFieldChecked<const FMapProperty>(Property);
			for (int32 i = 0; i < Count; ++i)
			{
				FScriptMapHelper Helper(MapProperty, ContainerKeys[i]);
				const int32 Num = InValues.InValues[i].Num();
				Helper.EmptyValues(Num);

				for (int j = 0; j < Num; ++j)
				{
					Helper.AddPair(InValues.InValues[i][j].Key, InValues.InValues[i][j].Value);
				}
			}
						
			return true;
		}
		else if constexpr (std::is_same_v<T, PCG::Private::FInValuesSubset>)
		{
			// Subset is unsupported.
			return false;
		}
		else
		{
			static_assert(!std::is_same_v<T, T>, "Missing case in the visit");
			return false;
		}
	}, InValues);
}

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.

#include "StructUtils/StructUtils.h"

#include "Hash/xxhash.h"
#include "StructUtils/PropertyBag.h"
#include "StructUtils/UserDefinedStruct.h"

namespace UE::StructUtils::Private
{
	void AppendPathName(FStringBuilderBase& StringBuilder, const UObject* Object)
	{
		if (Object)
		{
			Object->GetPathName(nullptr, StringBuilder);
		}
	}

	void AppendValueObjectHash(FXxHash64Builder& HashBuilder, FStringBuilderBase& StringBuilder, const UObject* InValueObject)
	{
		AppendPathName(StringBuilder, InValueObject);
	#if WITH_EDITOR
		// for user defined structures we need to hash each property. after changing a user defined structure
		// we may find the same property bag again if the hash is not sufficient, even though the memory layout
		// has changed. hashing the path name of the user defined structure is not enough.
		if(const UUserDefinedStruct* UserDefinedStruct = Cast<UUserDefinedStruct>(InValueObject))
		{
			for(const FField* Property = UserDefinedStruct->ChildProperties; Property != nullptr; Property = Property->Next)
			{
				const uint32 FieldHash = GetTypeHash(Property);
				HashBuilder.Update(&FieldHash, sizeof(FieldHash));
				if(const FStructProperty* StructProperty = CastField<FStructProperty>(Property))
				{
					if(StructProperty->Struct)
					{
						AppendValueObjectHash(HashBuilder, StringBuilder, StructProperty->Struct);
					}
				}
			}
		}
		// for property bags we recurse
		else if(const UPropertyBag* PropertyBag = Cast<UPropertyBag>(InValueObject))
		{
			for (const FPropertyBagPropertyDesc& Desc : PropertyBag->GetPropertyDescs())
			{
				UE::StructUtils::AppendPropertyDescs(HashBuilder, Desc);
			}
		}
	#endif
	}
}

void UE::StructUtils::AppendPropertyDescs(FXxHash64Builder& HashBuilder, const FPropertyBagPropertyDesc& Desc)
{
	TStringBuilder<256> StringBuilder;
	HashBuilder.Update(&Desc.ID, sizeof(Desc.ID));
	StringBuilder << Desc.Name;
	HashBuilder.Update(&Desc.ValueType, sizeof(Desc.ValueType));
	HashBuilder.Update(&Desc.ContainerTypes, sizeof(Desc.ContainerTypes));
	HashBuilder.Update(&Desc.PropertyFlags, sizeof(Desc.PropertyFlags));
	HashBuilder.Update(&Desc.KeyType, sizeof(Desc.KeyType));
#if WITH_EDITORONLY_DATA
	for (const FPropertyBagPropertyDescMetaData& MetaData : Desc.MetaData)
	{
		StringBuilder << MetaData.Key;
		HashBuilder.Update(*MetaData.Value, MetaData.Value.Len() * sizeof(FString::ElementType));
	}
#endif
	Private::AppendValueObjectHash(HashBuilder, StringBuilder, Desc.ValueTypeObject);
	Private::AppendValueObjectHash(HashBuilder, StringBuilder, Desc.KeyTypeObject);
	HashBuilder.Update(StringBuilder.ToString(), StringBuilder.Len() * sizeof(TStringBuilder<256>::ElementType));
}

uint64 UE::StructUtils::CalcPropertyDescArrayHash(const TConstArrayView<FPropertyBagPropertyDesc> Descs)
{
	FXxHash64Builder HashBuilder;
	for (const FPropertyBagPropertyDesc& Desc : Descs)
	{
		AppendPropertyDescs(HashBuilder, Desc);
	}
	return HashBuilder.Finalize().Hash;
}

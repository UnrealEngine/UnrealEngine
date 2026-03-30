// Copyright Epic Games, Inc. All Rights Reserved.

#include "Metadata/PCGMetadataCommon.h"

#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMetadataCommon)

namespace PCGMetadataDomainID
{
	const FPCGMetadataDomainID Default{EPCGMetadataDomainFlag::Default, -1, TEXT("Default")};
	const FPCGMetadataDomainID Elements{EPCGMetadataDomainFlag::Elements, -1, TEXT("Elements")};
	const FPCGMetadataDomainID Data{EPCGMetadataDomainFlag::Data, -1, TEXT("Data")};
	const FPCGMetadataDomainID Invalid{EPCGMetadataDomainFlag::Invalid, -1, TEXT("Invalid")};
}

bool FPCGMetadataAttributeDesc::IsSameType(const FPCGMetadataAttributeDesc& Other) const
{
	return ValueType == Other.ValueType &&
		ContainerTypes == Other.ContainerTypes &&
		ValueTypeObject == Other.ValueTypeObject &&
		KeyType == Other.KeyType &&
		KeyTypeObject == Other.KeyTypeObject;
}

bool FPCGMetadataAttributeDesc::operator==(const FPCGMetadataAttributeDesc& Other) const
{
	return Name == Other.Name && IsSameType(Other);
}

void FPCGMetadataAttributeDesc::FixLegacyTypeId()
{
	auto FixType = [](EPCGMetadataTypes& InOutType, TObjectPtr<const UObject>& InOutTypeObject)
	{
		if (InOutType == EPCGMetadataTypes::Struct)
		{
			auto AssignType = [&InOutType, &InOutTypeObject](EPCGMetadataTypes NewType)
			{
				InOutType = NewType;
				InOutTypeObject = nullptr;
			};
	
			if (InOutTypeObject == TBaseStructure<FVector2D>::Get())
			{
				AssignType(EPCGMetadataTypes::Vector2);
			}
			else if (InOutTypeObject == TBaseStructure<FVector>::Get())
			{
				AssignType(EPCGMetadataTypes::Vector);
			}
			else if (InOutTypeObject == TBaseStructure<FVector4>::Get())
			{
				AssignType(EPCGMetadataTypes::Vector4);
			}
			else if (InOutTypeObject == TBaseStructure<FRotator>::Get())
			{
				AssignType(EPCGMetadataTypes::Rotator);
			}
			else if (InOutTypeObject == TBaseStructure<FQuat>::Get())
			{
				AssignType(EPCGMetadataTypes::Quaternion);
			}
			else if (InOutTypeObject == TBaseStructure<FTransform>::Get())
			{
				AssignType(EPCGMetadataTypes::Transform);
			}
			else if (InOutTypeObject == TBaseStructure<FSoftObjectPath>::Get())
			{
				AssignType(EPCGMetadataTypes::SoftObjectPath);
			}
			else if (InOutTypeObject == TBaseStructure<FSoftClassPath>::Get())
			{
				AssignType(EPCGMetadataTypes::SoftClassPath);
			}
		}
	};
	
	FixType(ValueType, ValueTypeObject);
	FixType(KeyType, KeyTypeObject);
}

bool FPCGMetadataAttributeDesc::IsSingleValue() const
{
	return ContainerTypes.IsEmpty() || ContainerTypes[0] == EPCGMetadataAttributeContainerTypes::None;
}

bool FPCGMetadataAttributeDesc::IsArray() const
{
	return !ContainerTypes.IsEmpty() && ContainerTypes[0] == EPCGMetadataAttributeContainerTypes::Array;
}

bool FPCGMetadataAttributeDesc::IsSet() const
{
	return !ContainerTypes.IsEmpty() && ContainerTypes[0] == EPCGMetadataAttributeContainerTypes::Set;
}

bool FPCGMetadataAttributeDesc::IsMap() const
{
	return !ContainerTypes.IsEmpty() && ContainerTypes[0] == EPCGMetadataAttributeContainerTypes::Map;
}

FString FPCGMetadataAttributeDesc::GetTypeString() const
{
	const UEnum* TypeEnum = StaticEnum<EPCGMetadataTypes>();
	check(TypeEnum);
	
	TStringBuilder<256> Builder;
	
	auto FillTypeStr = [TypeEnum, &Builder](EPCGMetadataTypes InType, const UObject* InTypeObject)
	{
		Builder += TypeEnum->GetNameStringByValue(static_cast<int64>(InType));

		if (InType == EPCGMetadataTypes::Struct || InType == EPCGMetadataTypes::Enum
			|| InType == EPCGMetadataTypes::Object || InType == EPCGMetadataTypes::SoftObject 
			|| InType == EPCGMetadataTypes::Class || InType == EPCGMetadataTypes::SoftClass)
		{
			Builder += TEXT("<");
			Builder += InTypeObject ? InTypeObject->GetName() : TEXT("UNKNOWN");
			Builder += TEXT(">");
		}
	};
	
	if (IsSingleValue())
	{
		FillTypeStr(ValueType, ValueTypeObject);
	}
	else if (IsArray())
	{
		Builder += TEXT("Array<");
		FillTypeStr(ValueType, ValueTypeObject);
		Builder += TEXT(">");
	}
	else if (IsSet())
	{
		Builder += TEXT("Set<");
		FillTypeStr(ValueType, ValueTypeObject);
		Builder += TEXT(">");
	}
	else if (IsMap())
	{
		Builder += TEXT("Map<");
		FillTypeStr(KeyType, KeyTypeObject);
		Builder += TEXT(",");
		FillTypeStr(ValueType, ValueTypeObject);
		Builder += TEXT(">");
	}
	else
	{
		checkNoEntry();
	}
	
	return Builder.ToString();
}

int32 GetTypeHash(const FPCGMetadataAttributeDesc& Desc)
{
	int32 Hash = GetTypeHash(Desc.Name);
	Hash = HashCombine(Hash, GetTypeHash(Desc.ValueType));
	Hash = HashCombine(Hash, GetTypeHash(Desc.ContainerTypes));
	Hash = HashCombine(Hash, GetTypeHash(Desc.ValueTypeObject));
	Hash = HashCombine(Hash, GetTypeHash(Desc.KeyType));
	Hash = HashCombine(Hash, GetTypeHash(Desc.KeyTypeObject));
	return Hash;
}

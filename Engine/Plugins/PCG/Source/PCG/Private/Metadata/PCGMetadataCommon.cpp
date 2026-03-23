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

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Metadata/PCGMetadataCommon.h"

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

int16 FPCGMetadataAttributeDesc::AsLegacyTypeId() const
{
	if (static_cast<uint8>(ValueType) < static_cast<uint8>(EPCGMetadataTypes::EndLegacyTypes))
	{
		return static_cast<int16>(ValueType);
	}
	else if (ValueType == EPCGMetadataTypes::Struct)
	{
		if (ValueTypeObject == TBaseStructure<FVector2D>::Get())
		{
			return static_cast<int16>(EPCGMetadataTypes::Vector2);
		}
		else if (ValueTypeObject == TBaseStructure<FVector>::Get())
		{
			return static_cast<int16>(EPCGMetadataTypes::Vector);
		}
		else if (ValueTypeObject == TBaseStructure<FVector4>::Get())
		{
			return static_cast<int16>(EPCGMetadataTypes::Vector4);
		}
		else if (ValueTypeObject == TBaseStructure<FRotator>::Get())
		{
			return static_cast<int16>(EPCGMetadataTypes::Rotator);
		}
		else if (ValueTypeObject == TBaseStructure<FQuat>::Get())
		{
			return static_cast<int16>(EPCGMetadataTypes::Quaternion);
		}
		else if (ValueTypeObject == TBaseStructure<FTransform>::Get())
		{
			return static_cast<int16>(EPCGMetadataTypes::Transform);
		}
		else if (ValueTypeObject == TBaseStructure<FSoftObjectPath>::Get())
		{
			return static_cast<int16>(EPCGMetadataTypes::SoftObjectPath);
		}
		else if (ValueTypeObject == TBaseStructure<FSoftClassPath>::Get())
		{
			return static_cast<int16>(EPCGMetadataTypes::SoftClassPath);
		}
	}

	return  static_cast<int16>(EPCGMetadataTypes::Unknown); 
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

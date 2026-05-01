// Copyright Epic Games, Inc. All Rights Reserved.

#include "Metadata/PCGMetadataCommon.h"

#include "UObject/Class.h"
#include "UObject/EnumProperty.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGMetadataCommon)

namespace PCGMetadataAttributeDesc
{
	bool IsObjectType(const EPCGMetadataTypes InType)
	{
		return InType == EPCGMetadataTypes::SoftObject || InType == EPCGMetadataTypes::Object 
			|| InType == EPCGMetadataTypes::SoftClass || InType == EPCGMetadataTypes::Class;
	}
	
	bool ShouldTypeRequireTypeObject(const EPCGMetadataTypes InType)
	{
		return InType == EPCGMetadataTypes::Struct || InType == EPCGMetadataTypes::Enum || IsObjectType(InType);
	}
}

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

bool FPCGMetadataAttributeDesc::IsCompatible(const FPCGMetadataAttributeDesc& Other) const
{
	if (ContainerTypes != Other.ContainerTypes)
	{
		return false;
	}

	auto ClassCompatible = [](EPCGMetadataTypes InType, const TObjectPtr<const UObject>& InTypeObject, EPCGMetadataTypes OtherType, const TObjectPtr<const UObject>& OtherTypeObject)
	{
		if (PCGMetadataAttributeDesc::IsObjectType(InType) && PCGMetadataAttributeDesc::IsObjectType(OtherType))
		{
			const UClass* InTypeClass = Cast<const UClass>(InTypeObject);
			const UClass* OtherTypeClass = Cast<const UClass>(OtherTypeObject);
			return InTypeClass && OtherTypeClass && InTypeClass->IsChildOf(OtherTypeClass);
		}
		else
		{
			return InType == OtherType && InTypeObject == OtherTypeObject;
		}
	};
	
	return ClassCompatible(ValueType, ValueTypeObject, Other.ValueType, Other.ValueTypeObject) 
		&& (!IsMap() || ClassCompatible(KeyType, KeyTypeObject, Other.KeyType, Other.KeyTypeObject));
}

bool FPCGMetadataAttributeDesc::IsValid() const
{
	auto ValidType = [](EPCGMetadataTypes InType, const TObjectPtr<const UObject>& InTypeObject)
	{
		if (InType >= EPCGMetadataTypes::Count)
		{
			return false;
		}
			
		return !PCGMetadataAttributeDesc::ShouldTypeRequireTypeObject(InType) || InTypeObject != nullptr;
	};
	
	if (ContainerTypes.Num() >= 2)
	{
		return false;
	}
	
	if (!ValidType(ValueType, ValueTypeObject))
	{
		return false;
	}
	
	if (!ContainerTypes.IsEmpty() && ContainerTypes[0] == EPCGMetadataAttributeContainerTypes::Map && !ValidType(KeyType, KeyTypeObject))
	{
		return false;
	}
	
	return true;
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

bool FPCGMetadataAttributeDesc::ContainsObject() const
{
	return PCGMetadataAttributeDesc::IsObjectType(ValueType) || (IsMap() && PCGMetadataAttributeDesc::IsObjectType(KeyType));
}

FString FPCGMetadataAttributeDesc::GetTypeString() const
{
	const UEnum* TypeEnum = StaticEnum<EPCGMetadataTypes>();
	check(TypeEnum);
	
	TStringBuilder<256> Builder;
	
	auto FillTypeStr = [TypeEnum, &Builder](EPCGMetadataTypes InType, const UObject* InTypeObject)
	{
		Builder += TypeEnum->GetNameStringByValue(static_cast<int64>(InType));

		if (PCGMetadataAttributeDesc::ShouldTypeRequireTypeObject(InType))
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

FPCGMetadataAttributeDesc FPCGMetadataAttributeDesc::CreateFromProperty(const FProperty* InProperty)
{
	if (!InProperty)
	{
		return {};
	}

	auto SetupProperty = [](const FProperty* InProperty, EPCGMetadataTypes& OutType, TObjectPtr<const UObject>& OutTypeObject) -> bool
	{
		if (!InProperty)
		{
			return false;
		}

		bool bValid = true;

		if (const FNumericProperty* NumericProperty = CastField<FNumericProperty>(InProperty))
		{
			if (NumericProperty->IsA<FDoubleProperty>())
			{
				OutType = EPCGMetadataTypes::Double;
			}
			else if (NumericProperty->IsA<FFloatProperty>())
			{
				OutType = EPCGMetadataTypes::Float;
			}
			else if (NumericProperty->IsA<FInt64Property>() || NumericProperty->IsA<FUInt64Property>())
			{
				OutType = EPCGMetadataTypes::Integer64;
			}
			else if (NumericProperty->IsA<FIntProperty>() || NumericProperty->IsA<FUInt32Property>())
			{
				OutType = EPCGMetadataTypes::Integer32;
			}
			else
			{
				// @todo_pcg: In case of int16/int8 it doesn't work.
				bValid = false;
			}
		}
		else if (const FBoolProperty* BoolProperty = CastField<FBoolProperty>(InProperty))
		{
			// For Bool properties we have to be extra careful if they match packed properties, as it will not be readable as a bool exactly.
			// @todo_pcg: Support those down the line
			if (BoolProperty->IsNativeBool())
			{
				OutType = EPCGMetadataTypes::Boolean;
			}
			else
			{
				bValid = false;
			}
		}
		else if (const FStrProperty* StringProperty = CastField<FStrProperty>(InProperty))
		{
			OutType = EPCGMetadataTypes::String;
		}
		else if (const FNameProperty* NameProperty = CastField<FNameProperty>(InProperty))
		{
			OutType = EPCGMetadataTypes::Name;
		}
		else if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(InProperty))
		{
			OutType = EPCGMetadataTypes::Enum;
			OutTypeObject = EnumProperty->GetEnum();
		}
		else if (const FSoftClassProperty* SoftClassProperty = CastField<FSoftClassProperty>(InProperty))
		{
			OutType = EPCGMetadataTypes::SoftClass;
			OutTypeObject = SoftClassProperty->MetaClass;
		}
		else if (const FSoftObjectProperty* SoftObjectProperty = CastField<FSoftObjectProperty>(InProperty))
		{
			OutType = EPCGMetadataTypes::SoftObject;
			OutTypeObject = SoftObjectProperty->PropertyClass;
		}
		else if (const FClassProperty* ClassProperty = CastField<FClassProperty>(InProperty))
		{
			OutType = EPCGMetadataTypes::Class;
			OutTypeObject = ClassProperty->MetaClass;
		}
		else if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(InProperty))
		{
			OutType = EPCGMetadataTypes::Object;
			OutTypeObject = ObjectProperty->PropertyClass;
		}
		else if (const FStructProperty* StructProperty = CastField<FStructProperty>(InProperty))
		{
			if (StructProperty->Struct == TBaseStructure<FVector>::Get())
			{
				OutType = EPCGMetadataTypes::Vector;
			}
			else if (StructProperty->Struct == TBaseStructure<FVector4>::Get())
			{
				OutType = EPCGMetadataTypes::Vector4;
			}
			else if (StructProperty->Struct == TBaseStructure<FQuat>::Get())
			{
				OutType = EPCGMetadataTypes::Quaternion;
			}
			else if (StructProperty->Struct == TBaseStructure<FTransform>::Get())
			{
				OutType = EPCGMetadataTypes::Transform;
			}
			else if (StructProperty->Struct == TBaseStructure<FRotator>::Get())
			{
				OutType = EPCGMetadataTypes::Rotator;
			}
			else if (StructProperty->Struct == TBaseStructure<FVector2D>::Get())
			{
				OutType = EPCGMetadataTypes::Vector2;
			}
			else if (StructProperty->Struct == TBaseStructure<FSoftObjectPath>::Get())
			{
				OutType = EPCGMetadataTypes::SoftObjectPath;
			}
			else if (StructProperty->Struct == TBaseStructure<FSoftClassPath>::Get())
			{
				OutType = EPCGMetadataTypes::SoftClassPath;
			}
			else
			{
				OutType = EPCGMetadataTypes::Struct;
				OutTypeObject = StructProperty->Struct;
			}
		}
		else
		{
			bValid = false;
		}

		return bValid;
	};

	FPCGMetadataAttributeDesc Result{};

	if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(InProperty))
	{
		Result.Name = ArrayProperty->GetFName();
		Result.ContainerTypes.Add(EPCGMetadataAttributeContainerTypes::Array);
		if (!SetupProperty(ArrayProperty->Inner, Result.ValueType, Result.ValueTypeObject))
		{
			return {};
		}
	}
	else if (const FSetProperty* SetProperty = CastField<FSetProperty>(InProperty))
	{
		Result.Name = SetProperty->GetFName();
		Result.ContainerTypes.Add(EPCGMetadataAttributeContainerTypes::Set);
		if (!SetupProperty(SetProperty->ElementProp, Result.ValueType, Result.ValueTypeObject))
		{
			return {};
		}
	}
	else if (const FMapProperty* MapProperty = CastField<FMapProperty>(InProperty))
	{
		Result.Name = MapProperty->GetFName();
		Result.ContainerTypes.Add(EPCGMetadataAttributeContainerTypes::Map);
		if (!SetupProperty(MapProperty->ValueProp, Result.ValueType, Result.ValueTypeObject) || !SetupProperty(MapProperty->KeyProp, Result.KeyType, Result.KeyTypeObject))
		{
			return {};
		}
	}
	else if (InProperty)
	{
		Result.Name = InProperty->GetFName();
		if (!SetupProperty(InProperty, Result.ValueType, Result.ValueTypeObject))
		{
			return {};
		}
	}

	return Result;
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

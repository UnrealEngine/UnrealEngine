// Copyright Epic Games, Inc. All Rights Reserved.

#include "SceneStatePropertyReferenceUtils.h"
#include "SceneStatePropertyReference.h"

#if WITH_EDITOR
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "SceneStatePropertyReferenceMetadata.h"
#endif

namespace UE::SceneState
{

namespace Private
{

#if WITH_EDITOR
/** Supported Property Reference Types */
static const FLazyName TYPE_Wildcard(TEXT("Wildcard"));
static const FLazyName TYPE_Bool(TEXT("bool"));
static const FLazyName TYPE_Byte(TEXT("byte"));
static const FLazyName TYPE_Int32(TEXT("int32"));
static const FLazyName TYPE_Int64(TEXT("int64"));
static const FLazyName TYPE_Float(TEXT("float"));
static const FLazyName TYPE_Double(TEXT("double"));
static const FLazyName TYPE_Name(TEXT("Name"));
static const FLazyName TYPE_String(TEXT("String"));
static const FLazyName TYPE_Text(TEXT("Text"));

TArray<FString> GetPropertyRefTypes(const FProperty* InReferenceProperty)
{
	check(IsPropertyReference(InReferenceProperty));

	FString RefType = InReferenceProperty->GetMetaData(Metadata::RefType);
	RefType.RemoveSpacesInline();

	TArray<FString> TargetTypes;
	RefType.ParseIntoArray(TargetTypes, TEXT(","), /*bCullEmpty*/true);
	return TargetTypes;
}
	
bool ArePropertyReferenceCompatible(const FProperty* InTargetReferenceProperty, const FProperty* InSourceReferenceProperty)
{
	check(IsPropertyReference(InSourceReferenceProperty) && IsPropertyReference(InTargetReferenceProperty));

	const TArray<FEdGraphPinType, TInlineAllocator<1>> SourceRefPins = GetPropertyReferencePinTypes(InSourceReferenceProperty);
	const TArray<FEdGraphPinType, TInlineAllocator<1>> TargetRefPins = GetPropertyReferencePinTypes(InTargetReferenceProperty);

	// NOTE: For now be stringent, and return false for properties that have the same Ref types metadata but in different order.
	return SourceRefPins == TargetRefPins;
}

bool IsPropertyCompatible(const FString& InTargetType, const FProperty* InTestProperty, bool bInIsTargetRefArray)
{
	const FName TargetTypeName = *InTargetType;

	if (TargetTypeName == TYPE_Wildcard)
	{
		return true;
	}
	if (TargetTypeName == TYPE_Bool)
	{
		return InTestProperty->IsA<FBoolProperty>();
	}
	if (TargetTypeName == TYPE_Byte)
	{
		return InTestProperty->IsA<FByteProperty>();
	}
	if (TargetTypeName == TYPE_Int32)
	{
		return InTestProperty->IsA<FIntProperty>();
	}
	if (TargetTypeName == TYPE_Int64)
	{
		return InTestProperty->IsA<FInt64Property>();
	}
	if (TargetTypeName == TYPE_Float)
	{
		return InTestProperty->IsA<FFloatProperty>();
	}
	if (TargetTypeName == TYPE_Double)
	{
		return InTestProperty->IsA<FDoubleProperty>();
	}
	if (TargetTypeName == TYPE_Name)
	{
		return InTestProperty->IsA<FNameProperty>();
	}
	if (TargetTypeName == TYPE_String)
	{
		return InTestProperty->IsA<FStrProperty>();
	}
	if (TargetTypeName == TYPE_Text)
	{
		return InTestProperty->IsA<FTextProperty>();
	}

	UField* TargetRefField = UClass::TryFindTypeSlow<UField>(InTargetType);
	if (!TargetRefField)
	{
		TargetRefField = LoadObject<UField>(nullptr, *InTargetType);
	}

	if (const FStructProperty* TestStructProperty = CastField<FStructProperty>(InTestProperty))
	{
		if (TestStructProperty->Struct && TestStructProperty->Struct->IsChildOf(Cast<UStruct>(TargetRefField)))
		{
			return true;
		}
	}
	else if (const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(InTestProperty))
	{
		if (ObjectProperty->PropertyClass && ObjectProperty->PropertyClass->IsChildOf(Cast<UClass>(TargetRefField)))
		{
			return true;
		}
	}
	else if (const FEnumProperty* EnumProperty = CastField<FEnumProperty>(InTestProperty))
	{
		if (EnumProperty->GetEnum() == TargetRefField)
		{
			return true;
		}
	}

	return false;
}

/** Retrieves the Ed Graph Pin Type for a given target type (in string) and a desired container type */
FEdGraphPinType GetTargetPinType(const FString& InTargetType, EPinContainerType InContainerType)
{
	if (InTargetType.IsEmpty())
	{
		return FEdGraphPinType();
	}

	const FName TargetTypeName = *InTargetType;

	FEdGraphPinType PinType;
	PinType.ContainerType = InContainerType;

	if (TargetTypeName == Private::TYPE_Wildcard)
	{
		PinType.PinCategory = UEdGraphSchema_K2::PC_Wildcard;
	}
	else if (TargetTypeName == Private::TYPE_Bool)
	{
		PinType.PinCategory = UEdGraphSchema_K2::PC_Boolean;
	}
	else if (TargetTypeName == Private::TYPE_Byte)
	{
		PinType.PinCategory = UEdGraphSchema_K2::PC_Byte;
	}
	else if (TargetTypeName == Private::TYPE_Int32)
	{
		PinType.PinCategory = UEdGraphSchema_K2::PC_Int;
	}
	else if (TargetTypeName == Private::TYPE_Int64)
	{
		PinType.PinCategory = UEdGraphSchema_K2::PC_Int64;
	}
	else if (TargetTypeName == Private::TYPE_Float)
	{
		PinType.PinCategory = UEdGraphSchema_K2::PC_Real;
		PinType.PinSubCategory = UEdGraphSchema_K2::PC_Float;
	}
	else if (TargetTypeName == Private::TYPE_Double)
	{
		PinType.PinCategory = UEdGraphSchema_K2::PC_Real;
		PinType.PinSubCategory = UEdGraphSchema_K2::PC_Double;
	}
	else if (TargetTypeName == Private::TYPE_Name)
	{
		PinType.PinCategory = UEdGraphSchema_K2::PC_Name;
	}
	else if (TargetTypeName == Private::TYPE_String)
	{
		PinType.PinCategory = UEdGraphSchema_K2::PC_String;
	}
	else if (TargetTypeName == Private::TYPE_Text)
	{
		PinType.PinCategory = UEdGraphSchema_K2::PC_Text;
	}
	else
	{
		UField* TargetRefField = UClass::TryFindTypeSlow<UField>(InTargetType);
		if (!TargetRefField)
		{
			TargetRefField = LoadObject<UField>(nullptr, *InTargetType);
		}

		if (UScriptStruct* Struct = Cast<UScriptStruct>(TargetRefField))
		{
			PinType.PinCategory = UEdGraphSchema_K2::PC_Struct;
			PinType.PinSubCategoryObject = Struct;
		}
		else if (UClass* ObjectClass = Cast<UClass>(TargetRefField))
		{
			PinType.PinCategory = UEdGraphSchema_K2::PC_Object;
			PinType.PinSubCategoryObject = ObjectClass;
		}
		else if (UEnum* Enum = Cast<UEnum>(TargetRefField))
		{
			PinType.PinCategory = UEdGraphSchema_K2::PC_Enum;
			PinType.PinSubCategoryObject = Enum;
			if (Enum->GetMaxEnumValue() <= static_cast<int64>(std::numeric_limits<uint8>::max()))
			{
				// Use byte for BP. It will use the correct picker and enum k2 node.
				PinType.PinCategory = UEdGraphSchema_K2::PC_Byte;
			}
		}
		else
		{
			checkf(false, TEXT("Typename in meta-data (%s) is invalid"), *InTargetType);
		}
	}

	return PinType;
}

/** Retrieves the Ed Graph Pin Type for a given target type (in string) and a desired container type */
TArray<FEdGraphPinType, TInlineAllocator<1>> GetTargetPinTypes(const TArray<FString>& InTargetTypes, EPinContainerType InContainerType)
{
	TArray<FEdGraphPinType, TInlineAllocator<1>> PinTypes;
	PinTypes.Reserve(InTargetTypes.Num());

	for (const FString& TargetType : InTargetTypes)
	{
		PinTypes.Add(GetTargetPinType(TargetType, InContainerType));
	}

	return PinTypes;
}
#endif

} // UE::SceneState::Private

bool IsPropertyReference(const FProperty* InProperty)
{
	const FStructProperty* StructProperty = CastField<FStructProperty>(InProperty);
	return StructProperty && StructProperty->Struct && StructProperty->Struct->IsChildOf<FSceneStatePropertyReference>();
}

#if WITH_EDITOR
bool IsPropertyReferenceCompatible(const FProperty* InReferenceProperty, const FProperty* InSourceProperty)
{
	check(InReferenceProperty && InSourceProperty);

	if (!ensure(IsPropertyReference(InReferenceProperty)))
	{
		return false;
	}

	if (IsPropertyReference(InSourceProperty))
	{
		return Private::ArePropertyReferenceCompatible(InReferenceProperty, InSourceProperty);
	}

	const FProperty* TestProperty = InSourceProperty;

	const bool bCanTargetRefArray = InReferenceProperty->HasMetaData(Metadata::CanRefToArray);
	const bool bIsTargetRefArray = InReferenceProperty->HasMetaData(Metadata::IsRefToArray);

	if (bIsTargetRefArray || bCanTargetRefArray)
	{
		if (const FArrayProperty* ArrayProperty = CastField<FArrayProperty>(TestProperty))
		{
			TestProperty = ArrayProperty->Inner;
		}
		else if(!bCanTargetRefArray)
		{
			return false;
		}
	}

	const TArray<FString> TargetTypes = Private::GetPropertyRefTypes(InReferenceProperty);
	for (const FString& TargetType : TargetTypes)
	{
		if (Private::IsPropertyCompatible(TargetType, TestProperty, bIsTargetRefArray))
		{
			return true;
		}
	}
	return false;
}

FEdGraphPinType GetPropertyReferencePinType(const FProperty* InProperty)
{
	const TArray<FEdGraphPinType, TInlineAllocator<1>> PinTypes = GetPropertyReferencePinTypes(InProperty);
	return !PinTypes.IsEmpty()
		? PinTypes[0]
		: FEdGraphPinType();
}

TArray<FEdGraphPinType, TInlineAllocator<1>> GetPropertyReferencePinTypes(const FProperty* InProperty)
{
	if (!ensure(InProperty))
	{
		return {};
	}

	ensure(IsPropertyReference(InProperty));

	const EPinContainerType ContainerType = InProperty->HasMetaData(Metadata::IsRefToArray)
		? EPinContainerType::Array
		: EPinContainerType::None;

	return Private::GetTargetPinTypes(Private::GetPropertyRefTypes(InProperty), ContainerType);
}
#endif

} // UE::SceneState
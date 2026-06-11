// Copyright Epic Games, Inc. All Rights Reserved.

#include "VersePropertyBagSchema.h"
#include "UObject/UObjectIterator.h"
#include "VerseVM/VVMVerseClass.h"
#include "VerseVM/VVMVerseEnum.h"
#include "VerseVM/VVMVerseStruct.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(VersePropertyBagSchema)

#define LOCTEXT_NAMESPACE "VersePropertyBagSchema"

namespace UE::VerseStateTree
{

void UVersePropertyBagSchema::GetVariableTypeTree(TArray< TSharedPtr<FPinTypeTreeInfo> >& TypeTree, ETypeTreeFilter TypeTreeFilter) const
{
	TypeTree.Add(MakeShareable(new FPinTypeTreeInfo(GetCategoryText(PC_Boolean, true), PC_Boolean, this, LOCTEXT("BooleanType", "True or false value"))));
	TypeTree.Add(MakeShareable(new FPinTypeTreeInfo(GetCategoryText(PC_Int, true), PC_Int, this, LOCTEXT("IntegerType", "Integer number"))));
	TypeTree.Add(MakeShareable(new FPinTypeTreeInfo(GetCategoryText(PC_Real, true), PC_Real, this, LOCTEXT("RealType", "Floating point number"))));
	TypeTree.Add(MakeShareable(new FPinTypeTreeInfo(GetCategoryText(PC_String, true), PC_String, this, LOCTEXT("StringType", "A text string"))));

	TSharedPtr<FPinTypeTreeInfo> Structs = MakeShared<FPinTypeTreeInfo>(GetCategoryText(PC_Struct, true), PC_Struct, this, LOCTEXT("StructType", "Struct (value) types"), true);
	for (TObjectIterator<UVerseStruct> StructIt; StructIt; ++StructIt)
	{
		UVerseStruct* ScriptStruct = *StructIt;
		const bool IsOutOfData = (ScriptStruct->StructFlags & STRUCT_NewerVersionExists) != 0;
		const bool IsTuple = ScriptStruct->IsTuple();
		const bool IsParametric = ScriptStruct->IsParametric();
		if (!IsOutOfData && !IsTuple && !IsParametric)
		{
			Structs->Children.Emplace(
				MakeShared<UEdGraphSchema_K2::FPinTypeTreeInfo>(
					UEdGraphSchema_K2::PC_Struct
					, ScriptStruct
					, ScriptStruct->GetToolTipText()
					, false
					, (uint8)EObjectReferenceType::NotAnObject
				));
		}
	}
	TypeTree.Add(Structs);

	TSharedPtr<FPinTypeTreeInfo> Enums = MakeShared<FPinTypeTreeInfo>(GetCategoryText(PC_Enum, true), PC_Enum, this, LOCTEXT("EnumType", "Enumeration types."), true);
	for (TObjectIterator<UVerseEnum> EnumIt; EnumIt; ++EnumIt)
	{
		UVerseEnum* Enum = *EnumIt;
		//@todo support enum class : int and others
		if (ensure(Enum->GetCppForm() == UEnum::ECppForm::EnumClass)
			&& ensure(Enum->GetUnderlyingType() == UEnum::EUnderlyingType::uint8))
		{
			Enums->Children.Emplace(
				MakeShared<UEdGraphSchema_K2::FPinTypeTreeInfo>(
					UEdGraphSchema_K2::PC_Byte
					, Enum
					, Enum->GetToolTipText()
					, false
					, (uint8)EObjectReferenceType::NotAnObject
				));
		}
	}
	TypeTree.Add(Enums);

	TSharedPtr<FPinTypeTreeInfo> Objects = MakeShared<FPinTypeTreeInfo>(GetCategoryText(PC_Object, true), PC_Object, this, LOCTEXT("ObjectType", "Object types"), true);
	for (TObjectIterator<UVerseClass> ClassIt; ClassIt; ++ClassIt)
	{
		UVerseClass* CurrentClass = *ClassIt;
		const bool bIsDeprecated = CurrentClass->HasAnyClassFlags(CLASS_Deprecated);
		const bool IsOutOfData = CurrentClass->HasAnyClassFlags(CLASS_NewerVersionExists);
		if (!bIsDeprecated && !IsOutOfData)
		{
			Objects->Children.Emplace(
				MakeShared<UEdGraphSchema_K2::FPinTypeTreeInfo>(
					UEdGraphSchema_K2::PC_Object
					, CurrentClass
					, CurrentClass->GetToolTipText()
					, false
					, (uint8)EObjectReferenceType::ObjectReference
				));
		}
	}
	TypeTree.Add(Objects);
}

bool UVersePropertyBagSchema::SupportsPinTypeContainer(TWeakPtr<const FEdGraphSchemaAction> SchemaAction, const FEdGraphPinType& PinType, const EPinContainerType& ContainerType) const
{
	return ContainerType == EPinContainerType::Array || ContainerType == EPinContainerType::None;
}

bool UVersePropertyBagSchema::SupportsPinType(TWeakPtr<const FEdGraphSchemaAction> SchemaAction, const FEdGraphPinType& PinType) const
{
	const UObject* PinSubCategoryObject = PinType.PinSubCategoryObject.Get();

	if (PinType.PinCategory == UEdGraphSchema_K2::PC_Struct && PinSubCategoryObject && Cast<UVerseStruct>(PinSubCategoryObject))
	{
		UE_LOGF(LogTemp, Warning, "G");
	}
	if (PinType.PinCategory == UEdGraphSchema_K2::PC_Enum && PinSubCategoryObject && Cast<UVerseEnum>(PinSubCategoryObject))
	{
		UE_LOGF(LogTemp, Warning, "E");
	}
	if (PinType.PinCategory == UEdGraphSchema_K2::PC_Byte && PinSubCategoryObject && Cast<UVerseEnum>(PinSubCategoryObject))
	{
		UE_LOGF(LogTemp, Warning, "B");
	}
	if (PinType.PinCategory == UEdGraphSchema_K2::PC_Object && PinSubCategoryObject && Cast<UVerseClass>(PinSubCategoryObject))
	{
		UE_LOGF(LogTemp, Warning, "O");
	}

	return PinType.PinCategory == UEdGraphSchema_K2::PC_Boolean
		|| PinType.PinCategory == UEdGraphSchema_K2::PC_Int
		|| PinType.PinCategory == UEdGraphSchema_K2::PC_Real
		|| PinType.PinCategory == UEdGraphSchema_K2::PC_String
		|| (PinType.PinCategory == UEdGraphSchema_K2::PC_Enum && PinSubCategoryObject && Cast<UVerseEnum>(PinSubCategoryObject))
		|| (PinType.PinCategory == UEdGraphSchema_K2::PC_Byte && PinSubCategoryObject && Cast<UVerseEnum>(PinSubCategoryObject))
		|| (PinType.PinCategory == UEdGraphSchema_K2::PC_Object && PinSubCategoryObject && Cast<UVerseClass>(PinSubCategoryObject))
		|| (PinType.PinCategory == UEdGraphSchema_K2::PC_Struct && PinSubCategoryObject && Cast<UVerseStruct>(PinSubCategoryObject));
}

}

#undef LOCTEXT_NAMESPACE

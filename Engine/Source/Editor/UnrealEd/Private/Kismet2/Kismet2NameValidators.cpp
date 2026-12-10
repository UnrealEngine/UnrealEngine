// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Kismet2/Kismet2NameValidators.h"
#include "EdGraph/EdGraphNode.h"
#include "Engine/Blueprint.h"
#include "UObject/Object.h"
#include "UObject/UObjectGlobals.h"

#define LOCTEXT_NAMESPACE "KismetNameValidators"

//////////////////////////////////////////////////
// FNameValidatorFactory

TSharedPtr<INameValidatorInterface> FNameValidatorFactory::MakeValidator(UEdGraphNode* Node)
{
	TSharedPtr<INameValidatorInterface> Validator;
	 
	// create a name validator for the node
	Validator = Node->MakeNameValidator();

	check(Validator.IsValid());
	return Validator;
}


FText INameValidatorInterface::GetErrorText(const FString& Name, EValidatorResult ErrorCode)
{
	FText ErrorText;
	switch (ErrorCode)
	{
	case EValidatorResult::EmptyName:
		ErrorText = LOCTEXT("EmptyName_Error", "Name cannot be empty.");
		break;
	case EValidatorResult::AlreadyInUse:
		ErrorText = LOCTEXT("AlreadyInUse_Error", "Name is already in use.");
		break;
	case EValidatorResult::ExistingName:
		ErrorText = LOCTEXT("ExistingName_Error", "Name cannot be the same as the existing name.");
		break;
	case EValidatorResult::ContainsInvalidCharacters:
		ErrorText = LOCTEXT("ContainsInvalidCharacters_Error", "Name cannot contain invalid characters.");
		FName::IsValidXName(Name, UE_BLUEPRINT_INVALID_NAME_CHARACTERS, /*out*/ &ErrorText);
		break;
	case EValidatorResult::TooLong:
		ErrorText = LOCTEXT("NameTooLong_Error", "Names must have fewer than 100 characters!");
		break;
	case EValidatorResult::LocallyInUse:
		ErrorText  = LOCTEXT("LocallyInUse_Error", "Conflicts with another object in the same scope!");
		break;
	case EValidatorResult::Ok:
		break;
	default:
		ErrorText = LOCTEXT("UnknownError", "Unknown error");
		check(false);
		break;
	}

	return ErrorText;
}


EValidatorResult INameValidatorInterface::FindValidString(FString& InOutName)
{
	FString DesiredName = InOutName;
	FString NewName = DesiredName;
	int32 NameIndex = 1;

	while (true)
	{
		EValidatorResult VResult = IsValid(NewName, true);
		if (VResult == EValidatorResult::Ok)
		{
			InOutName = NewName;
			return NewName == DesiredName? EValidatorResult::Ok : EValidatorResult::AlreadyInUse;
		}

		NewName = FString::Printf(TEXT("%s_%d"), *DesiredName, NameIndex++);
	}
}


 bool INameValidatorInterface::BlueprintObjectNameIsUnique(class UBlueprint* Blueprint, const FName& Name)
 {
	 UObject* Obj = FindObject<UObject>(Blueprint, *Name.ToString());
	 
	 return (Obj == NULL)
		 ? true
		 : false;
 }

//////////////////////////////////////////////////////////////////
// FStringSetNameValidator

EValidatorResult FStringSetNameValidator::IsValid(const FString& Name, bool bOriginal)
{
	if (Name.IsEmpty())
	{
		return EValidatorResult::EmptyName;
	}
	else if (Name == ExistingName)
	{
		return EValidatorResult::ExistingName;
	}
	else
	{
		return (Names.Contains(Name)) ? EValidatorResult::AlreadyInUse : EValidatorResult::Ok;
	}
}

EValidatorResult FStringSetNameValidator::IsValid(const FName& Name, bool bOriginal)
{
	return IsValid(Name.ToString(), bOriginal);
}

////////////////////////////////////////////////////

#undef LOCTEXT_NAMESPACE

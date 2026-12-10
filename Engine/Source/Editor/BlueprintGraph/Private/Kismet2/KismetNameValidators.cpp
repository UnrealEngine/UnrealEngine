// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Kismet2/KismetNameValidators.h"

#include "K2Node_FunctionEntry.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "UObject/Object.h"
#include "UObject/ObjectRedirector.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

//////////////////////////////////////////////////
// FKismetNameValidator

namespace BlueprintNameConstants
{
	 int32 NameMaxLength = 100;
}

FKismetNameValidator::FKismetNameValidator(const class UBlueprint* Blueprint, FName InExistingName/* = NAME_None*/, const UStruct* InScope/* = nullptr */)
	: BlueprintObject(Blueprint)
	, ExistingName(InExistingName)
	, Scope(InScope)
{
	FBlueprintEditorUtils::GetClassVariableList(BlueprintObject, Names, true);
	FBlueprintEditorUtils::GetFunctionNameList(BlueprintObject, Names);
	FBlueprintEditorUtils::GetAllGraphNames(BlueprintObject, Names);
	FBlueprintEditorUtils::GetSCSVariableNameList(Blueprint, Names);
	FBlueprintEditorUtils::GetImplementingBlueprintsFunctionNameList(Blueprint, Names);
}

int32 FKismetNameValidator::GetMaximumNameLength()
{
	return BlueprintNameConstants::NameMaxLength;
}

EValidatorResult FKismetNameValidator::IsValid(const FString& Name, bool /*bOriginal*/)
{
	// Converting a string that is too large for an FName will cause an assert, so verify the length
	if(Name.Len() >= NAME_SIZE)
	{
		return EValidatorResult::TooLong;
	}
	else if (!FName::IsValidXName(Name, UE_BLUEPRINT_INVALID_NAME_CHARACTERS))
	{
		return EValidatorResult::ContainsInvalidCharacters;
	}

	// If not defined in name table, not current graph name
	return IsValid( FName(*Name) );
}

EValidatorResult FKismetNameValidator::IsValid(const FName& Name, bool /* bOriginal */)
{
	EValidatorResult ValidatorResult = EValidatorResult::AlreadyInUse;

	if(Name == NAME_None)
	{
		ValidatorResult = EValidatorResult::EmptyName;
	}
	else if(Name == ExistingName)
	{
		ValidatorResult = EValidatorResult::Ok;
	}
	else if(Name.ToString().Len() > BlueprintNameConstants::NameMaxLength)
	{
		ValidatorResult = EValidatorResult::TooLong;
	}
	else
	{
		// If it is in the names list then it is already in use.
		if(!Names.Contains(Name))
		{
			ValidatorResult = EValidatorResult::Ok;

			// Check for collision with an existing object.
			if (UObject* ExistingObject = StaticFindObject(/*Class=*/ nullptr, const_cast<UBlueprint*>(BlueprintObject), *Name.ToString(), EFindObjectFlags::ExactClass))
			{
				// To allow the linker to resolve imports when dependent Blueprints are loaded, macro libraries
				// will leave behind a redirector whenever one of its macro graph objects are renamed. These get
				// moved aside to allow their names to be recycled, so we consider a collision with an existing
				// redirector object in that case to be a false positive.
				//
				// Note that while the linker will resolve references to either a graph or redirector by name on load,
				// macro instance nodes will instead resolve references to any external macro library's graph by GUID.
				const bool bIgnoreRedirectors = BlueprintObject && BlueprintObject->BlueprintType == BPTYPE_MacroLibrary;
				if (!bIgnoreRedirectors || !ExistingObject->IsA<UObjectRedirector>())
				{
					ValidatorResult = EValidatorResult::AlreadyInUse;
				}
			}
		}

		if(ValidatorResult == EValidatorResult::Ok)
		{
			if(Scope == nullptr)
			{
				// Search through all functions for their local variables and prevent duplicate names
				TArray<UK2Node_FunctionEntry*> FunctionEntryNodes;
				FBlueprintEditorUtils::GetAllNodesOfClass(BlueprintObject, FunctionEntryNodes);
				for (UK2Node_FunctionEntry* const FunctionEntry : FunctionEntryNodes)
				{
					for( const FBPVariableDescription& Variable : FunctionEntry->LocalVariables )
					{
						if(Variable.VarName == Name)
						{
							ValidatorResult = EValidatorResult::AlreadyInUse;
							break;
						}
					}

					if(ValidatorResult != EValidatorResult::Ok)
					{
						break;
					}
				}
			}
			else
			{
				if(FindFProperty<const FProperty>(Scope, *Name.ToString()) != nullptr)
				{
					ValidatorResult = EValidatorResult::LocallyInUse;
				}
			}
		}
	}

	return ValidatorResult;
}

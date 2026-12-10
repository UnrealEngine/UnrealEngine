// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FindInBlueprintsHelpers.h"

#include "Engine/BlueprintGeneratedClass.h"
#include "UObject/Class.h"

UClass* FindInBlueprintsHelpers::GetFunctionOriginClass(const UFunction* Function)
{
	// Abort if invalid param
	if (!Function)
	{
		return nullptr;
	}

	// Get outermost super function
	while (const UFunction* SuperFunction = Function->GetSuperFunction())
	{
		Function = SuperFunction;
	}

	// Get that function's class
	UClass* OwnerClass = Function->GetOwnerClass() && Function->GetOwnerClass()->GetAuthoritativeClass() ? Function->GetOwnerClass()->GetAuthoritativeClass() : Function->GetOwnerClass();

	// Consider case where a blueprint implements an interface function
	if (const UBlueprintGeneratedClass* BPGC = Cast<UBlueprintGeneratedClass>(OwnerClass))
	{
		const FName FunctionName = Function->GetFName();
		for (const FImplementedInterface& Interface : BPGC->Interfaces)
		{
			if (!Interface.Class)
			{
				continue;
			}

			if (UFunction* InterfaceFunction = Interface.Class->FindFunctionByName(FunctionName))
			{
				if (InterfaceFunction->IsSignatureCompatibleWith(Function))
				{
					OwnerClass = Interface.Class;
					break;
				}
			}
		}
	}

	return OwnerClass;
}

bool FindInBlueprintsHelpers::ConstructSearchTermFromFunction(const UFunction* Function, FString& SearchTerm)
{
	if (!Function)
	{
		return false;
	}

	const UClass* FuncOriginClass = GetFunctionOriginClass(Function);
	if (!FuncOriginClass)
	{
		return false;
	}

	const FString FunctionNativeName = Function->GetName();
	const FString TargetTypeName = FuncOriginClass->GetPathName();
	SearchTerm = FString::Printf(TEXT("Nodes(\"Native Name\"=+\"%s\" && (Pins(Name=Target && ObjectClass=+\"%s\") || FuncOriginClass=+\"%s\"))"), *FunctionNativeName, *TargetTypeName, *TargetTypeName);
	return true;
}

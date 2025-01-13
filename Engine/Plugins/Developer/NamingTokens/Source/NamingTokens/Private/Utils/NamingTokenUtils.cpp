// Copyright Epic Games, Inc. All Rights Reserved.

#include "NamingTokenUtils.h"

#include "NamingTokens.h"

#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"

UFunction* UE::NamingTokens::Utils::Private::GetProcessTokenFunctionSignature()
{
	UFunction* FunctionSignature = UNamingTokens::StaticClass()->FindFunctionByName(UNamingTokens::GetProcessTokenTemplateFunctionName());
	check(FunctionSignature);
	return FunctionSignature;
}

bool UE::NamingTokens::Utils::Private::ValidateTokenFunction(const UFunction* InFunction)
{
	check(InFunction);
	const UFunction* FunctionSignature = GetProcessTokenFunctionSignature();
	return InFunction->IsSignatureCompatibleWith(FunctionSignature,
				/* Ignore CPF_ReturnParm for inconsistency between native and BP return params. */
				UFunction::GetDefaultIgnoredSignatureCompatibilityFlags() | CPF_ReturnParm)
				&& InFunction->HasAnyFunctionFlags(FUNC_BlueprintCallable)
				&& !InFunction->HasAnyFunctionFlags(FUNC_Private);
}

FString UE::NamingTokens::Utils::Private::CreateBaseTokenFunctionName(const FString& InTokenKey)
{
	return TEXT("ProcessToken_") + InTokenKey;
}

FName UE::NamingTokens::Utils::Private::CreateNewTokenGraph(UBlueprint* InBlueprint, const FString& InTokenKey)
{
	check(InBlueprint);
	
	const FString BaseName = CreateBaseTokenFunctionName(InTokenKey);
	const FName FunctionName = FBlueprintEditorUtils::GenerateUniqueGraphName(InBlueprint, BaseName);

	InBlueprint->Modify();
		
	UEdGraph* NewGraph = FBlueprintEditorUtils::CreateNewGraph(InBlueprint, FunctionName, UEdGraph::StaticClass(), UEdGraphSchema_K2::StaticClass());
	
	UFunction* FunctionSignature = GetProcessTokenFunctionSignature();
		
	FBlueprintEditorUtils::AddFunctionGraph<UFunction>(InBlueprint, NewGraph, /*bIsUserCreated=*/ true, FunctionSignature);
	FKismetEditorUtilities::BringKismetToFocusAttentionOnObject(NewGraph);

	return FunctionName;
}

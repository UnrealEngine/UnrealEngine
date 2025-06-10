// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimNextControllerBase.h"
#include "AnimNextSharedVariableNode.h"
#include "Variables/AnimNextSharedVariables.h"

UAnimNextSharedVariableNode* UAnimNextControllerBase::AddAssetSharedVariableNode(const UAnimNextSharedVariables* InAsset, const FName& InVariableName, const FString& InCPPType, UObject* InCPPTypeObject, bool bIsGetter, const FString& InDefaultValue, const FVector2D& InPosition, const FString& InNodeName, bool bSetupUndoRedo, bool bPrintPythonCommand)
{
	if (InAsset == nullptr)
	{
		ReportError(TEXT("Invalid asset supplied to AddAssetSharedVariableNode."));
		return nullptr;
	}

	return AddSharedVariableNode(InAsset->GetPathName(), InVariableName, InCPPType, InCPPTypeObject, bIsGetter, InDefaultValue, InPosition, InNodeName, bSetupUndoRedo, bPrintPythonCommand);
}

UAnimNextSharedVariableNode* UAnimNextControllerBase::AddStructSharedVariableNode(const UScriptStruct* InStruct, const FName& InVariableName, const FString& InCPPType, UObject* InCPPTypeObject, bool bIsGetter, const FString& InDefaultValue, const FVector2D& InPosition, const FString& InNodeName, bool bSetupUndoRedo, bool bPrintPythonCommand)
{
	if (InStruct == nullptr)
	{
		ReportError(TEXT("Invalid struct supplied to AddStructSharedVariableNode."));
		return nullptr;
	}

	return AddSharedVariableNode(InStruct->GetPathName(), InVariableName, InCPPType, InCPPTypeObject, bIsGetter, InDefaultValue, InPosition, InNodeName, bSetupUndoRedo, bPrintPythonCommand);
}

UAnimNextSharedVariableNode* UAnimNextControllerBase::AddSharedVariableNode(const FString& InSourceObjectPath, const FName& InVariableName, const FString& InCPPType, UObject* InCPPTypeObject, bool bIsGetter, const FString& InDefaultValue, const FVector2D& InPosition, const FString& InNodeName, bool bSetupUndoRedo, bool bPrintPythonCommand)
{
	UObject* SourceObject = nullptr;
	if (!InSourceObjectPath.IsEmpty())
	{
		SourceObject = RigVMTypeUtils::FindObjectFromCPPTypeObjectPath<UObject>(InSourceObjectPath);
		if (SourceObject == nullptr)
		{
			return nullptr;
		}
	}

	UAnimNextSharedVariableNode* VariableNode = CastChecked<UAnimNextSharedVariableNode>(AddVariableNode(InVariableName, UAnimNextSharedVariableNode::StaticClass(), InCPPType, InCPPTypeObject, bIsGetter, InDefaultValue, InPosition, InNodeName, bSetupUndoRedo, bPrintPythonCommand), ECastCheckedType::Type::NullAllowed);
	if (VariableNode == nullptr)
	{
		return nullptr;
	}

	if (const UAnimNextSharedVariables* Asset = Cast<UAnimNextSharedVariables>(SourceObject))
	{
		VariableNode->Type = EAnimNextSharedVariablesType::Asset;
		VariableNode->Asset = Asset;
	}
	else if (const UScriptStruct* Struct = Cast<UScriptStruct>(SourceObject))
	{
		VariableNode->Type = EAnimNextSharedVariablesType::Struct;
		VariableNode->Struct = Struct;
	}
	else
	{
		return nullptr;
	}

	return VariableNode;
}

void UAnimNextControllerBase::ReplaceVariableNodeWithSharedVariableNode(URigVMVariableNode* InVariableNode, FName InNewVariableName, const UObject* InAssetOrStruct)
{
	check(InVariableNode);
	check(InAssetOrStruct);
	check(InNewVariableName != NAME_None);

	UAnimNextSharedVariableNode* SharedVariableNode = AddSharedVariableNode(InAssetOrStruct->GetPathName(), InNewVariableName, InVariableNode->GetCPPType(), InVariableNode->GetCPPTypeObject(), InVariableNode->IsGetter(), InVariableNode->GetDefaultValue(), InVariableNode->GetPosition(), FString(), false, false);
	if (SharedVariableNode)
	{
		if (!InVariableNode->IsGetter())
		{
			RewireLinks(InVariableNode->GetValuePin(), SharedVariableNode->GetValuePin(), true, false);
			RewireLinks(InVariableNode->FindExecutePin(), SharedVariableNode->FindExecutePin(), true, false);
			RewireLinks(InVariableNode->FindExecutePin(), SharedVariableNode->FindExecutePin(), false, false);
		}
		else
		{
			RewireLinks(InVariableNode->GetValuePin(), SharedVariableNode->GetValuePin(), false, false);
		}
		RemoveNode(InVariableNode, false, false);
	}
}
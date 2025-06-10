// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RigVMModel/RigVMController.h"
#include "AnimNextControllerBase.generated.h"

class UAnimNextSharedVariables;
class UAnimNextSharedVariableNode;
class UAnimNextRigVMAssetEditorData;

/**
  * Implements AnimNext RigVM controller extensions
  */
UCLASS(MinimalAPI)
class UAnimNextControllerBase : public URigVMController
{
	GENERATED_BODY()

public:
	// Add a shared variable from the specified asset
	UFUNCTION(BlueprintCallable, Category = RigVMController)
	ANIMNEXTUNCOOKEDONLY_API UAnimNextSharedVariableNode* AddAssetSharedVariableNode(const UAnimNextSharedVariables* InAsset, const FName& InVariableName, const FString& InCPPType, UObject* InCPPTypeObject, bool bIsGetter, const FString& InDefaultValue, const FVector2D& InPosition = FVector2D::ZeroVector, const FString& InNodeName = TEXT(""), bool bSetupUndoRedo = true, bool bPrintPythonCommand = false);

	// Add a shared variable from the specified struct
	UFUNCTION(BlueprintCallable, Category = RigVMController)
	ANIMNEXTUNCOOKEDONLY_API UAnimNextSharedVariableNode* AddStructSharedVariableNode(const UScriptStruct* InStruct, const FName& InVariableName, const FString& InCPPType, UObject* InCPPTypeObject, bool bIsGetter, const FString& InDefaultValue, const FVector2D& InPosition = FVector2D::ZeroVector, const FString& InNodeName = TEXT(""), bool bSetupUndoRedo = true, bool bPrintPythonCommand = false);

	// Add a shared variable from the specified source object
	ANIMNEXTUNCOOKEDONLY_API UAnimNextSharedVariableNode* AddSharedVariableNode(const FString& InSourceObjectPath, const FName& InVariableName, const FString& InCPPType, UObject* InCPPTypeObject, bool bIsGetter, const FString& InDefaultValue, const FVector2D& InPosition, const FString& InNodeName, bool bSetupUndoRedo, bool bPrintPythonCommand);

private:
	friend UAnimNextRigVMAssetEditorData;

	// Helper function to upgrade older assets
	void ReplaceVariableNodeWithSharedVariableNode(URigVMVariableNode* InVariableNode, FName InNewVariableName, const UObject* InAssetOrStruct);
};

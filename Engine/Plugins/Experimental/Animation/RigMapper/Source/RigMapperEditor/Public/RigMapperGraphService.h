// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RigMapperGraphScriptTypes.h"

#define UE_API RIGMAPPEREDITOR_API

class URigMapperDefinition;

/** Editor graph edit and selection operations for RigMapper definitions. */
class FRigMapperGraphService
{
public:
	static UE_API FRigMapperScriptGraphEditResult AddNode(URigMapperDefinition* Definition, const FRigMapperScriptNodeSpec& Spec);
	static UE_API FRigMapperScriptGraphEditResult RemoveNode(URigMapperDefinition* Definition, const FString& Name);
	static UE_API FRigMapperScriptGraphEditResult RenameNode(URigMapperDefinition* Definition, const FString& OldName, const FString& NewName);
	static UE_API FRigMapperScriptGraphEditResult Connect(URigMapperDefinition* Definition, const FRigMapperScriptLinkSpec& Link);
	static UE_API FRigMapperScriptGraphEditResult Disconnect(URigMapperDefinition* Definition, const FString& Name, int32 InputIndex);
	static UE_API FRigMapperScriptGraphEditResult SetNodePosition(URigMapperDefinition* Definition, const FString& Name, double X, double Y);
	static UE_API FRigMapperScriptGraphEditResult SetWeightedSum(URigMapperDefinition* Definition, const FString& Name,
		const TArray<FRigMapperScriptWeightedInput>& Inputs, bool bSetRange, const FRigMapperFeatureRange& Range);
	static UE_API FRigMapperScriptGraphEditResult SetSdkKeys(URigMapperDefinition* Definition, const FString& Name,
		const TArray<FRigMapperSdkKey>& Keys);
	static UE_API FRigMapperScriptGraphEditResult SetMathOp(URigMapperDefinition* Definition, const FString& Name,
		ERigMapperMathOperation Operation, const TArray<FRigMapperScriptMathOperand>& Operands);
	static UE_API FRigMapperScriptSelectionResult SelectNodes(URigMapperDefinition* Definition, const TArray<FString>& Names);
	static UE_API FRigMapperScriptSelectionResult FocusNode(URigMapperDefinition* Definition, const FString& Name);
};

#undef UE_API

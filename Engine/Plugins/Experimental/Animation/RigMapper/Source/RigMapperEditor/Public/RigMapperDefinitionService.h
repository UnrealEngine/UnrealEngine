// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RigMapperAssetScriptTypes.h"
#include "RigMapperDefinitionScriptTypes.h"

#define UE_API RIGMAPPEREDITOR_API

class URigMapperDefinition;

/** Read-only inspection and evaluation operations for RigMapper definitions. */
class FRigMapperDefinitionService
{
public:
	static UE_API FString DescribeDefinition(URigMapperDefinition* Definition);
	static UE_API FRigMapperScriptDocumentInfo GetDocument(URigMapperDefinition* Definition);
	static UE_API FRigMapperScriptNodeList ListNodes(URigMapperDefinition* Definition, const FString& NameFilter,
		int32 Offset = 0, int32 Limit = 0);
	static UE_API FRigMapperScriptValidationReport ValidateDefinition(URigMapperDefinition* Definition);
	static UE_API FRigMapperScriptEvaluateResult EvaluateDefinition(URigMapperDefinition* Definition,
		const TArray<FRigMapperScriptSample>& Inputs);
	static UE_API FRigMapperScriptAssetList ListDefinitions(const FString& PathFilter);
};

#undef UE_API

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "RigMapperAssetScriptTypes.h"
#include "RigMapperAuthoringScriptTypes.h"

#define UE_API RIGMAPPEREDITOR_API

class URigMapperDefinition;

/** Editor-only asset lifecycle operations for RigMapper definitions. */
class FRigMapperAssetService
{
public:
	static UE_API FRigMapperScriptAssetInfo CreateDefinition(const FString& AssetPath, bool bOpenEditor = false, bool bOpenPosePairs = false);
	static UE_API FRigMapperScriptAssetInfo OpenPosePairs(URigMapperDefinition* Definition);
	static UE_API TArray<FRigMapperScriptSelectedAsset> GetContentBrowserSelection();
	static UE_API FRigMapperScriptAssetInfo OpenDefinition(URigMapperDefinition* Definition);
	static UE_API FRigMapperScriptAssetInfo OpenDefinitionAtPath(const FString& AssetPath);
	static UE_API FRigMapperScriptAssetInfo CloseDefinition(URigMapperDefinition* Definition, bool bDiscardUnapplied = false);
	static UE_API FRigMapperScriptAssetInfo SaveDefinition(URigMapperDefinition* Definition);
	static UE_API FRigMapperScriptAssetInfo DuplicateDefinition(URigMapperDefinition* Definition, const FString& NewAssetPath);
	static UE_API FRigMapperScriptAssetInfo DeleteDefinition(URigMapperDefinition* Definition, bool bForce = false, bool bDiscardUnapplied = false);
};

#undef UE_API

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Variables/AnimNextSharedVariables_EditorData.h"

#include "UAFAnimTree_EditorData.generated.h"

#define UE_API UAFANIMNODEUNCOOKEDONLY_API

/** Editor data for UAF Anim Node Trees */
UCLASS(MinimalAPI)
class UUAFAnimTree_EditorData : public UUAFSharedVariables_EditorData
{
	GENERATED_BODY()
	
public:
	UE_API UUAFAnimTree_EditorData();
};


#undef UE_API

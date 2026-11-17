// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once


#include "PCGDeterminismTestBlueprintBase.generated.h"

struct FDeterminismTestResult;

class UPCGNode;

UCLASS(MinimalAPI, Abstract, BlueprintType, Blueprintable, hidecategories = (Object))
class UPCGDeterminismTestBlueprintBase : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, CallInEditor, Category = Determinism)
	PCG_API void ExecuteTest(const UPCGNode* InPCGNode, UPARAM(ref)FDeterminismTestResult& InOutTestResult);
};

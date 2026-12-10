// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "DataConsoleVariableDefinition.h"
#include "DataConsoleVariableAsset.generated.h"

// Data asset that defines a set of console variables.
// Data-driven CVars behave like any other CVar, i.e. use IConsoleManager::Get().FindConsoleVariable.
// Data-driven CVars are registered at startup time in cooked/standalone builds.
UCLASS(BlueprintType)
class DATADRIVENCONSOLEVARIABLES_API UDataConsoleVariableAsset : public UDataAsset
{
	GENERATED_BODY()

public:
	// The console variables declared by this asset.
	UPROPERTY(EditAnywhere, Category = "Console Variables")
	TArray<FDataConsoleVariableDefinition> ConsoleVariables;
};

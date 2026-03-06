// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "ToolsetRegistry/UToolsetRegistry.h"

#include "EditorAppToolset.generated.h"

class FJsonObject;
class IConsoleObject;

/// Contains tools that query or modify the state of the Unreal Editor application.
UCLASS(BlueprintType)
class TOOLSETREGISTRY_API UEditorAppToolset : public UToolsetDefinition
{
	GENERATED_BODY()
public:
	/*
	 * Finds all console variables that contain a given name.
	 * @param Name The partial or full name to search for.
	 * @return A JSON dict with info about matching cvars.
	 */
	UFUNCTION(BlueprintCallable, Category = "EditorAppToolset")
	static FString SearchCVars(const FString& Name);

private:
	static TSharedPtr<FJsonObject> CVarToJson(IConsoleObject* CVar);

	friend class FEditorAppToolsetSpec;
};

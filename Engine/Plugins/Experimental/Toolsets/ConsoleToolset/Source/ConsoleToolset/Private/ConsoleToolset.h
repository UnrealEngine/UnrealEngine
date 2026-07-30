// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "ToolsetRegistry/ToolsetDefinition.h"

#include "ConsoleToolset.generated.h"

class FJsonObject;
class IConsoleObject;

/**
 * Drive engine console operations: read and write console variables (CVars).
 */
UCLASS(BlueprintType, MinimalAPI)
class UConsoleToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/*
	 * Finds all console variables that contain a given name.
	 * @param Name The partial or full name to search for.
	 * @return A JSON dict with info about matching cvars.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, AIAccessMode = "Read"), Category = "ConsoleToolset")
	static FString SearchCVars(const FString& Name);

	/*
	 * Reads the current value of a console variable as its canonical string
	 * representation (e.g. "true"/"false" for bools, "1.5" for floats).
	 * @param Name The name of the console variable.
	 * @return The current value as a string.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, AIAccessMode = "Read"), Category = "ConsoleToolset")
	static FString GetCVarValue(const FString& Name);

	/*
	 * Sets the value of a console variable. The value is parsed according to
	 * the variable's declared type.
	 * @param Name The name of the console variable.
	 * @param Value The new value as a string.
	 */
	UFUNCTION(meta = (AIRuntimeCallable, AIAccessMode = "Write"), Category = "ConsoleToolset")
	static void SetCVarValue(const FString& Name, const FString& Value);

private:
	static TSharedPtr<FJsonObject> CVarToJson(IConsoleObject* CVar);
};

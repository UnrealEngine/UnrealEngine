// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "CineAssemblyEditorFunctionLibrary.generated.h"

class UCineAssembly;

/**
 * When opening a level, these options tell us how to handle unsaved changes in the currently open level
 */
USTRUCT(BlueprintType)
struct FCineAssemblyLevelSaveOptions
{
	GENERATED_BODY()

	/** Whether the currently open level should be saved before opening a different level */
	UPROPERTY(BlueprintReadWrite, Category = CineAssembly)
	bool bSaveCurrentLevel = true;

	/** Whether the user should be prompted before saving the current level */
	UPROPERTY(BlueprintReadWrite, Category = CineAssembly, meta = (EditCondition = bSaveCurrentLevel))
	bool bPromptForUnsavedChanges = true;
};

/**
 * Library of functions that expose CineAssembly functionality to editor scripting
 */
UCLASS()
class UCineAssemblyEditorFunctionLibrary : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Opens a CineAssembly in Sequencer, and optionally opens its associated Level */
	UFUNCTION(BlueprintCallable, Category = CineAssembly, meta = (AdvancedDisplay = "SaveOptions"))
	static void OpenAssembly(UCineAssembly* CineAssembly, bool bOpenAssociatedLevel = true, FCineAssemblyLevelSaveOptions SaveOptions = FCineAssemblyLevelSaveOptions());

	/**
	 * Opens the Level associated with the input CineAssembly (if it has one).
	 * Returns false only if the input assembly was invalid, or if its associated level was valid but could not be opened.
	 */
	UFUNCTION(BlueprintCallable, Category = CineAssembly, meta = (AdvancedDisplay = "SaveOptions"))
	static bool OpenAssociatedLevel(UCineAssembly* CineAssembly, FCineAssemblyLevelSaveOptions SaveOptions = FCineAssemblyLevelSaveOptions());
};

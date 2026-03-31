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
 * Options for handling the duplication of subsequences that live outside of the source assembly's content tree
 */
UENUM(BlueprintType)
enum class EDuplicateExternalSequencePreference : uint8
{
	DuplicateIntoAssemblyFolder UMETA(ToolTip = "Duplicate external subsequences into the same folder as the duplicate assembly"),
	DuplicateIntoOriginalFolder UMETA(ToolTip = "Duplicate external subsequences into the same folder as the original subsequence"),
	DoNotDuplicate              UMETA(ToolTip = "Do not duplicate external subsequences. Maintain the reference to the original subsequence.")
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

	/**
	 * Duplicates a CineAssembly asset at the specified path.
	 *
	 * @param SourceAssembly               The assembly to duplicate
	 * @param DuplicatePath                The content browser path where the duplicate should be created
	 * @param Metadata                     Optional metadata overrides to apply to the duplicated assembly (key/value string pairs)
	 * @param bDuplicateSubsequences       If true, recursively duplicate all descendant subsequences. If false, subsequences will reference the same sequences as the source Assembly.
	 * @param NameOverride                 Optional name for the duplicate. If empty, the source assembly's name is used.
	 * @param ExternalSequencePreference   Options for handling the duplication of subsequences that live outside of the source assembly's content tree
	 * 
	 * @return The duplicated assembly, or nullptr if duplication failed
	 */
	UFUNCTION(BlueprintCallable, Category = CineAssembly, meta = (AutoCreateRefTerm = "Metadata", AdvancedDisplay = "ExternalSequencePreference"))
	static UCineAssembly* DuplicateAssembly(UCineAssembly* SourceAssembly, const FString& DuplicatePath, const TMap<FString, FString>& Metadata, bool bDuplicateSubsequences = true, const FString& NameOverride = FString(), EDuplicateExternalSequencePreference ExternalSequencePreference = EDuplicateExternalSequencePreference::DuplicateIntoAssemblyFolder);

	/** Applies each metadata key/value pair in the input map to the input Assembly */
	UFUNCTION(BlueprintCallable, Category = CineAssembly, meta = (AutoCreateRefTerm = "Metadata"))
	static void AddMetadataToAssembly(UCineAssembly* Assembly, const TMap<FString, FString>& Metadata);
};

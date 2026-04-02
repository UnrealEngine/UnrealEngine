// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"

#include "MovieSceneSubAssemblySection.h"
#include "MovieSceneSubAssemblyTrack.h"

#include "CineAssemblyEditorFunctionLibrary.generated.h"

class UCineAssembly;
class UCineAssemblySchema;
class UTexture2D;

/**
 * When opening a level, these options tell us how to handle unsaved changes in the currently open level
 */
USTRUCT(BlueprintType)
struct FCineAssemblyLevelSaveOptions
{
	GENERATED_BODY()

	/** Whether the currently open level should be saved before opening a different level */
	UPROPERTY(BlueprintReadWrite, Category = "Cine Assembly Tools")
	bool bSaveCurrentLevel = true;

	/** Whether the user should be prompted before saving the current level */
	UPROPERTY(BlueprintReadWrite, Category = "Cine Assembly Tools", meta = (EditCondition = bSaveCurrentLevel))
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
	UFUNCTION(BlueprintCallable, Category = "Cine Assembly Tools", meta = (AdvancedDisplay = "SaveOptions"))
	static void OpenAssembly(UCineAssembly* CineAssembly, bool bOpenAssociatedLevel = true, FCineAssemblyLevelSaveOptions SaveOptions = FCineAssemblyLevelSaveOptions());

	/**
	 * Opens the Level associated with the input CineAssembly (if it has one).
	 * Returns false only if the input assembly was invalid, or if its associated level was valid but could not be opened.
	 */
	UFUNCTION(BlueprintCallable, Category = "Cine Assembly Tools", meta = (AdvancedDisplay = "SaveOptions"))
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
	UFUNCTION(BlueprintCallable, Category = "Cine Assembly Tools", meta = (AutoCreateRefTerm = "Metadata", AdvancedDisplay = "ExternalSequencePreference"))
	static UCineAssembly* DuplicateAssembly(UCineAssembly* SourceAssembly, const FString& DuplicatePath, const TMap<FString, FString>& Metadata, bool bDuplicateSubsequences = true, const FString& NameOverride = FString(), EDuplicateExternalSequencePreference ExternalSequencePreference = EDuplicateExternalSequencePreference::DuplicateIntoAssemblyFolder);

	/** Applies each metadata key/value pair in the input map to the input Assembly */
	UFUNCTION(BlueprintCallable, Category = "Cine Assembly Tools", meta = (AutoCreateRefTerm = "Metadata"))
	static void AddMetadataToAssembly(UCineAssembly* Assembly, const TMap<FString, FString>& Metadata);

	/**
	 * Creates a new CineAssemblySchema asset at the specified path.
	 *
	 * @param SchemaName              The name of the schema, used as the "assembly type" for assemblies made from it
	 * @param AssetPath               The content browser path where the schema should be created
	 * @param DefaultAssemblyName     The default name pattern for assemblies created from this schema
	 * @param RelativeAssemblyPath    The default path (relative to the content root) where assemblies created from this schema should be placed
	 * @param Description             A user-facing text description of the schema
	 * @param ParentSchema            Restricts assemblies made from this schema to only allow setting the Parent Assembly to an Assembly with this Parent Schema
	 * @param ThumbnailImage          The thumbnail image to use for this schema and assemblies built from it
	 * @param bIsDataOnly             Mark this schema as data-only
	 * @param bIsHidden               Hide this schema from the UI when creating new assemblies
	 *
	 * @return The new schema, or nullptr if creation failed
	 */
	UFUNCTION(BlueprintCallable, Category = "Cine Assembly Tools", meta = (AdvancedDisplay = "Description, ParentSchema, ThumbnailImage, bIsDataOnly, bIsHidden"))
	static UCineAssemblySchema* CreateSchema(
		const FString& SchemaName,
		const FString& AssetPath,
		const FString& DefaultAssemblyName = FString(),
		const FString& RelativeAssemblyPath = FString(),
		const FString& Description = FString(),
		UCineAssemblySchema* ParentSchema = nullptr,
		UTexture2D* ThumbnailImage = nullptr,
		bool bIsDataOnly = false,
		bool bIsHidden = false
	);

	/**
	 * Adds a new template SubAssembly track and section to a Schema's template sequence.
	 * When an Assembly is created from this Schema, a new sequence will be initialized from the provided template object.
	 *
	 * @param Schema             The schema whose template sequence will be modified
	 * @param TrackType          Whether this SubAssembly represents a Shot track or Subsequence track
	 * @param SubAssemblyName    The name for the new SubAssembly sequence
	 * @param RelativePath       The path (relative to the assembly root) where the new SubAssembly should be created
	 * @param TemplateObject     The template object (UCineAssemblySchema, UCineAssembly, or ULevelSequence) to use when initializing the SubAssembly
	 *
	 * @return The new SubAssemblySection, or null if creation failed
	 */
	UFUNCTION(BlueprintCallable, Category = "Cine Assembly Tools")
	static UMovieSceneSubAssemblySection* AddSubAssemblyTemplate(
		UCineAssemblySchema* Schema,
		ESubAssemblyTrackType TrackType = ESubAssemblyTrackType::SubsequenceTrack,
		const FString& SubAssemblyName = FString(),
		const FString& RelativePath = FString(),
		UPARAM(meta = (AllowedClasses = "/Script/LevelSequence.LevelSequence, /Script/CineAssemblyTools.CineAssembly, /Script/CineAssemblyTools.CineAssemblySchema"))
		UObject* TemplateObject = nullptr);

	/**
	 * Adds a new reference SubAssembly track and section to a Schema's template sequence.
	 * When an Assembly is created from this Schema, the section will reference the provided sequence directly.
	 *
	 * @param Schema             The schema whose template sequence will be modified
	 * @param TrackType          Whether this SubAssembly represents a Shot track or Subsequence track
	 * @param Sequence           The existing sequence (UCineAssembly or ULevelSequence) to reference
	 *
	 * @return The new SubAssemblySection, or null if creation failed
	 */
	UFUNCTION(BlueprintCallable, Category = "Cine Assembly Tools")
	static UMovieSceneSubAssemblySection* AddSubAssemblyReference(
		UCineAssemblySchema* Schema,
		ESubAssemblyTrackType TrackType = ESubAssemblyTrackType::SubsequenceTrack,
		UMovieSceneSequence* Sequence = nullptr);
};

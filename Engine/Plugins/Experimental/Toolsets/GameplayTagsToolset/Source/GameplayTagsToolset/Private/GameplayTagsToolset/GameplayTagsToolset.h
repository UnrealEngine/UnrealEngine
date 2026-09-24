// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "ToolsetRegistry/ToolsetDefinition.h"

#include "GameplayTagsToolset.generated.h"

/// Describes the properties of a gameplay tag.
USTRUCT(BlueprintType)
struct FGameplayTagInfo
{
	GENERATED_BODY()

	/// The developer comment describing the tag's purpose.
	UPROPERTY(BlueprintReadWrite, Category = "GameplayTag")
	FString Comment;

	/// The name of the INI source file that defines this tag (e.g. "MyPluginGameplayTags.ini").
	UPROPERTY(BlueprintReadWrite, Category = "GameplayTag")
	FString Source;

	/// The fully-qualified names of this tag's immediate children.
	UPROPERTY(BlueprintReadWrite, Category = "GameplayTag")
	TArray<FString> Children;
};

/// Result of a MoveTags call describing which tags were moved and which failed.
USTRUCT(BlueprintType)
struct FGameplayTagsMoveResult
{
	GENERATED_BODY()

	/// The fully-qualified names of tags that were successfully moved to the target source.
	UPROPERTY(BlueprintReadWrite, Category = "GameplayTag")
	TArray<FString> TagsMoved;

	/// The fully-qualified names of tags the module declined to move.
	UPROPERTY(BlueprintReadWrite, Category = "GameplayTag")
	TArray<FString> FailedToMoveTags;
};

/// Provides tools for reading and managing gameplay tags in INI tag source files via the project's GameplayTagsManager.
UCLASS(BlueprintType, Hidden)
class UGameplayTagsToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Returns gameplay tags registered in the project.
	 * @param ParentTag If non-empty, only tags that are descendants of this tag are returned.
	 *   For example, passing "Character.State" returns "Character.State.Dead",
	 *   "Character.State.Stunned", etc. Pass an empty string to return all tags.
	 * @return A sorted list of fully-qualified tag names.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "GameplayTags")
	static TArray<FString> ListTags(const FString& ParentTag);

	/**
	 * Returns detailed information about a specific gameplay tag.
	 * @param TagName The fully-qualified name of the tag, e.g. "Character.State.Dead".
	 * @return The tag's developer comment, source INI file, and immediate children.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "GameplayTags")
	static FGameplayTagInfo GetTagInfo(const FString& TagName);

	/**
	 * Adds a new gameplay tag to the project.
	 * This should ONLY be called after getting explicit direction or permission from the user.
	 * @param TagName The fully-qualified name of the tag to add, e.g. "Character.State.Dead".
	 * @param DevComment An optional developer comment describing the tag's purpose.
	 * @param TagSource The INI source to add the tag to. When empty, behavior is controlled
	 *   by the Gameplay Tags Toolset project setting "EmptySourcePolicy": either falls back
	 *   to the GameplayTagsManager's default source, or rejects the call.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "GameplayTags")
	static void AddTag(const FString& TagName, const FString& DevComment, const FString& TagSource);

	/**
	 * Removes a gameplay tag from the project.
	 * This should ONLY be called after getting explicit direction or permission from the user.
	 * @param TagName The fully-qualified name of the tag to remove, e.g. "Character.State.Dead".
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "GameplayTags")
	static void RemoveTag(const FString& TagName);

	/**
	 * Renames a gameplay tag, updating all references in the project.
	 * This should ONLY be called after getting explicit direction or permission from the user.
	 * @param OldTagName The fully-qualified name of the tag to rename.
	 * @param NewTagName The new fully-qualified name for the tag.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "GameplayTags")
	static void RenameTag(const FString& OldTagName, const FString& NewTagName);

	/**
	 * Moves a set of gameplay tags from their current INI source to a different one.
	 * This should ONLY be called after getting explicit direction or permission from the user.
	 * @param TagsToMove The fully-qualified names of the tags to move.
	 * @param TargetTagSource The INI source to move the tags into, e.g. "MyCoolPluginTags.ini".
	 * @return The tags the module reported as moved, and any it declined to move.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "GameplayTags")
	static FGameplayTagsMoveResult MoveTags(
		const TArray<FString>& TagsToMove, const FString& TargetTagSource);

	/**
	 * Returns all gameplay tags defined in a specific tag source.
	 * @param TagSource The INI source file name to list tags from, e.g. "MyPluginGameplayTags.ini".
	 * @return A sorted list of fully-qualified tag names explicitly defined in that source.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "GameplayTags")
	static TArray<FString> ListTagsInSource(const FString& TagSource);

	/**
	 * Returns assets that reference a gameplay tag.
	 * @param TagName The fully-qualified gameplay tag to search for, e.g. "Character.State.Dead".
	 * @return A list of full object paths to assets that reference the tag.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "GameplayTags")
	static TArray<FString> FindReferencersByTag(const FString& TagName);

	//~ Begin UToolsetDefinition Interface
	virtual TArray<FName> GetToolsToHide_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End UToolsetDefinition Interface
};

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Math/Vector.h"
#include "ToolsetRegistry/ToolsetDefinition.h"
#include "UObject/ScriptInterface.h"

#include "GameplayCueToolset.generated.h"

/// Describes a registered gameplay cue and its associated notify asset.
USTRUCT(BlueprintType)
struct FGameplayCueInfo
{
	GENERATED_BODY()

	/// The fully-qualified gameplay cue tag (e.g. "GameplayCue.Character.Death").
	UPROPERTY(BlueprintReadWrite, Category = "GameplayCue")
	FString Tag;

	/// The object path of the GameplayCueNotify Blueprint asset registered for exactly this tag
	/// (e.g. "/Game/Effects/GCN_Death.GCN_Death"). Empty if the tag has no notify of its own.
	UPROPERTY(BlueprintReadWrite, Category = "GameplayCue")
	FString NotifyAssetPath;
};

/// Provides tools for inspecting, executing, and managing gameplay cues and their notify assets.
UCLASS(BlueprintType, Hidden)
class UGameplayCueToolset : public UToolsetDefinition
{
	GENERATED_BODY()

public:
	/**
	 * Returns gameplay cue tags registered in the project.
	 * @param ParentTag If non-empty, only cues descending from this tag are returned.
	 *   For example, passing "GameplayCue.Character" returns all cues under that namespace.
	 *   Pass an empty string to return all tags under the "GameplayCue" root.
	 * @return A sorted list of fully-qualified gameplay cue tag names.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "GameplayCues")
	static TArray<FString> ListCues(const FString& ParentTag);

	/**
	 * Returns information about a specific gameplay cue, including its notify asset. Only notifies
	 * in the project's gameplay cue notify paths are known.
	 * @param CueTag The fully-qualified gameplay cue tag, e.g. "GameplayCue.Character.Death".
	 * @return The cue's tag and notify asset path.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "GameplayCues")
	static FGameplayCueInfo GetCueInfo(const FString& CueTag);

	/**
	 * Executes a gameplay cue non-replicated on the currently selected actor in the editor.
	 * Useful for previewing cue effects without network replication.
	 * Requires a PIE session or a configured GameplayCueManager to produce visible results.
	 * @param CueTag The fully-qualified tag of the cue to execute, e.g. "GameplayCue.Character.Death".
	 * @param NormalizedMagnitude A normalized (0.0-1.0) magnitude value passed to the cue.
	 * @param Location World-space location parameter passed to the cue.
	 * @param Normal World-space direction parameter passed to the cue.
	 * @return True if the cue was dispatched.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Execute"), Category = "GameplayCues")
	static bool ExecuteCueOnSelectedActor(
		const FString& CueTag, float NormalizedMagnitude, FVector Location, FVector Normal);

	/**
	 * Creates a new GameplayCueNotify Blueprint asset at the specified content browser location.
	 * This should ONLY be called after getting explicit direction or permission from the user.
	 * @param CueTag The gameplay cue tag the notify should respond to.
	 *   The tag must already exist; create it first with AddCueTag if needed.
	 * @param PackagePath The content browser folder for the asset, e.g. "/Game/Effects/Cues".
	 *   Must be in one of the project's gameplay cue notify paths.
	 * @param AssetName The file name for the new asset, e.g. "GCN_CharacterDeath".
	 * @param bIsActor If true, creates a GameplayCueNotify_Actor (spawned actor in the world).
	 *   If false, creates a GameplayCueNotify_Static (instant effect, no spawned actor).
	 * @return The object path of the created asset, or an empty string on failure.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "GameplayCues")
	static FString CreateCueNotifyAsset(
		const FString& CueTag, const FString& PackagePath,
		const FString& AssetName, bool bIsActor);

	/**
	 * Adds a new gameplay cue tag to the project.
	 * This should ONLY be called after getting explicit direction or permission from the user.
	 * @param CueTag The fully-qualified tag to add. Must begin with "GameplayCue."
	 *   (e.g. "GameplayCue.Character.Death").
	 * @param Comment An optional developer comment describing the cue's purpose.
	 * @return True if the tag was added successfully.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "GameplayCues")
	static bool AddCueTag(const FString& CueTag, const FString& Comment = TEXT(""));

	/**
	 * Removes a gameplay cue tag from the project.
	 * This should ONLY be called after getting explicit direction or permission from the user.
	 * @param CueTag The fully-qualified cue tag to remove (e.g. "GameplayCue.Character.Death").
	 * @return True if the tag was removed successfully.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "GameplayCues")
	static bool RemoveCueTag(const FString& CueTag);

	/**
	 * Returns gameplay cue tags that have no GameplayCueNotify of their own.
	 * A tag can also be handled by a gameplay cue event; FindUnhandledCueTags leaves those tags out.
	 * @return A sorted list of gameplay cue tag names.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "GameplayCues")
	static TArray<FString> FindCueTagsWithoutNotifies();

	/**
	 * Returns the classes that handle a gameplay cue through a gameplay cue event: a compiled function named
	 * after the tag or after the tag with "." replaced by "_" (e.g. "GameplayCue_Character_Death"), which
	 * objects of the class that declares it and of every class deriving from it run. Each such class is
	 * listed once, by the class that declares the function: a Blueprint deriving from a class the project
	 * registers as handling gameplay cue events (IGameplayAbilitiesEditorModule's
	 * GetGameplayCueInterfaceClassesDelegate), or the Blueprint or native class it inherits the function
	 * from, or a native class deriving from a registered class. Only events for this exact tag count, not
	 * events for a parent tag. Searches /Game/ for Blueprints as the Gameplay Cue Editor does, and loads the
	 * Blueprints it finds, so it can be slow in a large project; it shows its progress and can be cancelled.
	 * Returns nothing if the project registers no such classes.
	 * @param CueTag The fully-qualified gameplay cue tag, e.g. "GameplayCue.Character.Death".
	 * @return A sorted list of Blueprint object paths (e.g. "/Game/Characters/BP_Hero.BP_Hero") and native
	 *   class paths (e.g. "/Script/MyGame.MyCharacter").
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "GameplayCues")
	static TArray<FString> GetCueEventHandlers(const FString& CueTag);

	/**
	 * Returns gameplay cue tags that have neither a GameplayCueNotify nor a gameplay cue event
	 * of their own (see GetCueEventHandlers, including its cost). A tag whose parent tag is handled is listed.
	 * @return A sorted list of gameplay cue tag names.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "GameplayCues")
	static TArray<FString> FindUnhandledCueTags();

	//~ Begin UToolsetDefinition Interface
	virtual bool IsToolsetHidden_Implementation(const TScriptInterface<IToolsetPermissionProvider>& Provider) const override;
	//~ End UToolsetDefinition Interface

private:
	friend class FGameplayCueToolsetSpec;

	// GetCueEventHandlers and FindUnhandledCueTags search SearchPath, so tests can use a folder of their own.
	static TArray<FString> GetCueEventHandlersInPath(const FString& CueTag, const FString& SearchPath);
	static TArray<FString> FindUnhandledCueTagsInPath(const FString& SearchPath);
};

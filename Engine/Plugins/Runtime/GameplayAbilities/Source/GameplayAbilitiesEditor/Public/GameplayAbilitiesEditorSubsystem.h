// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AttributeSet.h"
#include "EditorSubsystem.h"
#include "GameplayEffectTypes.h"
#include "GameplayTagContainer.h"
#include "Misc/FrameNumber.h"
#include "MovieSceneTimeUnit.h"
#include "Sequencer/MovieSceneGameplayCueSections.h"
#include "Templates/SubclassOf.h"
#include "GameplayAbilitiesEditorSubsystem.generated.h"

#define UE_API GAMEPLAYABILITIESEDITOR_API

class UGameplayCueTranslator;
class UGameplayEffect;
class UGameplayEffectComponent;

/** A translation of a gameplay cue tag by a Gameplay Cue Translator rule: one override the Gameplay Cue Editor lists under the tag it translates. */
USTRUCT(meta = (PythonType))
struct FGameplayCueTranslationInfo
{
	GENERATED_BODY()

	/** The tag the cue is translated into. It need not exist (see bTagExists). */
	UPROPERTY(meta = (PythonReadOnly))
	FName TranslatedTagName;

	/** The tag that is translated: the queried tag, or for a translation of a translation, the translated tag it is listed under. */
	UPROPERTY(meta = (PythonReadOnly))
	FName ParentTagName;

	/** Whether TranslatedTagName is an existing gameplay tag. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bTagExists = false;

	/** The Gameplay Cue Translator class whose rule makes the translation. */
	UPROPERTY(meta = (PythonReadOnly))
	TSubclassOf<UGameplayCueTranslator> TranslatorClass;

	/** The rule's description, as the Gameplay Cue Editor shows it. */
	UPROPERTY(meta = (PythonReadOnly))
	FString Description;

	/** The rule's tooltip, which tells where the rule comes from. */
	UPROPERTY(meta = (PythonReadOnly))
	FString ToolTip;
};

/** An entry of a Gameplay Tag Blueprint Property Map: a gameplay tag whose count updates a property. */
USTRUCT(meta = (PythonType))
struct FGameplayTagPropertyMappingInfo
{
	GENERATED_BODY()

	/** The gameplay tag being counted. */
	UPROPERTY(meta = (PythonReadOnly))
	FGameplayTag Tag;

	/** The name of the property the tag count updates. */
	UPROPERTY(meta = (PythonReadOnly))
	FName PropertyName;
};

/** A key of a Gameplay Cue trigger section in Sequencer: the frame it triggers its gameplay cue at, and the cue. */
USTRUCT(meta = (PythonType))
struct FGameplayCueTriggerKeyInfo
{
	GENERATED_BODY()

	/** The frame of the key, in the time unit it was asked for. */
	UPROPERTY(meta = (PythonReadOnly))
	FFrameNumber Frame;

	/** The gameplay cue the key triggers, and its parameters. */
	UPROPERTY(meta = (PythonReadOnly))
	FMovieSceneGameplayCueKey Value;
};

/**
 * Gameplay Ability System editing for scripts, for what the editor does through its attribute picker, Gameplay Effect details,
 * Gameplay Cue Editor, Gameplay Tag Blueprint Property Map details and the keys of Sequencer's Gameplay Cue trigger sections.
 * Functions taking a Gameplay Effect accept a Gameplay Effect Blueprint, its generated class, or a Gameplay Effect object
 * (such as a class default object); a Blueprint or class is edited through its class default object. Functions that change a
 * Gameplay Effect do not edit the class default object of a native class, such as GameplayEffect itself: Gameplay Effect
 * Blueprints deriving from it would inherit the change, as no details panel offers it.
 */
UCLASS(MinimalAPI)
class UGameplayAbilitiesEditorSubsystem : public UEditorSubsystem
{
	GENERATED_BODY()

public:
	/**
	 * Returns a reference to an attribute of an Attribute Set class, with its name and owner filled in as the attribute picker fills them in.
	 * Unlike the picker, it also accepts attributes hidden from it (HideInDetailsView).
	 */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|Attributes")
	UE_API FGameplayAttribute MakeGameplayAttribute(TSubclassOf<UAttributeSet> AttributeSetClass, FName AttributeName) const;

	/** Returns the attributes an Attribute Set class defines, including the ones the attribute picker hides (HideInDetailsView). */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|Attributes")
	UE_API TArray<FGameplayAttribute> GetGameplayAttributes(TSubclassOf<UAttributeSet> AttributeSetClass) const;

	/** Returns the name of the attribute a reference points at, or an empty string for an empty reference. */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|Attributes")
	UE_API FString GetGameplayAttributeName(const FGameplayAttribute& Attribute) const;

	/** Returns the class that defines the attribute a reference points at (usually an Attribute Set class), or None for an empty reference. */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|Attributes")
	UE_API UClass* GetGameplayAttributeOwnerClass(const FGameplayAttribute& Attribute) const;

	/** Returns the Gameplay Effect's components (the Components list of its details), in order; an empty entry of the list is None. */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayEffect")
	UE_API TArray<UGameplayEffectComponent*> GetGameplayEffectComponents(UObject* GameplayEffect) const;

	/** Returns the Gameplay Effect's first component of ComponentClass or a class derived from it, or None if it has none. */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayEffect")
	UE_API UGameplayEffectComponent* FindGameplayEffectComponent(UObject* GameplayEffect, TSubclassOf<UGameplayEffectComponent> ComponentClass) const;

	/**
	 * Adds a new component of ComponentClass to the Gameplay Effect, as adding one to its Components list does, and returns it
	 * so its settings can be edited. The addition is undoable. Adding one to a class default object also adds a copy to the loaded
	 * Gameplay Effects based on it whose components still match its own; other child Gameplay Effect Blueprints get it when the parent
	 * Blueprint is compiled.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayEffect")
	UE_API UGameplayEffectComponent* AddGameplayEffectComponent(UObject* GameplayEffect, TSubclassOf<UGameplayEffectComponent> ComponentClass);

	/**
	 * Removes a component from the Gameplay Effect that owns it, as removing it from its Components list does. The removal is undoable.
	 * A child Gameplay Effect Blueprint cannot remove a component its parent still lists (compiling would add it back); remove it from
	 * the parent instead. Removing one from a class default object also removes it from the loaded Gameplay Effects based on it
	 * whose components still match its own; ones whose components differ keep it as their own.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayEffect")
	UE_API void RemoveGameplayEffectComponent(UObject* GameplayEffect, UGameplayEffectComponent* Component);

	/**
	 * Returns the attribute captures a scoped modifier of the Gameplay Effect's execution can be backed by: the captures its
	 * Execution Calculation offers for scoped modifiers, as the scoped modifier's backing data list shows them.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayEffect")
	UE_API TArray<FGameplayEffectAttributeCaptureDefinition> GetScopedModifierCaptureOptions(UObject* GameplayEffect, int32 ExecutionIndex) const;

	/** Returns the temporary variables (transient aggregator identifiers) a scoped modifier of the Gameplay Effect's execution can be backed by. */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayEffect")
	UE_API FGameplayTagContainer GetScopedModifierTemporaryVariableOptions(UObject* GameplayEffect, int32 ExecutionIndex) const;

	/**
	 * Backs a scoped modifier of the Gameplay Effect's execution by an attribute capture, as choosing it in the scoped modifier's
	 * backing data list does. The capture (attribute, source and snapshot) must be one GetScopedModifierCaptureOptions returns.
	 * The change is undoable. On a class default object it also reaches the loaded Gameplay Effects based on it whose executions
	 * still match its own.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayEffect")
	UE_API void SetScopedModifierCapturedAttribute(UObject* GameplayEffect, int32 ExecutionIndex, int32 ModifierIndex,
		const FGameplayAttribute& Attribute, EGameplayEffectAttributeCaptureSource Source, bool bSnapshot);

	/**
	 * Backs a scoped modifier of the Gameplay Effect's execution by a temporary variable, as choosing it in the scoped modifier's
	 * backing data list does. The identifier must be one GetScopedModifierTemporaryVariableOptions returns. The change is undoable.
	 * On a class default object it also reaches the loaded Gameplay Effects based on it whose executions still match its own.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayEffect")
	UE_API void SetScopedModifierTemporaryVariable(UObject* GameplayEffect, int32 ExecutionIndex, int32 ModifierIndex, FGameplayTag Identifier);

	/**
	 * Returns the translations Gameplay Cue Translators make of a gameplay cue tag, as the Gameplay Cue Editor lists them under the tag,
	 * followed in turn by the translations of each translated tag. Only translations that lead to an existing tag are listed (a tag
	 * that does not exist can be a step on the way, with bTagExists false), unless bIncludePossibleTags is set: then translations into
	 * tags that could exist are listed too, as with the editor's option to show all possible overrides. Like each refresh of the Gameplay
	 * Cue Editor, each call rebuilds the Gameplay Cue Manager's translation table; with bIncludePossibleTags it builds the table of possible
	 * tags and then the runtime table again.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayCue")
	UE_API TArray<FGameplayCueTranslationInfo> GetGameplayCueTranslations(FGameplayTag CueTag, bool bIncludePossibleTags = false) const;

	/**
	 * Returns the keys of a Gameplay Cue trigger section, in order of their frames. A key between two display-rate frames (as dragging it
	 * without snapping leaves it) reads as the frame before it; read it in tick resolution to find exactly where it is.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayCue")
	UE_API TArray<FGameplayCueTriggerKeyInfo> GetGameplayCueTriggerKeys(UMovieSceneGameplayCueTriggerSection* Section,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate) const;

	/**
	 * Keys a gameplay cue trigger at Frame on a Gameplay Cue trigger section, as keying the section in Sequencer does, and returns the key's
	 * index: a key the section already has at that frame gets the new cue, otherwise a key is added. The cue may be left empty, as a key added
	 * in Sequencer is, and set later. A bounded section grows to include the frame, as keying it in Sequencer grows it. The change is undoable.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayCue")
	UE_API int32 AddGameplayCueTriggerKey(UMovieSceneGameplayCueTriggerSection* Section, FFrameNumber Frame, const FMovieSceneGameplayCueKey& Value,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/** Sets the cue of the key at Index of a Gameplay Cue trigger section, leaving the key where it is. The change is undoable. */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayCue")
	UE_API void SetGameplayCueTriggerKeyValue(UMovieSceneGameplayCueTriggerSection* Section, int32 Index, const FMovieSceneGameplayCueKey& Value);

	/**
	 * Moves the key at Index of a Gameplay Cue trigger section to Frame, as dragging it in Sequencer does, and returns the key's new index, which
	 * changes when the key moves past others or a key before it is replaced. Keys the section has at Frame are removed, as dropping a dragged
	 * key there in Sequencer removes them. A bounded section grows to include the frame, as moving a key in Sequencer grows it. The change is undoable.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayCue")
	UE_API int32 SetGameplayCueTriggerKeyFrame(UMovieSceneGameplayCueTriggerSection* Section, int32 Index, FFrameNumber Frame,
		EMovieSceneTimeUnit TimeUnit = EMovieSceneTimeUnit::DisplayRate);

	/** Removes the key at Index from a Gameplay Cue trigger section. The removal is undoable. */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayCue")
	UE_API void RemoveGameplayCueTriggerKey(UMovieSceneGameplayCueTriggerSection* Section, int32 Index);

	/**
	 * Returns the entries of a Gameplay Tag Blueprint Property Map, in order. Owner is a Blueprint or class (read through its class default
	 * object) or any object; MapPropertyName names a Gameplay Tag Blueprint Property Map property of the owner's class.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayTagBlueprintPropertyMap")
	UE_API TArray<FGameplayTagPropertyMappingInfo> GetGameplayTagPropertyMappings(UObject* Owner, FName MapPropertyName) const;

	/**
	 * Returns the names of the properties an entry of the owner's Gameplay Tag Blueprint Property Map can update, sorted, as the entry's
	 * property list offers them: the bool, integer and float (not double) properties of the owner's class that a Blueprint declares.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayTagBlueprintPropertyMap")
	UE_API TArray<FName> GetGameplayTagPropertyMappingOptions(UObject* Owner, FName MapPropertyName) const;

	/**
	 * Adds an entry mapping Tag to a property to the owner's Gameplay Tag Blueprint Property Map, as adding an entry and choosing its tag
	 * and property in the details does, and returns the entry's index. PropertyName must be one GetGameplayTagPropertyMappingOptions
	 * returns, and the map must not have an entry for Tag yet: only the first entry for a tag is updated. The addition is undoable.
	 * On a class default object it also reaches the loaded objects based on it whose map still matches its own.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayTagBlueprintPropertyMap")
	UE_API int32 AddGameplayTagPropertyMapping(UObject* Owner, FName MapPropertyName, FGameplayTag Tag, FName PropertyName);

	/**
	 * Removes the entry at Index from the owner's Gameplay Tag Blueprint Property Map. The removal is undoable. On a class default object
	 * it also reaches the loaded objects based on it whose map still matches its own.
	 */
	UFUNCTION(meta = (PythonCallable), Category = "GameplayAbilities|GameplayTagBlueprintPropertyMap")
	UE_API void RemoveGameplayTagPropertyMapping(UObject* Owner, FName MapPropertyName, int32 Index);
};

#undef UE_API

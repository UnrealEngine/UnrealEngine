// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AttributeSet.h"
#include "EditorSubsystem.h"
#include "GameplayEffectTypes.h"
#include "GameplayTagContainer.h"
#include "Templates/SubclassOf.h"
#include "GameplayAbilitiesEditorSubsystem.generated.h"

#define UE_API GAMEPLAYABILITIESEDITOR_API

class UGameplayEffect;
class UGameplayEffectComponent;

/**
 * Gameplay Ability System editing for scripts, for what the editor does through its attribute picker and Gameplay Effect details.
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
};

#undef UE_API

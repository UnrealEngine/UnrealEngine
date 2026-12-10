// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameplayCueTranslator.h"
#include "GameplayEffectExecutionCalculation.h"
#include "GameplayEffectTypes.h"
#include "GameplayAbilitiesEditorTestTypes.generated.h"

/**
 * Execution Calculation for the editor subsystem tests: captures Mana from the source and MaxMana (snapshotted) from the
 * target of UAbilitySystemTestAttributeSet, and hides MaxMana from scoped modifiers.
 */
UCLASS(HideDropdown)
class UGameplayAbilitiesEditorTestExecution : public UGameplayEffectExecutionCalculation
{
	GENERATED_BODY()

public:
	UGameplayAbilitiesEditorTestExecution();

	void SetTemporaryVariables(const FGameplayTagContainer& Identifiers)
	{
		ValidTransientAggregatorIdentifiers = Identifiers;
	}
};

/**
 * Gameplay Cue Translator for the editor subsystem tests, disabled unless a test enables it. Its rules translate GASEdTestHero into
 * GASEdTestSteel and into GASEdTestGhost, GASEdTestSteel into GASEdTestElite, and GASEdTestHero into GASEdTestHidden (a rule it marks as disabled).
 */
UCLASS(HideDropdown)
class UGameplayAbilitiesEditorTestCueTranslator : public UGameplayCueTranslator
{
	GENERATED_BODY()

public:
	static bool bEnabledForTests;

	virtual void GetTranslationNameSpawns(TArray<FGameplayCueTranslationNameSwap>& SwapList) const override;

	virtual bool IsEnabled() const override
	{
		return bEnabledForTests;
	}
};

/** Owner of Gameplay Tag Blueprint Property Maps for the editor subsystem tests; the tests' Blueprints deriving from it declare the mapped properties. */
UCLASS(Blueprintable, HideDropdown)
class UGameplayAbilitiesEditorTestTagMapOwner : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Test")
	FGameplayTagBlueprintPropertyMap TagMap;

	UPROPERTY(EditDefaultsOnly, Category = "Test")
	FGameplayTagBlueprintPropertyMap DefaultsOnlyTagMap;

	UPROPERTY(VisibleAnywhere, Category = "Test")
	FGameplayTagBlueprintPropertyMap ReadOnlyTagMap;

	/** Editable by its flags, but CanEditChange refuses it. */
	UPROPERTY(EditAnywhere, Category = "Test")
	FGameplayTagBlueprintPropertyMap LockedTagMap;

	/** A native integer, which an entry cannot map: only Blueprint variables can be. */
	UPROPERTY(EditAnywhere, Category = "Test")
	int32 NativeCount = 0;

#if WITH_EDITOR
	virtual bool CanEditChange(const FProperty* InProperty) const override;
#endif // WITH_EDITOR
};

/** Native class whose class default object has a property map owner as a default subobject, for the editor subsystem tests. */
UCLASS(HideDropdown)
class UGameplayAbilitiesEditorTestTagMapOwnerHolder : public UObject
{
	GENERATED_BODY()

public:
	UGameplayAbilitiesEditorTestTagMapOwnerHolder();

	UPROPERTY(VisibleAnywhere, Instanced, Category = "Test")
	TObjectPtr<UGameplayAbilitiesEditorTestTagMapOwner> Owner;
};

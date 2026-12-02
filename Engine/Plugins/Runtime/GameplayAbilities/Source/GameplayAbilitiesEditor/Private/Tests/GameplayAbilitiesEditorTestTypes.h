// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameplayEffectExecutionCalculation.h"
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

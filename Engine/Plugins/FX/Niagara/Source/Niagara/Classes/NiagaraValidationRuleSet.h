// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NiagaraValidationRule.h"
#include "NiagaraValidationRuleSet.generated.h"

/** A set of reusable validation rules to check Niagara System assets.
 * Once a number of rules are added to the rule set, it can be used either in effect types or configured as a global rule set in the Niagara plugin settings.
 */
UCLASS(BlueprintType, MinimalAPI)
class UNiagaraValidationRuleSet : public UObject
{
	GENERATED_BODY()
public:
	bool HasAnyRules(FName SourcePackageName = NAME_None) const
	{
		return ValidationRules.ContainsByPredicate([SourcePackageName](UNiagaraValidationRule* Rule) { return Rule && Rule->ShouldRun(SourcePackageName); });
	}

	UPROPERTY(EditAnywhere, Category = "Validation", Instanced)
	TArray<TObjectPtr<UNiagaraValidationRule>> ValidationRules;
};

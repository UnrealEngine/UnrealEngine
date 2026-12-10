// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationValidatorBase.h"

#include "AnimationValidationCatalogue.h"
#include "UObject/Class.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimationValidatorBase)

bool UAnimationValidatorBase::AcceptsAsset(const UObject& InAsset) const
{
	return InAsset.IsAsset() && InAsset.GetClass() == GetValidatedClass();
}

bool UAnimationValidatorBase::IsRuleEnabled(const FAnimationValidationRule& Rule) const
{
	return EnabledRuleIds.Contains(Rule.Id);
}

TArray<FName> UAnimationValidatorBase::GetEnabledRuleIds() const
{
	TArray<FName> Ids = EnabledRuleIds.Array();
	Ids.Sort([](const FName& A, const FName& B) { return A.LexicalLess(B); });

	return Ids;
}

void UAnimationValidatorBase::PostInitProperties()
{
	Super::PostInitProperties();

	ConfigureRules();
}

void UAnimationValidatorBase::ConfigureRules()
{
	// The abstract base has no validated class to take a column for
	if (GetClass()->HasAnyClassFlags(CLASS_Abstract))
	{
		return;
	}

	const UClass* ValidatedClass = GetValidatedClass();
	if (!ValidatedClass)
	{
		return;
	}

	// The validated class's column of every compiled catalogue: the applicability data decides, so a subclass validator
	// states nothing of its own
	using namespace UE::AnimationValidation::Catalogue;
	for (const FCompiledCatalogue& Compiled : GetCatalogues())
	{
		for (const FAnimationValidationRuleEntry& Entry : Compiled.Catalogue.Rules)
		{
			if (IsRuleApplicableTo(Compiled, Entry, *ValidatedClass))
			{
				EnabledRuleIds.Add(FName(*Entry.Id));
			}
		}
	}
}

void UAnimationValidatorBase::EnableRule(const FAnimationValidationRule& Rule)
{
	EnabledRuleIds.Add(Rule.Id);
}

void UAnimationValidatorBase::DisableRule(const FAnimationValidationRule& Rule)
{
	EnabledRuleIds.Remove(Rule.Id);
}

bool UAnimationValidatorBase::CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) const
{
	return InAsset && AcceptsAsset(*InAsset);
}

EDataValidationResult UAnimationValidatorBase::ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext)
{
	ValidateAnimationAsset(*InAsset, InContext);

	if (GetValidationResult() != EDataValidationResult::Invalid)
	{
		AssetPasses(InAsset);
	}

	return GetValidationResult();
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimationValidationRule.h"
#include "Containers/Set.h"
#include "EditorValidatorBase.h"
#include "UObject/NameTypes.h"

#include "AnimationValidatorBase.generated.h"

#define UE_API ANIMATIONVALIDATION_API

/**
 * Shared base for the animation asset validators. Each validator is for one asset class (GetValidatedClass) and runs
 * the rules the compiled catalogues apply to that class, settled once at init (ConfigureRules) from the catalogues'
 * applicability data; UE::AnimationValidation::Report only reports a rule the validator runs, so the rule groups are
 * plain checks with no enablement logic of their own, and a validator for a subclass derives from the base-class
 * validator, keeps the groups and gets its own column of the catalogue without stating anything.
 * A validator accepts an asset of exactly its class, never a subclass: every concrete class gets its own validator and
 * its own catalogue column, and an asset is reported by one animation validator. The data validation subsystem runs
 * every enabled validator that accepts an asset, so a project that derives its own validator for a class (to add checks
 * or to switch catalogue rules on or off in ConfigureRules) also switches the engine one off through the validator's
 * config flag (bIsConfigDisabled in its editor ini) if it wants a single report.
 */
UCLASS(MinimalAPI, Abstract)
class UAnimationValidatorBase : public UEditorValidatorBase
{
	GENERATED_BODY()

public:
	// Whether this validator reports the asset: it is an asset of exactly the validated class
	UE_API bool AcceptsAsset(const UObject& InAsset) const;

	// Whether the validator runs the rule
	UE_API bool IsRuleEnabled(const FAnimationValidationRule& Rule) const;

	// The rule ids this validator runs, sorted. The drift test compares them with the catalogue's applicability for the validated class
	UE_API TArray<FName> GetEnabledRuleIds() const;

protected:
	UE_API virtual void PostInitProperties() override;
	UE_API virtual bool CanValidateAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) const override;
	UE_API virtual EDataValidationResult ValidateLoadedAsset_Implementation(const FAssetData& InAssetData, UObject* InAsset, FDataValidationContext& InContext) override;

	// The asset class this validator is for; assets of a subclass belong to that subclass's own validator
	virtual const UClass* GetValidatedClass() const PURE_VIRTUAL(UAnimationValidatorBase::GetValidatedClass, return nullptr;);

	// The rules this validator runs, settled once per instance: every rule the compiled catalogues apply to the validated
	// class. A derived validator that wants a different set calls Super, then EnableRules / DisableRules with the
	// generated constants: a project's decision about its content, outside the catalogue, which stays the statement
	// about the type (the engine validators state nothing here; the drift test holds them to the catalogue column)
	UE_API virtual void ConfigureRules();

	template<typename... TRules>
	void EnableRules(const TRules&... Rules)
	{
		(EnableRule(Rules), ...);
	}

	template<typename... TRules>
	void DisableRules(const TRules&... Rules)
	{
		(DisableRule(Rules), ...);
	}

	// Record failures and warnings here; the base settles the pass/fail result afterwards
	virtual void ValidateAnimationAsset(UObject& InAsset, FDataValidationContext& InContext) {}

private:
	UE_API void EnableRule(const FAnimationValidationRule& Rule);
	UE_API void DisableRule(const FAnimationValidationRule& Rule);

	TSet<FName> EnabledRuleIds;
};

#undef UE_API

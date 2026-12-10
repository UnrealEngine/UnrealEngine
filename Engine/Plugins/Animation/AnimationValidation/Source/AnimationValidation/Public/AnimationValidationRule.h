// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AnimationValidationCatalogue.h"
#include "Internationalization/Text.h"
#include "UObject/NameTypes.h"

#define UE_API ANIMATIONVALIDATION_API

class UAnimationValidatorBase;
class UObject;

/**
 * One catalogue rule as a validator reports it: the id, the catalogue it belongs to and the severity the catalogue
 * assigns. Every rule is a compiled constant generated from its catalogue (UE::AnimationValidation::Rules::<Type>_nnnn
 * in the generated <Type>.catalogue.h), so a validator can only name a rule the catalogue lists, at the catalogue's
 * severity.
 */
struct FAnimationValidationRule
{
	// Stable catalogue id, <TYPE>-nnnn
	FName Id;
	// Catalogue the rule belongs to: the <Type> of Docs/Catalogue/<Type>.catalogue.json
	FName TypeName;
	EAnimationValidationRuleSeverity Severity = EAnimationValidationRuleSeverity::Error;
};

namespace UE::AnimationValidation
{
	// "<Id>: <Detail>", the message shape every catalogue rule reports with
	UE_API FText MakeRuleText(const FAnimationValidationRule& Rule, const FText& Detail);

	// Reports a broken rule at the catalogue severity (Error fails the asset, Warning warns, Info informs), if the validator runs
	// the rule; otherwise nothing happens, so rule groups check freely and the validator's rule set alone decides what is reported
	UE_API void Report(UAnimationValidatorBase& Validator, const UObject& Asset, const FAnimationValidationRule& Rule, const FText& Detail);
}

#undef UE_API

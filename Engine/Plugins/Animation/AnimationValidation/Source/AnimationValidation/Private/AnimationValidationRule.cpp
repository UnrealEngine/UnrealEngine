// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AnimationValidationRule.h"

#include "AnimationValidatorBase.h"
#include "AssetRegistry/AssetData.h"
#include "Logging/TokenizedMessage.h"

namespace UE::AnimationValidation
{
	FText MakeRuleText(const FAnimationValidationRule& Rule, const FText& Detail)
	{
		// Data validation appends ". (<validator>)" to every warning and error, so a detail that closes its sentence would print two periods
		FString DetailText = Detail.ToString();
		DetailText.TrimEndInline();
		DetailText.RemoveFromEnd(TEXT("."));
		return FText::Format(NSLOCTEXT("AnimationValidation", "RuleMessage", "{0}: {1}"), FText::FromName(Rule.Id), FText::FromString(DetailText));
	}

	void Report(UAnimationValidatorBase& Validator, const UObject& Asset, const FAnimationValidationRule& Rule, const FText& Detail)
	{
		// Like a log category's verbosity: the call site states the rule, the validator's rule set decides whether it is heard
		if (!Validator.IsRuleEnabled(Rule))
		{
			return;
		}

		const FText Text = MakeRuleText(Rule, Detail);
		switch (Rule.Severity)
		{
		case EAnimationValidationRuleSeverity::Error:
			Validator.AssetFails(&Asset, Text);
			break;
		case EAnimationValidationRuleSeverity::Warning:
			Validator.AssetWarning(&Asset, Text);
			break;
		case EAnimationValidationRuleSeverity::Info:
			Validator.AssetMessage(FAssetData(&Asset, FAssetData::ECreationFlags::SkipAssetRegistryTagsGathering), EMessageSeverity::Info, Text);
			break;
		}
	}
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EnhancedActionKeyMapping.h"

#include "HAL/IConsoleManager.h"
#include "Internationalization/Text.h"
#include "Misc/DataValidation.h"
#include "PlayerMappableKeySettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EnhancedActionKeyMapping)

#define LOCTEXT_NAMESPACE "ActionKeyMapping"

#if WITH_EDITOR
namespace UE::EnhancedInput
{
	static TAutoConsoleVariable<bool> CVarCheckForEmptyKeyMappingsDuringValidation
	(
		TEXT("EnhancedInput.Mappings.bCheckForEmptyKeyMappingsDuringValidation"),
		false,
		TEXT("When true, Enhanced Input key mappings will throw an error during validation if they are mapped to an empty key."),
		ECVF_Default
	);
}
#endif	// WITH_EDITOR

namespace UE::EnhancedInput
{
	static bool bIncludeSettingsInMappingEquality = true;
	static FAutoConsoleVariableRef CVarIncludeSettingsInMappingEquality
	(
		TEXT("EnhancedInput.Mappings.bIncludeSettingsInEquality"),
		bIncludeSettingsInMappingEquality,
		TEXT("When true (default), FEnhancedActionKeyMapping equality also compares SettingBehavior and ")
		TEXT("PlayerMappableKeySettings. Disable to restore the legacy comparison that ignored those fields, ")
		TEXT("which lets RebuildControlMappings revert a mapping that overrides its Player Mappable Key settings."),
		ECVF_Default
	);

	bool ShouldIncludeSettingsInMappingEquality()
	{
		return bIncludeSettingsInMappingEquality;
	}
}

UPlayerMappableKeySettings* FEnhancedActionKeyMapping::GetPlayerMappableKeySettings() const
{
	switch (SettingBehavior)
	{
		case EPlayerMappableKeySettingBehaviors::InheritSettingsFromAction:	
			return Action != nullptr ? Action->GetPlayerMappableKeySettings() : nullptr;
		case EPlayerMappableKeySettingBehaviors::OverrideSettings:			
			return PlayerMappableKeySettings;
		case EPlayerMappableKeySettingBehaviors::IgnoreSettings:				
			return nullptr;
	}
	return nullptr;
}

PRAGMA_DISABLE_DEPRECATION_WARNINGS
FEnhancedActionKeyMapping::FEnhancedActionKeyMapping(const UInputAction* InAction /*= nullptr*/, const FKey InKey /*= EKeys::Invalid*/)
	: Action(InAction)
	, Key(InKey)
	, bShouldBeIgnored(false)
	, bHasAlwaysTickTrigger(false)
{}
PRAGMA_ENABLE_DEPRECATION_WARNINGS

FName FEnhancedActionKeyMapping::GetMappingName() const
{
	if (IsPlayerMappable())
	{
		if (UPlayerMappableKeySettings* MappableKeySettings = GetPlayerMappableKeySettings())
		{
			return MappableKeySettings->MakeMappingName(this);
		}
	}
	return NAME_None;
}

const FText& FEnhancedActionKeyMapping::GetDisplayName() const
{
	if (UPlayerMappableKeySettings* MappableKeySettings = GetPlayerMappableKeySettings())
	{
		return MappableKeySettings->DisplayName;
	}
	return FText::GetEmpty();
}

const FText& FEnhancedActionKeyMapping::GetDisplayCategory() const
{
	if (UPlayerMappableKeySettings* MappableKeySettings = GetPlayerMappableKeySettings())
	{
		return MappableKeySettings->DisplayCategory;
	}
	return FText::GetEmpty();
}

bool FEnhancedActionKeyMapping::IsPlayerMappable() const
{
	return GetPlayerMappableKeySettings() != nullptr;
}

#if WITH_EDITOR
EDataValidationResult FEnhancedActionKeyMapping::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = EDataValidationResult::Valid;

	//Validate Action Reference.
	if (Action == nullptr)
	{
		Result = EDataValidationResult::Invalid;
		Context.AddError(LOCTEXT("NullInputAction", "A mapping cannot have an empty input action!"));
	}

	// Validate Settings.
	if (PlayerMappableKeySettings != nullptr)
	{
		Result = CombineDataValidationResults(Result, PlayerMappableKeySettings->IsDataValid(Context));
	}

	// Check for an invalid key mapping if enabled. Having an invalid key mapping is not technically disallowed by Enhanced Input, but 
	// can oftentimes having an invalid key mapping could be something that you want to track down because of some custom system you have
	// made for your game. This setting makes it really easy to track down any empty mappings! 
	if (UE::EnhancedInput::CVarCheckForEmptyKeyMappingsDuringValidation.GetValueOnAnyThread() && Key == EKeys::Invalid)
	{
		Result = EDataValidationResult::Invalid;
		
		FFormatNamedArguments Args;
		Args.Add(TEXT("ActionName"), FText::FromString(GetNameSafe(Action)));

		const FText ErrorMsg =
			FText::Format(
				LOCTEXT("MappedToInvalidKey", "Mapping to Input Action {ActionName}. \nEnhanced Input Key Mappings cannot be mapped to EKeys::Invalid when 'EnhancedInput.Mappings.bCheckForEmptyKeyMappingsDuringValidation' is true!"),
				Args);
		
		Context.AddError(ErrorMsg);
	}

	// Validate the triggers.
	for (const UInputTrigger* Trigger : Triggers)
	{
		if (Trigger != nullptr)
		{
			Result = CombineDataValidationResults(Result, Trigger->IsDataValid(Context));
		}
		else
		{
			Result = EDataValidationResult::Invalid;
			FFormatNamedArguments Args;
			Args.Add("InputActionName", FText::FromString(GetNameSafe(Action)));
			Context.AddError(FText::Format(LOCTEXT("NullInputTriggerWithAction", "There cannot be a null Input Trigger on a key mapping for Input Action '{InputActionName}'"), Args));
		}
	}

	// Validate the modifiers.
	for (const UInputModifier* Modifier : Modifiers)
	{
		if (Modifier != nullptr)
		{
			Result = CombineDataValidationResults(Result, Modifier->IsDataValid(Context));
		}
		else
		{
			Result = EDataValidationResult::Invalid;
			FFormatNamedArguments Args;
			Args.Add("InputActionName", FText::FromString(GetNameSafe(Action)));
			Context.AddError(FText::Format(LOCTEXT("NullInputModifierWithAction", "There cannot be a null Input Modifier on a key mapping for Input Action '{InputActionName}'"), Args));
		}
	}
	return Result;
}

#endif // WITH_EDITOR

bool FEnhancedActionKeyMapping::operator==(const FEnhancedActionKeyMapping& Other) const
{
	const bool bSettingsEqual =
		!UE::EnhancedInput::bIncludeSettingsInMappingEquality ||
		(SettingBehavior == Other.SettingBehavior &&
		 PlayerMappableKeySettings == Other.PlayerMappableKeySettings);

	return (Action == Other.Action &&
			Key == Other.Key &&
			bSettingsEqual &&
			Triggers == Other.Triggers &&
			Modifiers == Other.Modifiers);
}

#undef LOCTEXT_NAMESPACE

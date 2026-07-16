// Copyright Epic Games, Inc. All Rights Reserved.

#include "GameSettingValueDiscrete.h"


#include UE_INLINE_GENERATED_CPP_BY_NAME(GameSettingValueDiscrete)

#define LOCTEXT_NAMESPACE "GameSetting"

//--------------------------------------
// UGameSettingValueDiscrete
//--------------------------------------

UGameSettingValueDiscrete::UGameSettingValueDiscrete()
{

}

FString UGameSettingValueDiscrete::GetAnalyticsValue() const
{
	const TArray<FText> Options = GetDiscreteOptions();
	const int32 CurrentOptionIndex = GetDiscreteOptionIndex();
	if (Options.IsValidIndex(CurrentOptionIndex))
	{
		return FTextInspector::GetSourceStringRef(Options[CurrentOptionIndex]);
	}

	return TEXT("<Unknown Index>");
}

#undef LOCTEXT_NAMESPACE


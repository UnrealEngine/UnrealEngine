// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "AudioModulationInsightsSettings.h"

#include "Internationalization/Text.h"
#include "UObject/UnrealType.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AudioModulationInsightsSettings)

#define LOCTEXT_NAMESPACE "AudioModulationInsights"

FName UAudioModulationInsightsSettings::GetCategoryName() const
{
	return "Plugins";
}

#if WITH_EDITOR
FText UAudioModulationInsightsSettings::GetSectionText() const
{
	return LOCTEXT("AudioModulationInsightsSettings_SectionText", "Audio Modulation Insights");
}

void UAudioModulationInsightsSettings::PostEditChangeProperty(FPropertyChangedEvent& InPropertyChangedEvent)
{
	Super::PostEditChangeProperty(InPropertyChangedEvent);

	OnSettingsChanged.Broadcast();
}
#endif // WITH_EDITOR

void UAudioModulationInsightsSettings::SavePropertyToConfigFile(const FName InPropertyName)
{
	const FProperty* const Property = GetClass()->FindPropertyByName(InPropertyName);
	if (!ensure(Property != nullptr))
	{
		return;
	}

	UpdateSinglePropertyInConfigFile(Property, GetClass()->GetConfigName());
}

#undef LOCTEXT_NAMESPACE

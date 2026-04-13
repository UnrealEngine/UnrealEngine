// Copyright Epic Games, Inc. All Rights Reserved.
#include "AudioInsightsSettings.h"

#if WITH_EDITOR
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#endif // WITH_EDITOR

FString UAudioInsightsSettings::GetAudioInsightsConfigFilename()
{
#if WITH_EDITOR
	const FName ConfigName = UAudioInsightsSettings::StaticClass()->ClassConfigName;
	return FConfigCacheIni::GetDestIniFilename(*ConfigName.ToString(), nullptr, *FPaths::EngineEditorSettingsDir());
#else
	return GetConfigFilename(GetMutableDefault<UAudioInsightsSettings>());
#endif
}

#if WITH_EDITOR
void UAudioInsightsSettings::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent)
{
	Super::PostEditChangeChainProperty(PropertyChangedEvent);

	const TDoubleLinkedList<FProperty*>::TDoubleLinkedListNode* const ActiveMemberNode = PropertyChangedEvent.PropertyChain.GetActiveMemberNode();
	if (ActiveMemberNode == nullptr || ActiveMemberNode->GetValue() == nullptr)
	{
		return;
	}

	SavePropertyToConfigFile(ActiveMemberNode->GetValue());
}
#endif

void UAudioInsightsSettings::SaveCacheSettings()
{
	const FProperty* const CacheSettingProperty = UAudioInsightsSettings::StaticClass()->FindPropertyByName(GET_MEMBER_NAME_CHECKED(UAudioInsightsSettings, CacheSettings));
	ensure(CacheSettingProperty);

	SavePropertyToConfigFile(CacheSettingProperty);
}

void UAudioInsightsSettings::SavePropertyToConfigFile(const FProperty* const PropertyToSave)
{
	if (PropertyToSave == nullptr)
	{
		return;
	}
	
	// Save setting to config file
	UpdateSinglePropertyInConfigFile(PropertyToSave, GetAudioInsightsConfigFilename());
}

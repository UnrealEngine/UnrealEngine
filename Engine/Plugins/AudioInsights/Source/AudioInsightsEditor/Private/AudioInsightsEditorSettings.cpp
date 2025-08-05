// Copyright Epic Games, Inc. All Rights Reserved.

#include "AudioInsightsEditorSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AudioInsightsEditorSettings)

#define LOCTEXT_NAMESPACE "UAudioInsightsEditorSettings"

FName UAudioInsightsEditorSettings::GetCategoryName() const
{
	return "Plugins";
}

FText UAudioInsightsEditorSettings::GetSectionText() const
{
	return LOCTEXT("AudioInsightsEditorSettings_SectionText", "Audio Insights");
}

FText UAudioInsightsEditorSettings::GetSectionDescription() const
{
	return LOCTEXT("AudioInsightsEditorSettings_SectionDesc", "Configure Audio Insights editor settings.");
}

void UAudioInsightsEditorSettings::PostInitProperties()
{
	Super::PostInitProperties();

	OnRequestReadEventLogSettingsHandle = FAudioEventLogSettings::OnRequestReadSettings.AddLambda([this](){ FAudioEventLogSettings::OnReadSettings.Broadcast(EventLogSettings); });
	OnRequestWriteEventLogSettingsHandle = FAudioEventLogSettings::OnRequestWriteSettings.AddLambda([this]()
	{
		FAudioEventLogSettings::OnWriteSettings.Broadcast(EventLogSettings);
		SaveConfig();
	});

	OnRequestReadSoundDashboardSettingsHandle = FSoundDashboardSettings::OnRequestReadSettings.AddLambda([this](){ FSoundDashboardSettings::OnReadSettings.Broadcast(SoundDashboardSettings); });
	OnRequestWriteSoundDashboardSettingsHandle = FSoundDashboardSettings::OnRequestWriteSettings.AddLambda([this]()
	{
		FSoundDashboardSettings::OnWriteSettings.Broadcast(SoundDashboardSettings);
		SaveConfig();
	});
}

void UAudioInsightsEditorSettings::BeginDestroy()
{
	Super::BeginDestroy();

	FAudioEventLogSettings::OnRequestReadSettings.Remove(OnRequestReadEventLogSettingsHandle);
	FAudioEventLogSettings::OnRequestWriteSettings.Remove(OnRequestWriteEventLogSettingsHandle);

	FSoundDashboardSettings::OnRequestReadSettings.Remove(OnRequestReadSoundDashboardSettingsHandle);
	FSoundDashboardSettings::OnRequestWriteSettings.Remove(OnRequestWriteSoundDashboardSettingsHandle);
}

void UAudioInsightsEditorSettings::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent)
{
	Super::PostEditChangeChainProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.Property == nullptr)
	{
		return;
	}

	const TDoubleLinkedList<FProperty*>::TDoubleLinkedListNode* ActiveMemberNode = PropertyChangedEvent.PropertyChain.GetActiveMemberNode();

	if (ActiveMemberNode == nullptr || ActiveMemberNode->GetValue() == nullptr)
	{
		return;
	}

	if (ActiveMemberNode->GetValue()->GetFName() == GET_MEMBER_NAME_CHECKED(UAudioInsightsEditorSettings, EventLogSettings))
	{
		FAudioEventLogSettings::OnReadSettings.Broadcast(EventLogSettings);
	}

	if (ActiveMemberNode->GetValue()->GetFName() == GET_MEMBER_NAME_CHECKED(UAudioInsightsEditorSettings, SoundDashboardSettings))
	{
		FSoundDashboardSettings::OnReadSettings.Broadcast(SoundDashboardSettings);
	}
}

#undef LOCTEXT_NAMESPACE

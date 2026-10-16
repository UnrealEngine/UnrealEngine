// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantNotificationSettings.h"

#include "Sound/SoundBase.h"


UAIAssistantNotificationSettings::UAIAssistantNotificationSettings()
{
	NotificationSound = TSoftObjectPtr<USoundBase>(FSoftObjectPath(
		TEXT("/Engine/EditorSounds/Notifications/CompileSuccess_Cue.CompileSuccess_Cue")));
}

FName UAIAssistantNotificationSettings::GetContainerName() const
{
	return TEXT("Editor");
}

FName UAIAssistantNotificationSettings::GetCategoryName() const
{
	return TEXT("Plugins");
}

UE::AIAssistant::FNotificationPreferences UAIAssistantNotificationSettings::ToPreferences() const
{
	UE::AIAssistant::FNotificationPreferences Preferences;
	Preferences.bFlashTaskbar = bFlashTaskbar;
	Preferences.bShowTaskbarBadge = bShowTaskbarBadge;
	Preferences.bPlaySound = bPlaySound;
	Preferences.SoundAsset = NotificationSound.ToSoftObjectPath();
	Preferences.SoundCondition = bPlaySoundWhileEditorInForeground
		? UE::AIAssistant::ENotificationSoundCondition::WheneverNotified
		: UE::AIAssistant::ENotificationSoundCondition::WhenEditorInBackground;
	return Preferences;
}

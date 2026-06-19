// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Misc/Optional.h"

struct FAudioEditorDeviceSettings
{
	bool bUseSystemDevice = true;
	FString DeviceId;
};

DECLARE_DELEGATE_RetVal(TOptional<FAudioEditorDeviceSettings>, FGetAudioEditorDeviceSettingsDelegate);

struct FAudioMixerEditorDelegates
{
	AUDIOMIXER_API static FGetAudioEditorDeviceSettingsDelegate& GetAudioEditorDeviceSettings();
};

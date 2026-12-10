// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

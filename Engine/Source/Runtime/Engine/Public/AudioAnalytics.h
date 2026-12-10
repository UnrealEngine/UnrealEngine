// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "EngineAnalytics.h"
#include "HAL/Platform.h"
#include "UObject/TopLevelAssetPath.h"

// Compile opt-out for audio analytics (default on). Disable only via a GLOBAL define (Target.cs / -DUE_AUDIO_ENABLE_ANALYTICS=0), never by editing a header: the macro is also #ifndef-defaulted in AudioMixerCore/Public/AudioMixer.h, so a per-header edit yields include-order-dependent values across translation units (an ODR violation, since it gates inline functions). Always tested with #if (not #ifdef) so the value is honored.
#ifndef UE_AUDIO_ENABLE_ANALYTICS
#define UE_AUDIO_ENABLE_ANALYTICS 1
#endif // UE_AUDIO_ENABLE_ANALYTICS


namespace Audio
{
	namespace Analytics
	{
		inline void RecordEvent_Usage(FString&& InEventName, const TArray<FAnalyticsEventAttribute>& InEventAttributes = TArray<FAnalyticsEventAttribute>())
		{
#if UE_AUDIO_ENABLE_ANALYTICS
			if (FEngineAnalytics::IsAvailable())
			{
				FEngineAnalytics::GetProvider().RecordEvent(TEXT("Audio.Usage.") + MoveTemp(InEventName), InEventAttributes);
			}
#endif // UE_AUDIO_ENABLE_ANALYTICS
		}

		inline void RecordEvent_DeviceHealth(const TArray<FAnalyticsEventAttribute>& InEventAttributes = TArray<FAnalyticsEventAttribute>())
		{
#if UE_AUDIO_ENABLE_ANALYTICS
			if (FEngineAnalytics::IsAvailable())
			{
				FEngineAnalytics::GetProvider().RecordEvent(TEXT("Audio.DeviceHealth"), InEventAttributes, EAnalyticsRecordEventMode::Immediate);
			}
#endif // UE_AUDIO_ENABLE_ANALYTICS
		}
	}
}

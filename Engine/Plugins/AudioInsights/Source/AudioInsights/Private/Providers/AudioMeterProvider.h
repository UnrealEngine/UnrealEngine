// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AudioDefines.h"
#include "Delegates/Delegate.h"
#include "HAL/Platform.h"
#include "Math/Color.h"

#define UE_API AUDIOINSIGHTS_API

class FText;
struct FSlateColor;

namespace UE::Audio::Insights
{
	struct FAudioMeterInfo
	{
		int32 NumChannels = 0;
		TArray<float> EnvelopeValues;
		FLinearColor MeterColor = FLinearColor::Green;
	};

	struct FMeterToggleState
	{
		bool bIsEnabled = false;
		FLinearColor Color = FLinearColor::White;
	};

	class FAudioMeterProvider
	{
	public:
		DECLARE_DELEGATE_FiveParams(FOnAddAudioMeter, const uint32 /*EntryId*/, const TSharedRef<FAudioMeterInfo>& /*AudioMeterInfo*/, const FText& /*Name*/, const FSlateColor& /*NameColor*/, const FName& /*AssetName*/);
		UE_API inline static FOnAddAudioMeter OnAddAudioMeter;

		DECLARE_DELEGATE_OneParam(FOnRemoveAudioMeter, const uint32 /*EntryId*/);
		UE_API inline static FOnRemoveAudioMeter OnRemoveAudioMeter;

		DECLARE_DELEGATE_ThreeParams(FOnUpdateAudioMeterInfo, const uint32 /*EntryId*/, const TSharedRef<FAudioMeterInfo>& /*AudioMeterInfo*/, const FText& /*Name*/);
		UE_API inline static FOnUpdateAudioMeterInfo OnUpdateAudioMeterInfo;

		// Fired only when the user enables a meter (after OnAddAudioMeter), never on trace lifecycle adds. Used to draw attention to the Audio Meters tab.
		DECLARE_DELEGATE(FOnUserEnabledAudioMeter);
		UE_API inline static FOnUserEnabledAudioMeter OnUserEnabledAudioMeter;

		// Bound by the Submix / Audio Bus dashboards so other views can query and toggle their meters.
		DECLARE_DELEGATE_RetVal_TwoParams(FMeterToggleState, FOnGetMeterToggleState, const ::Audio::FDeviceId /*DeviceId*/, const uint32 /*EntryId*/);
		UE_API inline static FOnGetMeterToggleState OnGetSubmixMeterToggleState;
		UE_API inline static FOnGetMeterToggleState OnGetAudioBusMeterToggleState;

		DECLARE_DELEGATE_ThreeParams(FOnSetMeterEnabled, const ::Audio::FDeviceId /*DeviceId*/, const uint32 /*EntryId*/, const bool /*bEnabled*/);
		UE_API inline static FOnSetMeterEnabled OnSetSubmixMeterEnabled;
		UE_API inline static FOnSetMeterEnabled OnSetAudioBusMeterEnabled;
	};
} // namespace UE::Audio::Insights

#undef UE_API

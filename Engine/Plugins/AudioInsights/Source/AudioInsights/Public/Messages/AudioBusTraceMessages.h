// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Providers/AudioMeterProvider.h"
#include "Messages/AnalyzerMessageQueue.h"
#include "Trace/Analyzer.h"
#include "Views/TableDashboardViewFactory.h"

#if !WITH_EDITOR
#include "Common/PagedArray.h"
#include "TraceServices/Model/AnalysisSession.h"
#endif // !WITH_EDITOR

namespace UE::Audio::Insights
{
	enum class EAudioBusType : uint8
	{
		AssetBased,
		CodeGenerated,
		None
	};

	struct FAudioBusMessageBase
	{
		FAudioBusMessageBase() = default;

		FAudioBusMessageBase(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
		{
			const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

			DeviceId  = static_cast<::Audio::FDeviceId>(EventData.GetValue<uint32>("DeviceId"));
			AudioBusId  = EventData.GetValue<uint32>("AudioBusId");
			Timestamp = InContext.EventTime.AsSeconds(EventData.GetValue<uint64>("Timestamp"));
		}

		::Audio::FDeviceId DeviceId = INDEX_NONE;
		uint32 AudioBusId = INDEX_NONE;
		double Timestamp = 0.0;
	};

	struct FAudioBusStartMessage : public FAudioBusMessageBase
	{
		FAudioBusStartMessage() = default;

		FAudioBusStartMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FAudioBusMessageBase(InContext)
		{
			const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

			EventData.GetString("Name", Name);
			NumChannels = EventData.GetValue<int32>("NumChannels");

			AudioBusType = FSoftObjectPath(Name).IsAsset() ? EAudioBusType::AssetBased : EAudioBusType::CodeGenerated;
		}

		FString Name;
		int32 NumChannels = 0;
		EAudioBusType AudioBusType = EAudioBusType::None;
	};

	struct FAudioBusHasActivityMessage : public FAudioBusMessageBase
	{
		FAudioBusHasActivityMessage() = default;

		FAudioBusHasActivityMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FAudioBusMessageBase(InContext)
		{
			const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

			bHasActivity = EventData.GetValue<bool>("HasActivity");
		}

		bool bHasActivity = false;
	};

	struct FAudioBusEnvelopeValuesMessage : public FAudioBusMessageBase
	{
		FAudioBusEnvelopeValuesMessage() = default;

		FAudioBusEnvelopeValuesMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FAudioBusMessageBase(InContext)
		{
			const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

			const TArrayView<const float> EnvelopeValuesView = EventData.GetArrayView<float>("EnvelopeValues");

			for (const auto& EnvelopeValue : EnvelopeValuesView)
			{
				EnvelopeValues.Emplace(EnvelopeValue);
			}
		}

		TArray<float> EnvelopeValues;
	};

	using FAudioBusStopMessage = FAudioBusMessageBase;

	class FAudioBusMessages
	{
		TAnalyzerMessageQueue<FAudioBusStartMessage> StartMessages{ 0.1 };
		TAnalyzerMessageQueue<FAudioBusHasActivityMessage> HasActivityMessages{ 0.1 };
		TAnalyzerMessageQueue<FAudioBusEnvelopeValuesMessage> EnvelopeValuesMessages{ 0.1 };
		TAnalyzerMessageQueue<FAudioBusStopMessage> StopMessages{ 0.1 };

		friend class FAudioBusTraceProvider;
	};

#if !WITH_EDITOR
	struct FAudioBusSessionCachedMessages
	{
		FAudioBusSessionCachedMessages(TraceServices::IAnalysisSession& InSession)
			: StartCachedMessages(InSession.GetLinearAllocator(), 4096)
			, HasActivityCachedMessages(InSession.GetLinearAllocator(), 4096)
			, StopCachedMessages(InSession.GetLinearAllocator(), 4096)
		{

		}

		TraceServices::TPagedArray<FAudioBusStartMessage> StartCachedMessages;
		TraceServices::TPagedArray<FAudioBusHasActivityMessage> HasActivityCachedMessages;
		TraceServices::TPagedArray<FAudioBusStopMessage> StopCachedMessages;
	};
#endif // !WITH_EDITOR

	struct FAudioBusDashboardEntry : public IObjectDashboardEntry
	{
		FAudioBusDashboardEntry()
			: AudioMeterInfo(MakeShared<FAudioMeterInfo>())
		{

		}

		virtual ~FAudioBusDashboardEntry() = default;

		virtual FText GetDisplayName() const override { return FText::FromString(AudioBusType == EAudioBusType::AssetBased ? FSoftObjectPath(Name).GetAssetName() : Name); }
		virtual const UObject* GetObject() const override { return FSoftObjectPath(Name).ResolveObject(); }
		virtual UObject* GetObject() override { return FSoftObjectPath(Name).ResolveObject(); }
		virtual bool IsValid() const override { return AudioBusId != static_cast<uint32>(INDEX_NONE); }

		uint32 AudioBusId = INDEX_NONE;
		double Timestamp = 0.0;

		TSharedRef<FAudioMeterInfo> AudioMeterInfo;

		FString Name;
		bool bHasActivity = false;

		EAudioBusType AudioBusType = EAudioBusType::None;
	};
} // namespace UE::Audio::Insights

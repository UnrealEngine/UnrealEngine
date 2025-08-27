// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Providers/AudioMeterProvider.h"
#include "Messages/AnalyzerMessageQueue.h"
#if WITH_EDITOR
#include "Sound/AudioSettings.h"
#endif // WITH_EDITOR
#include "Trace/Analyzer.h"
#include "Views/TableDashboardViewFactory.h"

#if !WITH_EDITOR
#include "Common/PagedArray.h"
#include "TraceServices/Model/AnalysisSession.h"
#endif // !WITH_EDITOR

namespace UE::Audio::Insights
{
	struct FSubmixMessageBase
	{
		FSubmixMessageBase() = default;

		FSubmixMessageBase(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
		{
			const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

			DeviceId  = static_cast<::Audio::FDeviceId>(EventData.GetValue<uint32>("DeviceId"));
			SubmixId  = EventData.GetValue<uint32>("SubmixId");
			Timestamp = InContext.EventTime.AsSeconds(EventData.GetValue<uint64>("Timestamp"));
		}

		::Audio::FDeviceId DeviceId = INDEX_NONE;
		uint32 SubmixId = INDEX_NONE;
		double Timestamp = 0.0;
	};

	struct FSubmixLoadedMessage : public FSubmixMessageBase
	{
		FSubmixLoadedMessage() = default;

		FSubmixLoadedMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FSubmixMessageBase(InContext)
		{
			const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

			EventData.GetString("Name", Name);
			NumChannels = EventData.GetValue<int32>("NumChannels");
			bIsMainSubmix = EventData.GetValue<bool>("IsMainSubmix");
		}

		FString Name;
		int32 NumChannels = 0;
		bool bIsMainSubmix = false;
	};

	struct FSubmixHasActivityMessage : public FSubmixMessageBase
	{
		FSubmixHasActivityMessage() = default;

		FSubmixHasActivityMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FSubmixMessageBase(InContext)
		{
			const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

			bHasActivity = EventData.GetValue<bool>("HasActivity");
		}

		bool bHasActivity = false;
	};

	struct FSubmixEnvelopeValuesMessage : public FSubmixMessageBase
	{
		FSubmixEnvelopeValuesMessage() = default;

		FSubmixEnvelopeValuesMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FSubmixMessageBase(InContext)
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

	using FSubmixUnloadedMessage = FSubmixMessageBase;

	class FSubmixMessages
	{
		UE::Audio::Insights::TAnalyzerMessageQueue<FSubmixLoadedMessage> LoadedMessages{ 0.1 };
		UE::Audio::Insights::TAnalyzerMessageQueue<FSubmixHasActivityMessage> HasActivityMessages{ 0.1 };
		UE::Audio::Insights::TAnalyzerMessageQueue<FSubmixEnvelopeValuesMessage> EnvelopeValuesMessages{ 0.1 };
		UE::Audio::Insights::TAnalyzerMessageQueue<FSubmixUnloadedMessage> UnloadedMessages{ 0.1 };

		friend class FSubmixTraceProvider;
	};

#if !WITH_EDITOR
	struct FSubmixSessionCachedMessages
	{
		FSubmixSessionCachedMessages(TraceServices::IAnalysisSession& InSession)
			: LoadedCachedMessages(InSession.GetLinearAllocator(), 4096)
			, HasActivityCachedMessages(InSession.GetLinearAllocator(), 4096)
			, UnloadedCachedMessages(InSession.GetLinearAllocator(), 4096)
		{

		}

		TraceServices::TPagedArray<FSubmixLoadedMessage> LoadedCachedMessages;
		TraceServices::TPagedArray<FSubmixHasActivityMessage> HasActivityCachedMessages;
		TraceServices::TPagedArray<FSubmixUnloadedMessage> UnloadedCachedMessages;
	};
#endif // !WITH_EDITOR

	struct FSubmixDashboardEntry : public IObjectDashboardEntry
	{
		FSubmixDashboardEntry()
			: AudioMeterInfo(MakeShared<FAudioMeterInfo>())
		{

		}

		virtual ~FSubmixDashboardEntry() = default;

		virtual FText GetDisplayName() const override { return FText::FromString(FSoftObjectPath(Name).GetAssetName()); }
		virtual const UObject* GetObject() const override { return FSoftObjectPath(Name).ResolveObject(); }
		virtual UObject* GetObject() override { return FSoftObjectPath(Name).ResolveObject(); }
		virtual bool IsValid() const override { return SubmixId != static_cast<uint32>(INDEX_NONE); }

		bool IsMainSubmix() const
		{
#if !WITH_EDITOR
			return bIsMainSubmix;
#else
			return GetDefault<UAudioSettings>() && (FSoftObjectPath(Name) == GetDefault<UAudioSettings>()->MasterSubmix);
#endif
		}

		uint32 SubmixId = INDEX_NONE;
		double Timestamp = 0.0;

		TSharedRef<FAudioMeterInfo> AudioMeterInfo;

		FString Name;
		bool bHasActivity = false;
#if !WITH_EDITOR
		bool bIsMainSubmix = false;
#endif // !WITH_EDITOR
	};
} // namespace UE::Audio::Insights

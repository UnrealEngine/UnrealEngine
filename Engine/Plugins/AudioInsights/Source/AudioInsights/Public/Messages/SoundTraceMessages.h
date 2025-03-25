// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioDefines.h"
#include "DSP/Dsp.h"
#include "Messages/AnalyzerMessageQueue.h"
#include "Trace/Analyzer.h"
#include "UObject/SoftObjectPath.h"
#include "Views/TreeDashboardViewFactory.h"

#if !WITH_EDITOR
#include "Common/PagedArray.h"
#include "TraceServices/Model/AnalysisSession.h"
#endif // !WITH_EDITOR

namespace UE::Audio::Insights
{
	enum class ESoundDashboardEntryType : uint8
	{
		None,
		MetaSound,
		SoundCue,
		ProceduralSource,
	};

	// Trace messages
	struct FSoundMessageBase
	{
		FSoundMessageBase() = default;
		FSoundMessageBase(const Trace::IAnalyzer::FOnEventContext& InContext)
		{
			const Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

			DeviceId  = static_cast<::Audio::FDeviceId>(EventData.GetValue<uint32>("DeviceId"));
			Timestamp = InContext.EventTime.AsSeconds(EventData.GetValue<uint64>("Timestamp"));
			PlayOrder = EventData.GetValue<uint32>("PlayOrder");
		}

		::Audio::FDeviceId DeviceId = INDEX_NONE;
		uint32 PlayOrder = INDEX_NONE;
		double Timestamp = 0.0;
	};

	struct FSoundStartMessage : public FSoundMessageBase
	{
		FSoundStartMessage() = default;

		FSoundStartMessage(const Trace::IAnalyzer::FOnEventContext& InContext)
			: FSoundMessageBase(InContext)
		{
			const Trace::IAnalyzer::FEventData& EventData = InContext.EventData;
			EventData.GetString("Name", Name);
		}

		FString Name;
		ESoundDashboardEntryType EntryType = ESoundDashboardEntryType::None;
	};

	using FSoundStopMessage = FSoundMessageBase;

	struct FMetaSoundStartMessage : public FSoundStartMessage
	{
		FMetaSoundStartMessage() = default;

		FMetaSoundStartMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FSoundStartMessage(InContext)
		{
			EntryType = ESoundDashboardEntryType::MetaSound;
		}
	};

	struct FSoundCueStartMessage : public FSoundStartMessage
	{
		FSoundCueStartMessage() = default;

		FSoundCueStartMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FSoundStartMessage(InContext)
		{
			EntryType = ESoundDashboardEntryType::SoundCue;
		}
	};

	struct FProceduralSourceStartMessage : public FSoundStartMessage
	{
		FProceduralSourceStartMessage() = default;

		FProceduralSourceStartMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FSoundStartMessage(InContext)
		{
			EntryType = ESoundDashboardEntryType::ProceduralSource;
		}
	};

	struct FSoundPriorityMessage : public FSoundMessageBase
	{
		FSoundPriorityMessage() = default;
		FSoundPriorityMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FSoundMessageBase(InContext)
		{
			Priority = InContext.EventData.GetValue<float>("Priority");
		}

		float Priority = 0.0f;
	};

	struct FSoundDistanceMessage : public FSoundMessageBase
	{
		FSoundDistanceMessage() = default;
		FSoundDistanceMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FSoundMessageBase(InContext)
		{
			Distance = InContext.EventData.GetValue<float>("Distance");
		}

		float Distance = 0.0f;
	};

	struct FSoundAmplitudeMessage : public FSoundMessageBase
	{
		FSoundAmplitudeMessage() = default;
		FSoundAmplitudeMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FSoundMessageBase(InContext)
		{
			Amplitude = InContext.EventData.GetValue<float>("Amplitude");
		}

		float Amplitude = 0.0f;
	};

	struct FSoundVolumeMessage : public FSoundMessageBase
	{
		FSoundVolumeMessage() = default;
		FSoundVolumeMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FSoundMessageBase(InContext)
		{
			Volume = InContext.EventData.GetValue<float>("Volume");
		}

		float Volume = 1.0f;
	};

	struct FSoundPitchMessage : public FSoundMessageBase
	{
		FSoundPitchMessage() = default;
		FSoundPitchMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FSoundMessageBase(InContext)
		{
			Pitch = InContext.EventData.GetValue<float>("Pitch");
		}

		float Pitch = 1.0f;
	};


	// Trace message queues
	class FSoundMessages
	{
	public:
		TAnalyzerMessageQueue<FSoundStartMessage> StartMessages { 0.1 };
		TAnalyzerMessageQueue<FSoundPriorityMessage> PriorityMessages{ 0.1 };
		TAnalyzerMessageQueue<FSoundDistanceMessage> DistanceMessages { 0.1 };
		TAnalyzerMessageQueue<FSoundAmplitudeMessage> AmplitudeMessages { 0.1 };
		TAnalyzerMessageQueue<FSoundVolumeMessage> VolumeMessages { 0.1 };
		TAnalyzerMessageQueue<FSoundPitchMessage> PitchMessages { 0.1 };
		TAnalyzerMessageQueue<FSoundStopMessage> StopMessages { 0.1 };
	};

#if !WITH_EDITOR
	struct FSoundSessionCachedMessages
	{
		FSoundSessionCachedMessages(TraceServices::IAnalysisSession& InSession)
			: StartCachedMessages(InSession.GetLinearAllocator(), 16384)
			, PriorityCachedMessages(InSession.GetLinearAllocator(), 16384)
			, DistanceCachedMessages(InSession.GetLinearAllocator(), 16384)
			, AmplitudeCachedMessages(InSession.GetLinearAllocator(), 16384)
			, VolumeCachedMessages(InSession.GetLinearAllocator(), 16384)
			, PitchCachedMessages(InSession.GetLinearAllocator(), 16384)
			, StopCachedMessages(InSession.GetLinearAllocator(), 4096)
		{

		}

		TraceServices::TPagedArray<FSoundStartMessage> StartCachedMessages;
		TraceServices::TPagedArray<FSoundPriorityMessage> PriorityCachedMessages;
		TraceServices::TPagedArray<FSoundDistanceMessage> DistanceCachedMessages;
		TraceServices::TPagedArray<FSoundAmplitudeMessage> AmplitudeCachedMessages;
		TraceServices::TPagedArray<FSoundVolumeMessage> VolumeCachedMessages;
		TraceServices::TPagedArray<FSoundPitchMessage> PitchCachedMessages;
		TraceServices::TPagedArray<FSoundStopMessage> StopCachedMessages;
	};
#endif // !WITH_EDITOR


	// Dashboard entry
	using FDataPoint = TPair<double, float>; // (Timestamp, Value)

	class FSoundDashboardEntry : public IObjectTreeDashboardEntry
	{
	public:
		FSoundDashboardEntry()
		{
			constexpr uint32 DataPointsCapacity = 256;

			PriorityDataPoints.SetCapacity(DataPointsCapacity);
			DistanceDataPoints.SetCapacity(DataPointsCapacity);
			AmplitudeDataPoints.SetCapacity(DataPointsCapacity);
			VolumeDataPoints.SetCapacity(DataPointsCapacity);
			PitchDataPoints.SetCapacity(DataPointsCapacity);
		}

		virtual ~FSoundDashboardEntry() = default;

		virtual TObjectPtr<UObject> GetObject() override { return FSoftObjectPath(Name).ResolveObject(); }
		virtual const TObjectPtr<UObject> GetObject() const override { return FSoftObjectPath(Name).ResolveObject(); }

		virtual FText GetDisplayName() const override
		{
			const FSoftObjectPath AssetPath(Name);
			return FText::FromString(AssetPath.IsValid() ? AssetPath.GetAssetName() : Name);
		}

		virtual bool IsValid() const override { return PlayOrder != INDEX_NONE; }

		::Audio::FDeviceId DeviceId = INDEX_NONE;
		uint32 PlayOrder = INDEX_NONE;
		double Timestamp = 0.0;
		FString Name;
		ESoundDashboardEntryType EntryType = ESoundDashboardEntryType::None;

		::Audio::TCircularAudioBuffer<FDataPoint> PriorityDataPoints;
		::Audio::TCircularAudioBuffer<FDataPoint> DistanceDataPoints;
		::Audio::TCircularAudioBuffer<FDataPoint> AmplitudeDataPoints;
		::Audio::TCircularAudioBuffer<FDataPoint> VolumeDataPoints;
		::Audio::TCircularAudioBuffer<FDataPoint> PitchDataPoints;
	};
} // namespace UE::Audio::Insights

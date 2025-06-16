// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioDefines.h"
#include "DSP/Dsp.h"
#include "Messages/AnalyzerMessageQueue.h"
#include "Messages/MixerSourceTraceMessages.h"
#include "Trace/Analyzer.h"
#include "UObject/SoftObjectPath.h"
#include "Views/TreeDashboardViewFactory.h"

#if !WITH_EDITOR
#include "Common/PagedArray.h"
#include "TraceServices/Model/AnalysisSession.h"
#endif // !WITH_EDITOR

namespace UE::Audio::Insights
{
	static constexpr double INVALID_TIMEOUT = -1.0;

	enum class ESoundDashboardEntryType : uint8
	{
		None,
		MetaSound,
		SoundCue,
		ProceduralSource,
		SoundWave,
		SoundCueTemplate,
		Pinned
	};

	// Trace messages
	struct FSoundMessageBase
	{
		FSoundMessageBase() = default;
		FSoundMessageBase(const Trace::IAnalyzer::FOnEventContext& InContext);

		::Audio::FDeviceId DeviceId = INDEX_NONE;
		uint32 PlayOrder = INDEX_NONE;
		double Timestamp = 0.0;
	};

	struct FSoundStartMessage : public FSoundMessageBase
	{
		FSoundStartMessage() = default;
		FSoundStartMessage(const Trace::IAnalyzer::FOnEventContext& InContext);

		FString Name;
		ESoundDashboardEntryType EntryType;

#if WITH_EDITOR
		FString OwnerActorName;
#endif // WITH_EDITOR
	};

	struct FSoundWaveStartMessage : public FSoundStartMessage
	{
		FSoundWaveStartMessage() = default;

		FSoundWaveStartMessage(const Trace::IAnalyzer::FOnEventContext& InContext)
			: FSoundStartMessage(InContext)
		{
			ActiveSoundPlayOrder = InContext.EventData.GetValue<uint32>("ActiveSoundPlayOrder");
		}

		uint32 ActiveSoundPlayOrder;
	};

	using FSoundStopMessage = FSoundMessageBase;

	struct FSoundPriorityMessage : public FMixerSourceParameterMessage
	{
		FSoundPriorityMessage() = default;
		FSoundPriorityMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FMixerSourceParameterMessage(InContext)
		{
			Priority = InContext.EventData.GetValue<float>("Priority");
		}

		float Priority = 0.0f;
	};

	struct FSoundDistanceMessage : public FMixerSourceParameterMessage
	{
		FSoundDistanceMessage() = default;
		FSoundDistanceMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FMixerSourceParameterMessage(InContext)
		{
			Distance = InContext.EventData.GetValue<float>("Distance");
		}

		float Distance = 0.0f;
	};



	// Trace message queues
	class FSoundMessages
	{
	public:
		TAnalyzerMessageQueue<FSoundStartMessage> ActiveSoundStartMessages { 0.1 };
		TAnalyzerMessageQueue<FSoundWaveStartMessage> SoundWaveStartMessages{ 0.1 };
		TAnalyzerMessageQueue<FSoundPriorityMessage> PriorityMessages{ 0.1 };
		TAnalyzerMessageQueue<FSoundDistanceMessage> DistanceMessages { 0.1 };
		TAnalyzerMessageQueue<FMixerSourceDistanceAttenuationMessage> DistanceAttenuationMessages { 0.1 };
		TAnalyzerMessageQueue<FMixerSourceHPFFreqMessage> HPFFreqMessages{ 0.1 };
		TAnalyzerMessageQueue<FMixerSourceLPFFreqMessage> LPFFreqMessages{ 0.1 };
		TAnalyzerMessageQueue<FMixerSourceEnvelopeMessage> AmplitudeMessages { 0.1 };
		TAnalyzerMessageQueue<FMixerSourceVolumeMessage> VolumeMessages { 0.1 };
		TAnalyzerMessageQueue<FMixerSourcePitchMessage> PitchMessages { 0.1 };
		TAnalyzerMessageQueue<FMixerSourceRelativeRenderCostMessage> RelativeRenderCostMessages{ 0.1 };
		TAnalyzerMessageQueue<FSoundStopMessage> StopMessages { 0.1 };
	};

#if !WITH_EDITOR
	struct FSoundSessionCachedMessages
	{
		FSoundSessionCachedMessages(TraceServices::IAnalysisSession& InSession)
			: StartCachedMessages(InSession.GetLinearAllocator(), 16384)
			, SoundWaveStartCachedMessages(InSession.GetLinearAllocator(), 16384)
			, PriorityCachedMessages(InSession.GetLinearAllocator(), 16384)
			, DistanceCachedMessages(InSession.GetLinearAllocator(), 16384)
			, DistanceAttenuationCachedMessages(InSession.GetLinearAllocator(), 16384)
			, HPFFreqCachedMessages(InSession.GetLinearAllocator(), 16384)
			, LPFFreqCachedMessages(InSession.GetLinearAllocator(), 16384)
			, AmplitudeCachedMessages(InSession.GetLinearAllocator(), 16384)
			, VolumeCachedMessages(InSession.GetLinearAllocator(), 16384)
			, PitchCachedMessages(InSession.GetLinearAllocator(), 16384)
			, RelativeRenderCostCachedMessages(InSession.GetLinearAllocator(), 16384)
			, StopCachedMessages(InSession.GetLinearAllocator(), 4096)
		{

		}

		TraceServices::TPagedArray<FSoundStartMessage> StartCachedMessages;
		TraceServices::TPagedArray<FSoundWaveStartMessage> SoundWaveStartCachedMessages;
		TraceServices::TPagedArray<FSoundPriorityMessage> PriorityCachedMessages;
		TraceServices::TPagedArray<FSoundDistanceMessage> DistanceCachedMessages;
		TraceServices::TPagedArray<FMixerSourceDistanceAttenuationMessage> DistanceAttenuationCachedMessages;
		TraceServices::TPagedArray<FMixerSourceHPFFreqMessage> HPFFreqCachedMessages;
		TraceServices::TPagedArray<FMixerSourceLPFFreqMessage> LPFFreqCachedMessages;
		TraceServices::TPagedArray<FMixerSourceEnvelopeMessage> AmplitudeCachedMessages;
		TraceServices::TPagedArray<FMixerSourceVolumeMessage> VolumeCachedMessages;
		TraceServices::TPagedArray<FMixerSourcePitchMessage> PitchCachedMessages;
		TraceServices::TPagedArray<FMixerSourceRelativeRenderCostMessage> RelativeRenderCostCachedMessages;
		TraceServices::TPagedArray<FSoundStopMessage> StopCachedMessages;
	};
#endif // !WITH_EDITOR


	// Dashboard entry
	using FDataPoint = TPair<double, float>; // (Timestamp, Value)

	class FSoundDashboardEntry : public IObjectTreeDashboardEntry
	{
	public:
		FSoundDashboardEntry();
		virtual ~FSoundDashboardEntry() = default;

		virtual TObjectPtr<UObject> GetObject() override { return FSoftObjectPath(FullName).ResolveObject(); }
		virtual const TObjectPtr<UObject> GetObject() const override { return FSoftObjectPath(FullName).ResolveObject(); }

		void SetName(const FString& InName)
		{
			FullName = InName;

			const FSoftObjectPath AssetPath(InName);

			DisplayNameStr  = AssetPath.IsValid() ? AssetPath.GetAssetName() : InName;
			DisplayName     = AssetPath.IsValid() ? AssetPath.GetAssetFName() : FName(InName);
			DisplayNameText = FText::FromString(AssetPath.IsValid() ? DisplayNameStr : InName);
		}

		virtual const FText& GetDisplayName() const override
		{
			return DisplayNameText;
		}

		const FName& GetDisplayFName() const
		{
			return DisplayName;
		}

		const FString& GetDisplayNameStr() const
		{
			return DisplayNameStr;
		}

		virtual bool IsValid() const override { return PlayOrder != INDEX_NONE; }
		virtual int32 GetEntryID() const override { return PlayOrder; }

		virtual bool HasSetInitExpansion() const override { return bHasSetInitExpansion; }
		virtual void ResetHasSetInitExpansion() override { bHasSetInitExpansion = true; }

		enum class EPinnedEntryType : uint8
		{
			None = 0,
			PinnedCopy,
			HiddenOriginalEntry
		};

		::Audio::FDeviceId DeviceId = INDEX_NONE;
		uint32 PlayOrder = INDEX_NONE;
		double Timestamp = 0.0;
		double TimeoutTimestamp = INVALID_TIMEOUT;
		FText CategoryName;
		ESoundDashboardEntryType EntryType = ESoundDashboardEntryType::None;
		EPinnedEntryType PinnedEntryType = EPinnedEntryType::None;
		bool bIsCategory = false;
		bool bHasSetInitExpansion = false;
		bool bIsVisible = false;
		bool bIsPlotActive = false;

		::Audio::TCircularAudioBuffer<FDataPoint> PriorityDataPoints;
		::Audio::TCircularAudioBuffer<FDataPoint> DistanceDataPoints;
		::Audio::TCircularAudioBuffer<FDataPoint> DistanceAttenuationDataPoints;
		::Audio::TCircularAudioBuffer<FDataPoint> LPFFreqDataPoints;
		::Audio::TCircularAudioBuffer<FDataPoint> HPFFreqDataPoints;
		::Audio::TCircularAudioBuffer<FDataPoint> AmplitudeDataPoints;
		::Audio::TCircularAudioBuffer<FDataPoint> VolumeDataPoints;
		::Audio::TCircularAudioBuffer<FDataPoint> PitchDataPoints;
		::Audio::TCircularAudioBuffer<FDataPoint> RelativeRenderCostDataPoints;

#if WITH_EDITOR
		FText OwnerActorName;
#endif // WITH_EDITOR

	private:
		FString FullName;
		FName DisplayName;
		FString DisplayNameStr;
		FText DisplayNameText;
	};
} // namespace UE::Audio::Insights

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

	namespace SoundClassNames
	{
		const FString MetaSoundSource = TEXT("MetaSoundSource");
		const FString SoundWaveProcedural = TEXT("SoundWaveProcedural");
		const FString SoundCue = TEXT("SoundCue");
		const FString SoundWave = TEXT("SoundWave");
		const FString SoundCueTemplate = TEXT("SoundCueTemplate");
	}

	// Trace messages
	struct FSoundMessageBase
	{
		FSoundMessageBase() = default;
		FSoundMessageBase(const Trace::IAnalyzer::FOnEventContext& InContext);

		::Audio::FDeviceId DeviceId = INDEX_NONE;
		uint32 PlayOrder = INDEX_NONE;
		double Timestamp = 0.0;
	};

	struct FSoundParameterMessage : public FSoundMessageBase
	{
		FSoundParameterMessage() = default;

		FSoundParameterMessage(const Trace::IAnalyzer::FOnEventContext& InContext)
			: FSoundMessageBase(InContext)
		{
			ActiveSoundPlayOrder = InContext.EventData.GetValue<uint32>("ActiveSoundPlayOrder");
		}

		uint32 ActiveSoundPlayOrder = INDEX_NONE;
	};

	struct FSoundStartMessage : public FSoundMessageBase
	{
		FSoundStartMessage() = default;
		FSoundStartMessage(const Trace::IAnalyzer::FOnEventContext& InContext);

		FString Name;
		ESoundDashboardEntryType EntryType;

#if WITH_EDITOR
		FString ActorLabel;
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

	using FSoundIsAlivePingMessage = FSoundStartMessage;
	using FSoundWaveIsAlivePingMessage = FSoundWaveStartMessage;
	using FSoundStopMessage = FSoundMessageBase;

#define DEFINE_SOUND_PARAM_MESSAGE(ClassName, SuperClassName, ParamName, Type, Default)	\
	struct ClassName : public SuperClassName													\
	{																							\
		ClassName() = default;																	\
		ClassName(const Trace::IAnalyzer::FOnEventContext& InContext)							\
			: SuperClassName(InContext)															\
		{																						\
			const Trace::IAnalyzer::FEventData& EventData = InContext.EventData;				\
			ParamName = EventData.GetValue<Type>(#ParamName);									\
		}																						\
		Type ParamName = Default;																\
	};

	DEFINE_SOUND_PARAM_MESSAGE(FSoundPriorityMessage, FSoundParameterMessage, Priority, float, 0.0f)
	DEFINE_SOUND_PARAM_MESSAGE(FSoundDistanceMessage, FSoundParameterMessage, Distance, float, 0.0f)
	DEFINE_SOUND_PARAM_MESSAGE(FSoundDistanceAttenuationMessage, FSoundParameterMessage, DistanceAttenuation, float, 1.0f)
	DEFINE_SOUND_PARAM_MESSAGE(FSoundHPFFreqMessage, FSoundParameterMessage, HPFFrequency, float, MIN_FILTER_FREQUENCY)
	DEFINE_SOUND_PARAM_MESSAGE(FSoundLPFFreqMessage, FSoundParameterMessage, LPFFrequency, float, MAX_FILTER_FREQUENCY)
	DEFINE_SOUND_PARAM_MESSAGE(FSoundEnvelopeMessage, FSoundParameterMessage, Envelope, float, 0.0f)
	DEFINE_SOUND_PARAM_MESSAGE(FSoundPitchMessage, FSoundParameterMessage, Pitch, float, 1.0f)
	DEFINE_SOUND_PARAM_MESSAGE(FSoundVolumeMessage, FSoundParameterMessage, Volume, float, 1.0f)
	DEFINE_SOUND_PARAM_MESSAGE(FSoundRelativeRenderCostMessage, FSoundParameterMessage, RelativeRenderCost, float, 0.0f)
#undef DEFINE_SOUND_PARAM_MESSAGE

	// Trace message queues
	class FSoundMessages
	{
	public:
		TAnalyzerMessageQueue<FSoundStartMessage> ActiveSoundStartMessages { 0.1 };
		TAnalyzerMessageQueue<FSoundWaveStartMessage> SoundWaveStartMessages{ 0.1 };
		TAnalyzerMessageQueue<FSoundIsAlivePingMessage> ActiveSoundIsAlivePingMessages{ 0.1 };
		TAnalyzerMessageQueue<FSoundWaveIsAlivePingMessage> SoundWaveIsAlivePingMessages{ 0.1 };
		TAnalyzerMessageQueue<FSoundPriorityMessage> PriorityMessages{ 0.1 };
		TAnalyzerMessageQueue<FSoundDistanceMessage> DistanceMessages { 0.1 };
		TAnalyzerMessageQueue<FSoundDistanceAttenuationMessage> DistanceAttenuationMessages { 0.1 };
		TAnalyzerMessageQueue<FSoundHPFFreqMessage> HPFFreqMessages{ 0.1 };
		TAnalyzerMessageQueue<FSoundLPFFreqMessage> LPFFreqMessages{ 0.1 };
		TAnalyzerMessageQueue<FSoundEnvelopeMessage> AmplitudeMessages { 0.1 };
		TAnalyzerMessageQueue<FSoundVolumeMessage> VolumeMessages { 0.1 };
		TAnalyzerMessageQueue<FSoundPitchMessage> PitchMessages { 0.1 };
		TAnalyzerMessageQueue<FSoundRelativeRenderCostMessage> RelativeRenderCostMessages{ 0.1 };
		TAnalyzerMessageQueue<FSoundStopMessage> StopMessages { 0.1 };
	};

#if !WITH_EDITOR
	struct FSoundSessionCachedMessages
	{
		FSoundSessionCachedMessages(TraceServices::IAnalysisSession& InSession)
			: StartCachedMessages(InSession.GetLinearAllocator(), 16384)
			, SoundWaveStartCachedMessages(InSession.GetLinearAllocator(), 16384)
			, SoundIsAlivePingCachedMessages(InSession.GetLinearAllocator(), 16384)
			, SoundWaveIsAlivePingCachedMessages(InSession.GetLinearAllocator(), 16384)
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
		TraceServices::TPagedArray<FSoundIsAlivePingMessage> SoundIsAlivePingCachedMessages;
		TraceServices::TPagedArray<FSoundWaveIsAlivePingMessage> SoundWaveIsAlivePingCachedMessages;
		TraceServices::TPagedArray<FSoundPriorityMessage> PriorityCachedMessages;
		TraceServices::TPagedArray<FSoundDistanceMessage> DistanceCachedMessages;
		TraceServices::TPagedArray<FSoundDistanceAttenuationMessage> DistanceAttenuationCachedMessages;
		TraceServices::TPagedArray<FSoundHPFFreqMessage> HPFFreqCachedMessages;
		TraceServices::TPagedArray<FSoundLPFFreqMessage> LPFFreqCachedMessages;
		TraceServices::TPagedArray<FSoundEnvelopeMessage> AmplitudeCachedMessages;
		TraceServices::TPagedArray<FSoundVolumeMessage> VolumeCachedMessages;
		TraceServices::TPagedArray<FSoundPitchMessage> PitchCachedMessages;
		TraceServices::TPagedArray<FSoundRelativeRenderCostMessage> RelativeRenderCostCachedMessages;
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

		virtual const FLinearColor& GetEntryColor() const override
		{
			return bIsCategory ? FLinearColor::White : EntryColor;
		}

		virtual bool IsValid() const override { return PlayOrder != INDEX_NONE; }
		virtual int32 GetEntryID() const override { return PlayOrder; }

		virtual bool HasSetInitExpansion() const override { return bHasSetInitExpansion; }
		virtual void ResetHasSetInitExpansion() override { bHasSetInitExpansion = true; }

#if !WITH_EDITOR
		void SwitchBuffersToSingleValues();
#endif // !WITH_EDITOR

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
		const FLinearColor EntryColor = FColor::MakeRandomColor();
		ESoundDashboardEntryType EntryType = ESoundDashboardEntryType::None;
		EPinnedEntryType PinnedEntryType = EPinnedEntryType::None;
		bool bIsCategory = false;
		bool bHasSetInitExpansion = false;
		bool bIsVisible = false;
		bool bIsPlotActive = false;
#if !WITH_EDITOR
		bool bForceKeepEntryAlive = false;
#endif // !WITH_EDITOR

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
		FText ActorLabel;
#endif // WITH_EDITOR

	private:
		FString FullName;
		FName DisplayName;
		FString DisplayNameStr;
		FText DisplayNameText;
	};
} // namespace UE::Audio::Insights

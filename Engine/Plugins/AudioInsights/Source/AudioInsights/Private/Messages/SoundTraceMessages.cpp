// Copyright Epic Games, Inc. All Rights Reserved.
#include "Messages/SoundTraceMessages.h"

namespace UE::Audio::Insights
{
	namespace SoundClassNames
	{
		const FString MetaSoundSource = TEXT("MetaSoundSource");
		const FString SoundWaveProcedural = TEXT("SoundWaveProcedural");
		const FString SoundCue = TEXT("SoundCue");
		const FString SoundWave = TEXT("SoundWave");
		const FString SoundCueTemplate = TEXT("SoundCueTemplate");
	}

	FSoundMessageBase::FSoundMessageBase(const Trace::IAnalyzer::FOnEventContext& InContext)
	{
		const Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

		DeviceId = static_cast<::Audio::FDeviceId>(EventData.GetValue<uint32>("DeviceId"));
		Timestamp = InContext.EventTime.AsSeconds(EventData.GetValue<uint64>("Timestamp"));
		PlayOrder = EventData.GetValue<uint32>("PlayOrder");
	}

	FSoundStartMessage::FSoundStartMessage(const Trace::IAnalyzer::FOnEventContext& InContext)
		: FSoundMessageBase(InContext)
	{
		const Trace::IAnalyzer::FEventData& EventData = InContext.EventData;
		EventData.GetString("Name", Name);

		FString SoundClassName;

		EventData.GetString("SoundClassName", SoundClassName);

		if (SoundClassName == SoundClassNames::SoundCue)
		{
			EntryType = ESoundDashboardEntryType::SoundCue;
		}
		else if (SoundClassName == SoundClassNames::SoundWave)
		{
			EntryType = ESoundDashboardEntryType::SoundWave;
		}
		else if (SoundClassName == SoundClassNames::MetaSoundSource)
		{
			EntryType = ESoundDashboardEntryType::MetaSound;
		}
		else if (SoundClassName == SoundClassNames::SoundWaveProcedural)
		{
			EntryType = ESoundDashboardEntryType::ProceduralSource;
		}
		else if (SoundClassName == SoundClassNames::SoundCueTemplate)
		{
			EntryType = ESoundDashboardEntryType::SoundCueTemplate;
		}
		else
		{
			EntryType = ESoundDashboardEntryType::None;
		}

#if WITH_EDITOR
		EventData.GetString("OwnerActorName", OwnerActorName);
#endif // WITH_EDITOR
	}

	FSoundDashboardEntry::FSoundDashboardEntry()
	{
		constexpr uint32 DataPointsCapacity = 256;

		PriorityDataPoints.SetCapacity(DataPointsCapacity);
		DistanceDataPoints.SetCapacity(DataPointsCapacity);
		DistanceAttenuationDataPoints.SetCapacity(DataPointsCapacity);
		LPFFreqDataPoints.SetCapacity(DataPointsCapacity);
		HPFFreqDataPoints.SetCapacity(DataPointsCapacity);
		AmplitudeDataPoints.SetCapacity(DataPointsCapacity);
		VolumeDataPoints.SetCapacity(DataPointsCapacity);
		PitchDataPoints.SetCapacity(DataPointsCapacity);
		RelativeRenderCostDataPoints.SetCapacity(DataPointsCapacity);
	}

#if !WITH_EDITOR
	void FSoundDashboardEntry::SwitchBuffersToSingleValues()
	{
		constexpr uint32 DataPointsCapacity = 1;

		PriorityDataPoints.Empty();
		PriorityDataPoints.SetCapacity(DataPointsCapacity);

		DistanceDataPoints.Empty();
		DistanceDataPoints.SetCapacity(DataPointsCapacity);

		DistanceAttenuationDataPoints.Empty();
		DistanceAttenuationDataPoints.SetCapacity(DataPointsCapacity);

		LPFFreqDataPoints.Empty();
		LPFFreqDataPoints.SetCapacity(DataPointsCapacity);

		HPFFreqDataPoints.Empty();
		HPFFreqDataPoints.SetCapacity(DataPointsCapacity);

		AmplitudeDataPoints.Empty();
		AmplitudeDataPoints.SetCapacity(DataPointsCapacity);

		VolumeDataPoints.Empty();
		VolumeDataPoints.SetCapacity(DataPointsCapacity);

		PitchDataPoints.Empty();
		PitchDataPoints.SetCapacity(DataPointsCapacity);

		RelativeRenderCostDataPoints.Empty();
		RelativeRenderCostDataPoints.SetCapacity(DataPointsCapacity);
	}
#endif // !WITH_EDITOR
}
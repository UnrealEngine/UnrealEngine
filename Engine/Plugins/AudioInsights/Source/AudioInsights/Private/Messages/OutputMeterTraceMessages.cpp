// Copyright Epic Games, Inc. All Rights Reserved.
#include "Messages/OutputMeterTraceMessages.h"

namespace UE::Audio::Insights
{
	namespace OutputMeterMessageNames
	{
		const FName MainSubmixLoaded = "OutputMeterMainSubmixLoaded";
		const FName TruePeak = "OutputMeterTruePeak";
		const FName LKFSValues = "OutputMeterLKFSValues";
	};

	// FOutputMeterMessageBase
	FOutputMeterMessageBase::FOutputMeterMessageBase(const Trace::IAnalyzer::FOnEventContext& InContext)
	{
		const Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

		DeviceId  = static_cast<::Audio::FDeviceId>(EventData.GetValue<uint32>("DeviceId"));
		SubmixId  = EventData.GetValue<uint32>("SubmixId");
		Timestamp = InContext.EventTime.AsSeconds(EventData.GetValue<uint64>("Timestamp"));
	}

	// FOutputMeterMainSubmixLoadedMessage
	FOutputMeterMainSubmixLoadedMessage::FOutputMeterMainSubmixLoadedMessage(const Trace::IAnalyzer::FOnEventContext& InContext)
		: FOutputMeterMessageBase(InContext)
	{
	}

	uint32 FOutputMeterMainSubmixLoadedMessage::GetSizeOf() const
	{
		// Returning fixed size of the struct (no dynamically sized members in it)
		return sizeof(FOutputMeterMainSubmixLoadedMessage);
	}

	// FOutputMeterTruePeakMessage
	FOutputMeterTruePeakMessage::FOutputMeterTruePeakMessage(const Trace::IAnalyzer::FOnEventContext& InContext)
		: FOutputMeterMessageBase(InContext)
	{
		const Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

		TruePeakMaxValueDb = EventData.GetValue<float>("TruePeakMaxValueDb");
	}
	
	uint32 FOutputMeterTruePeakMessage::GetSizeOf() const
	{
		// Returning fixed size of the struct (no dynamically sized members in it)
		return sizeof(FOutputMeterTruePeakMessage);
	}

	// FOutputMeterLKFSValuesMessage
	FOutputMeterLKFSValuesMessage::FOutputMeterLKFSValuesMessage(const Trace::IAnalyzer::FOnEventContext& InContext)
		: FOutputMeterMessageBase(InContext)
	{
		const Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

		LongTermLoudness  = EventData.GetValue<float>("LongTermLoudness");
		ShortTermLoudness = EventData.GetValue<float>("ShortTermLoudness");
		MomentaryLoudness = EventData.GetValue<float>("MomentaryLoudness");
		LoudnessRangeLowerBound = EventData.GetValue<float>("LoudnessRangeLowerBound");
		LoudnessRangeUpperBound = EventData.GetValue<float>("LoudnessRangeUpperBound");
	}

	uint32 FOutputMeterLKFSValuesMessage::GetSizeOf() const
	{
		// Returning fixed size of the struct (no dynamically sized members in it)
		return sizeof(FOutputMeterLKFSValuesMessage);
	}
} // namespace UE::Audio::Insights

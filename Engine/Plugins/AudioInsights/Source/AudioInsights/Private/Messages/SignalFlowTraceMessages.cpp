// Copyright Epic Games, Inc. All Rights Reserved.
#include "Messages/SignalFlowTraceMessages.h"

namespace UE::Audio::Insights
{
	namespace SignalFlowMessageNames
	{
		const FName SoundWaveToBusSend = "SoundToBusSend";
		const FName SoundWaveToSubmixSend = "SoundToSubmixSend";
		const FName SubmixToSubmixSend = "SubmixToSubmixSend";
	};

	FSignalFlowMessageBase::FSignalFlowMessageBase(const Trace::IAnalyzer::FOnEventContext& InContext)
	{
		const Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

		DeviceId = static_cast<::Audio::FDeviceId>(EventData.GetValue<uint32>("DeviceId"));
		Timestamp = InContext.EventTime.AsSeconds(EventData.GetValue<uint64>("Timestamp"));
	}

	FSignalFlowSendMessageBase::FSignalFlowSendMessageBase(const Trace::IAnalyzer::FOnEventContext& InContext)
		: FSignalFlowMessageBase(InContext)
	{
		const Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

		SenderID = EventData.GetValue<uint32>("SenderID");
		ReceiverID = EventData.GetValue<uint32>("ReceiverID");
		SendLevel = EventData.GetValue<float>("SendLevel");
	}

	FSubmixToSubmixSendMessage::FSubmixToSubmixSendMessage(const Trace::IAnalyzer::FOnEventContext& InContext)
		: FSignalFlowSendMessageBase(InContext)
	{
		const Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

		bIsFinalStage = EventData.GetValue<bool>("IsFinalStage");
	}
} // namespace UE::Audio::Insights

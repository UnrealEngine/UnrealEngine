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

	namespace FSignalFlowDashboardEntryPrivate
	{
		constexpr uint32 DataPointsCapacity = 128u;
	}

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

		const TArrayView<const uint32> ReceiverIDs = EventData.GetArrayView<uint32>("ReceiverIDs");
		const TArrayView<const float> SendLevels = EventData.GetArrayView<float>("SendLevels");
		if (ensure(ReceiverIDs.Num() == SendLevels.Num()))
		{
			const int32 NumSends = ReceiverIDs.Num();
			SendInfos.Reserve(NumSends);
			for (int32 SendIndex = 0; SendIndex < NumSends; ++SendIndex)
			{
				SendInfos.Add(FSendInfoPair{ ReceiverIDs[SendIndex], SendLevels[SendIndex] });
			}
		}
	}

	uint32 FSignalFlowSendMessageBase::GetSizeOf() const
	{
		return sizeof(FSignalFlowSendMessageBase) + SendInfos.GetAllocatedSize();;
	}

	FSubmixToSubmixSendMessage::FSubmixToSubmixSendMessage(const Trace::IAnalyzer::FOnEventContext& InContext)
		: FSignalFlowMessageBase(InContext)
	{
		const Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

		SenderID = EventData.GetValue<uint32>("SenderID");
		ReceiverID = EventData.GetValue<uint32>("ReceiverID");
		SendLevel = EventData.GetValue<float>("SendLevel");
		bIsFinalStage = EventData.GetValue<bool>("IsFinalStage");
	}

	uint32 FSubmixToSubmixSendMessage::GetSizeOf() const
	{
		return sizeof(FSubmixToSubmixSendMessage);
	}

	FSignalFlowDashboardEntry::FSignalFlowDashboardEntry()
		: AmplitudeDataRange(FSignalFlowDashboardEntryPrivate::DataPointsCapacity, 0.0f)
	{
	}

	void FSignalFlowDashboardEntry::WriteNewAmplitudeValue(const float Value)
	{
		AmplitudeDataRange[AmplitudeWriteIndex] = Value;
		AmplitudeWriteIndex = AmplitudeDataRange.GetNextIndex(AmplitudeWriteIndex);
	}

	void FSignalFlowDashboardEntry::ResetDataBuffers()
	{
		for (uint32 Index = 0u; Index < AmplitudeDataRange.Capacity(); ++Index)
		{
			AmplitudeDataRange[Index] = 0.0f;
		}

		AmplitudeWriteIndex = 0;
	}
} // namespace UE::Audio::Insights

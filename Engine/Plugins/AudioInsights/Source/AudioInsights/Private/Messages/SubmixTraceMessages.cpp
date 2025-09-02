// Copyright Epic Games, Inc. All Rights Reserved.
#include "Messages/SubmixTraceMessages.h"

namespace UE::Audio::Insights
{
	namespace SubmixMessageNames
	{
		const FName SubmixLoaded = "SubmixLoaded";
		const FName SubmixIsAlivePing = "SubmixAlivePing";
		const FName SubmixHasActivity = "SubmixHasActivity";
		const FName SubmixEnvelopeValues = "SubmixEnvelopeValues";
		const FName SubmixUnloaded = "SubmixUnloaded";
	}

	FSubmixMessageBase::FSubmixMessageBase(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
	{
		const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

		DeviceId = static_cast<::Audio::FDeviceId>(EventData.GetValue<uint32>("DeviceId"));
		SubmixId = EventData.GetValue<uint32>("SubmixId");
		Timestamp = InContext.EventTime.AsSeconds(EventData.GetValue<uint64>("Timestamp"));
	}

	FSubmixLoadedMessage::FSubmixLoadedMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
		: FSubmixMessageBase(InContext)
	{
		const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

		EventData.GetString("Name", Name);
		NumChannels = EventData.GetValue<int32>("NumChannels");
		bIsMainSubmix = EventData.GetValue<bool>("IsMainSubmix");
	}

	uint32 FSubmixLoadedMessage::GetSizeOf() const
	{
		// Start with the fixed size of the struct
		uint32 MemorySize = sizeof(FSubmixLoadedMessage);

		// Add any dynamically sized members
		MemorySize += Name.GetAllocatedSize();
		return MemorySize;
	};

	FSubmixHasActivityMessage::FSubmixHasActivityMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
		: FSubmixMessageBase(InContext)
	{
		const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

		bHasActivity = EventData.GetValue<bool>("HasActivity");
	}

	FSubmixEnvelopeValuesMessage::FSubmixEnvelopeValuesMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
		: FSubmixMessageBase(InContext)
	{
		const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

		const TArrayView<const float> EnvelopeValuesView = EventData.GetArrayView<float>("EnvelopeValues");

		for (const auto& EnvelopeValue : EnvelopeValuesView)
		{
			EnvelopeValues.Emplace(EnvelopeValue);
		}
	}

	uint32 FSubmixEnvelopeValuesMessage::GetSizeOf() const
	{
		// Start with the fixed size of the struct
		uint32 MemorySize = sizeof(FSubmixEnvelopeValuesMessage);

		// Add any dynamically sized members
		if (EnvelopeValues.Num() > 0)
		{
			MemorySize += EnvelopeValues.Num() * sizeof(EnvelopeValues[0]);
		}
		return MemorySize;
	};

	FSubmixUnloadedMessage::FSubmixUnloadedMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
		: FSubmixMessageBase(InContext)
	{

	};

} // namespace UE::Audio::Insights

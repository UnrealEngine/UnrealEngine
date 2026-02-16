// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioDefines.h"
#include "AudioInsightsDataSource.h"
#include "Cache/IAudioCachedMessage.h"
#include "Messages/AnalyzerMessageQueue.h"

namespace UE::Audio::Insights
{
	namespace OutputMeterMessageNames
	{
		extern const FName MainSubmixLoaded;
		extern const FName TruePeak;
	};

	struct FOutputMeterMessageBase : public IAudioCachedMessage
	{
		FOutputMeterMessageBase() = default;
		FOutputMeterMessageBase(const Trace::IAnalyzer::FOnEventContext& InContext);

		virtual uint64 GetID() const override { return SubmixId; }

		::Audio::FDeviceId DeviceId = INDEX_NONE;
		uint32 SubmixId = INDEX_NONE;
	};

	struct FOutputMeterMainSubmixLoadedMessage : public FOutputMeterMessageBase
	{
		FOutputMeterMainSubmixLoadedMessage() = default;
		FOutputMeterMainSubmixLoadedMessage(const Trace::IAnalyzer::FOnEventContext& InContext);

		virtual const FName GetMessageName() const override { return OutputMeterMessageNames::MainSubmixLoaded; }
		virtual uint32 GetSizeOf() const override;
	};

	struct FOutputMeterTruePeakMessage : public FOutputMeterMessageBase
	{
		FOutputMeterTruePeakMessage() = default;
		FOutputMeterTruePeakMessage(const Trace::IAnalyzer::FOnEventContext& InContext);

		virtual const FName GetMessageName() const override { return OutputMeterMessageNames::TruePeak; }
		virtual uint32 GetSizeOf() const override;

		float TruePeakMaxValueDb = MIN_VOLUME_DECIBELS;
	};

	class FOutputMeterDashboardEntry : public IDashboardDataViewEntry
	{
	public:
		FOutputMeterDashboardEntry() = default;
		virtual ~FOutputMeterDashboardEntry() = default;

		virtual bool IsValid() const override
		{
			return SubmixId != static_cast<uint32>(INDEX_NONE);
		}

		::Audio::FDeviceId DeviceId = INDEX_NONE;
		double Timestamp = 0.0;
		uint32 SubmixId = static_cast<uint32>(INDEX_NONE);

		float TruePeakMaxValueDb = MIN_VOLUME_DECIBELS;
	};

	class FOutputMeterMessages
	{
		TAnalyzerMessageQueue<FOutputMeterMainSubmixLoadedMessage> MainSubmixLoadedMessages;
		TAnalyzerMessageQueue<FOutputMeterTruePeakMessage> TruePeakMessages;

		friend class FOutputMeterTraceProvider;
	};
} // namespace UE::Audio::Insights

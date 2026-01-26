// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioDefines.h"
#include "AudioModulationDataTypes.h"
#include "Cache/IAudioCachedMessage.h"
#include "Messages/AnalyzerMessageQueue.h"
#include "Trace/Analyzer.h"
#include "Views/TableDashboardViewFactory.h"

namespace AudioModulationInsights
{
	namespace ControlBusMessageNames
	{
		inline const FName Activate(TEXT("ControlBusActivate"));
		inline const FName Deactivate(TEXT("ControlBusDeactivate"));
		inline const FName Update(TEXT("ControlBusUpdate"));
	}

	struct FControlBusMessageBase : public UE::Audio::Insights::IAudioCachedMessage
	{
		FControlBusMessageBase() = default;
		FControlBusMessageBase(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
		{
			const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;
			DeviceId = static_cast<::Audio::FDeviceId>(EventData.GetValue<uint32>("DeviceId"));
			Timestamp = InContext.EventTime.AsSeconds(EventData.GetValue<uint64>("Timestamp"));
			ControlBusId = static_cast<FBusId>(EventData.GetValue<uint32>("ControlBusId"));
		}

		// from UE::Audio::Insights::IAudioCachedMessage
		virtual uint64 GetID() const override { return ControlBusId; }
		virtual uint32 GetSizeOf() const override { return sizeof(FControlBusMessageBase); };

		Audio::FDeviceId DeviceId = INDEX_NONE;
		FBusId ControlBusId = INDEX_NONE;
	};

	struct FControlBusActivateMessage final : public FControlBusMessageBase
	{
		FControlBusActivateMessage() = default;
		FControlBusActivateMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext) : FControlBusMessageBase(InContext) 
		{
			const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;
			EventData.GetString("Name", BusName);
			EventData.GetString("ParamName", ParamName);
		}

		// from UE::Audio::Insights::IAudioCachedMessage
		virtual const FName GetMessageName() const override { return ControlBusMessageNames::Activate; };
		virtual uint32 GetSizeOf() const override { return sizeof(FControlBusActivateMessage) + BusName.GetAllocatedSize() + ParamName.GetAllocatedSize(); };

		FString BusName;
		FString ParamName;
	};

	struct FControlBusDeactivateMessage final : public FControlBusMessageBase
	{
		FControlBusDeactivateMessage() = default;
		FControlBusDeactivateMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext) : FControlBusMessageBase(InContext) {}

		// from UE::Audio::Insights::IAudioCachedMessage
		virtual const FName GetMessageName() const override { return ControlBusMessageNames::Deactivate; };
	};

	struct FControlBusUpdateMessage final : public FControlBusMessageBase
	{
		FControlBusUpdateMessage() = default;
		FControlBusUpdateMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FControlBusMessageBase(InContext)
		{
			const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;
			Value = EventData.GetValue<float>("Value");
		}

		// from UE::Audio::Insights::IAudioCachedMessage
		virtual uint32 GetSizeOf() const override { return sizeof(FControlBusUpdateMessage); };
		virtual const FName GetMessageName() const override { return ControlBusMessageNames::Update; };

		float Value = 1.0f;
	};

	class FControlBusDashboardEntry final : public UE::Audio::Insights::FSoundAssetDashboardEntry
	{
	public:
		FControlBusDashboardEntry() = default;
		virtual ~FControlBusDashboardEntry() = default;

		FText GetDisplayNameAsFText() const { return FText::FromString(DisplayName); }
		FText GetParamNameAsFText() const { return FText::FromString(ParamName); }

		FBusId ControlBusId = INDEX_NONE;
		float Value = 1.0f;
		FString DisplayName;
		FString ParamName;
	};

	class FControlBusMessages
	{
		UE::Audio::Insights::TAnalyzerMessageQueue<FControlBusUpdateMessage> UpdateMessages{ 2.0 };
		UE::Audio::Insights::TAnalyzerMessageQueue<FControlBusActivateMessage> ActivateMessages{ 0.1 };
		UE::Audio::Insights::TAnalyzerMessageQueue<FControlBusDeactivateMessage> DeactivateMessages{ 0.1 };

		friend class FControlBusTraceProvider;
	};

} // namespace AudioModulationInsights

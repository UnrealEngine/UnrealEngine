// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioDefines.h"
#include "Cache/IAudioCachedMessage.h"
#include "Messages/AnalyzerMessageQueue.h"
#include "Trace/Analyzer.h"
#include "Views/TableDashboardViewFactory.h"

namespace AudioModulationInsights
{
	using FBusId    = uint32;
	using FSourceId = uint32;

	enum class EModulationMatrixEntryType : uint8
	{
		BusMix,
		BusFinalValues,
		Generator,
		None
	};

	namespace ModulationMatrixMessageNames
	{
		inline const FName BusMixRegisterBus(TEXT("ModulationMatrixBusMixRegisterBus"));
		inline const FName BusMixActivate(TEXT("ModulationMatrixBusMixActivate"));
		inline const FName BusMixUpdate(TEXT("ModulationMatrixBusMixUpdate"));
		inline const FName GeneratorActivate(TEXT("ModulationMatrixGeneratorActivate"));
		inline const FName GeneratorUpdate(TEXT("ModulationMatrixGeneratorUpdate"));
		inline const FName BusFinalValuesUpdate(TEXT("ModulationMatrixBusFinalValuesUpdate"));
		inline const FName ModulatingSourceDeactivate(TEXT("ModulationMatrixModulatingSourceDeactivate"));
	}

	// Modulation matrix dashboard entry
	class FModulationMatrixDashboardEntry : public UE::Audio::Insights::FSoundAssetDashboardEntry
	{
	public:
		FModulationMatrixDashboardEntry() = default;
		virtual ~FModulationMatrixDashboardEntry() = default;

		FSourceId SourceId = INDEX_NONE;
		EModulationMatrixEntryType EntryType = EModulationMatrixEntryType::None;
		FString DisplayName;

		TMap<FBusId, float> BusIdToValueMap;
	};
	

	// Modulation matrix message base
	struct FModulationMatrixMessageBase : public UE::Audio::Insights::IAudioCachedMessage
	{
		FModulationMatrixMessageBase() = default;

		FModulationMatrixMessageBase(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
		{
			const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

			DeviceId  = static_cast<::Audio::FDeviceId>(EventData.GetValue<uint32>("DeviceId"));
			Timestamp = InContext.EventTime.AsSeconds(EventData.GetValue<uint64>("Timestamp"));
			SourceId  = static_cast<FSourceId>(EventData.GetValue<uint32>("SourceId"));
		}

		// from UE::Audio::Insights::IAudioCachedMessage
		virtual uint64 GetID() const override { return SourceId; }

		Audio::FDeviceId DeviceId = INDEX_NONE;
		FSourceId SourceId = INDEX_NONE;
	};


	// Register bus message
	struct FModulationMatrixRegisterBusMessage final : public FModulationMatrixMessageBase
	{
		FModulationMatrixRegisterBusMessage() = default;

		FModulationMatrixRegisterBusMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FModulationMatrixMessageBase(InContext)
		{
			const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

			ModulatingSourceId = static_cast<FSourceId>(EventData.GetValue<uint32>("ModulatingSourceId"));
			EventData.GetString("BusName", BusName);
		}

		// from UE::Audio::Insights::IAudioCachedMessage
		virtual const FName GetMessageName() const override { return ModulationMatrixMessageNames::BusMixRegisterBus; }
		virtual uint32 GetSizeOf() const override { return sizeof(FModulationMatrixRegisterBusMessage) + BusName.GetAllocatedSize(); }

		FSourceId ModulatingSourceId = INDEX_NONE;
		FString BusName;
	};


	// Activate messages
	struct FModulationMatrixActivateMessageBase : public FModulationMatrixMessageBase
	{
		FModulationMatrixActivateMessageBase() = default;

		FModulationMatrixActivateMessageBase(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FModulationMatrixMessageBase(InContext)
		{
			const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

			EventData.GetString("Name", Name);
		}

		EModulationMatrixEntryType EntryType = EModulationMatrixEntryType::None;
		FString Name;
	};

	struct FBusMixActivateMessage final : public FModulationMatrixActivateMessageBase
	{
		FBusMixActivateMessage() = default;

		FBusMixActivateMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FModulationMatrixActivateMessageBase(InContext)
		{
			EntryType = EModulationMatrixEntryType::BusMix;
		}

		// from UE::Audio::Insights::IAudioCachedMessage
		virtual const FName GetMessageName() const override { return ModulationMatrixMessageNames::BusMixActivate; }
		virtual uint32 GetSizeOf() const override { return sizeof(FBusMixActivateMessage) + Name.GetAllocatedSize(); }
	};

	struct FGeneratorActivateMessage final : public FModulationMatrixActivateMessageBase
	{
		FGeneratorActivateMessage() = default;

		FGeneratorActivateMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FModulationMatrixActivateMessageBase(InContext)
		{
			EntryType = EModulationMatrixEntryType::Generator;
		}

		// from UE::Audio::Insights::IAudioCachedMessage
		virtual const FName GetMessageName() const override { return ModulationMatrixMessageNames::GeneratorActivate; }
		virtual uint32 GetSizeOf() const override { return sizeof(FGeneratorActivateMessage) + Name.GetAllocatedSize(); }
	};

	// Update messages
	struct FGeneratorUpdateMessage final : public FModulationMatrixMessageBase
	{
		FGeneratorUpdateMessage() = default;

		FGeneratorUpdateMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FModulationMatrixMessageBase(InContext)
		{
			const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

			const TArrayView<const FBusId> BusIds = EventData.GetArrayView<FBusId>("BusIds");
			const float GeneratorValue = EventData.GetValue<float>("GeneratorValue");

			// All control buses use the same generator value
			for (int32 Index = 0; Index < BusIds.Num(); ++Index)
			{
				BusIdToValueMap.Emplace(BusIds[Index], GeneratorValue);
			}
		}

		// from UE::Audio::Insights::IAudioCachedMessage
		virtual const FName GetMessageName() const override { return ModulationMatrixMessageNames::GeneratorUpdate; }
		virtual uint32 GetSizeOf() const override { return sizeof(FGeneratorUpdateMessage) + BusIdToValueMap.GetAllocatedSize(); }

		TMap<FBusId, float> BusIdToValueMap;
	};

	struct FModulationMatrixUpdateMessageBase : public FModulationMatrixMessageBase
	{
		FModulationMatrixUpdateMessageBase() = default;

		FModulationMatrixUpdateMessageBase(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
			: FModulationMatrixMessageBase(InContext)
		{
			const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

			const TArrayView<const FBusId> BusIds   = EventData.GetArrayView<FBusId>("BusIds");
			const TArrayView<const float> BusValues = EventData.GetArrayView<float>("BusValues");

			check(BusIds.Num() == BusValues.Num());

			for (int32 Index = 0; Index < BusIds.Num(); ++Index)
			{
				BusIdToValueMap.Emplace(BusIds[Index], BusValues[Index]);
			}
		}

		TMap<FBusId, float> BusIdToValueMap;
	};

	struct FBusMixUpdateMessage final : public FModulationMatrixUpdateMessageBase
	{
		FBusMixUpdateMessage() = default;
		FBusMixUpdateMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext) : FModulationMatrixUpdateMessageBase(InContext) {}

		// from UE::Audio::Insights::IAudioCachedMessage
		virtual const FName GetMessageName() const override { return ModulationMatrixMessageNames::BusMixUpdate; }
		virtual uint32 GetSizeOf() const override { return sizeof(FBusMixUpdateMessage) + BusIdToValueMap.GetAllocatedSize(); }
	};

	struct FBusFinalValuesUpdateMessage final : public FModulationMatrixUpdateMessageBase
	{
		FBusFinalValuesUpdateMessage() = default;
		FBusFinalValuesUpdateMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext) : FModulationMatrixUpdateMessageBase(InContext) {}

		// from UE::Audio::Insights::IAudioCachedMessage
		virtual const FName GetMessageName() const override { return ModulationMatrixMessageNames::BusFinalValuesUpdate; }
		virtual uint32 GetSizeOf() const override { return sizeof(FBusFinalValuesUpdateMessage) + BusIdToValueMap.GetAllocatedSize(); }
	};

	// Deactivate message
	struct FModulationMatrixDeactivateMessage final : public FModulationMatrixMessageBase
	{
		FModulationMatrixDeactivateMessage() = default;
		FModulationMatrixDeactivateMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext) : FModulationMatrixMessageBase(InContext) {}

		// from UE::Audio::Insights::IAudioCachedMessage
		virtual const FName GetMessageName() const override { return ModulationMatrixMessageNames::ModulatingSourceDeactivate; }
		virtual uint32 GetSizeOf() const override { return sizeof(FModulationMatrixDeactivateMessage); }
	};


	// Modulation matrix messages
	class FModulationMatrixMessages
	{
		UE::Audio::Insights::TAnalyzerMessageQueue<FModulationMatrixRegisterBusMessage> RegisterBusMessages{ 0.1 };

		UE::Audio::Insights::TAnalyzerMessageQueue<FBusMixActivateMessage> BusMixActivateMessages{ 0.1 };
		UE::Audio::Insights::TAnalyzerMessageQueue<FBusMixUpdateMessage> BusMixUpdateMessages{ 0.1 };

		UE::Audio::Insights::TAnalyzerMessageQueue<FGeneratorActivateMessage> GeneratorActivateMessages{ 0.1 };
		UE::Audio::Insights::TAnalyzerMessageQueue<FGeneratorUpdateMessage> GeneratorUpdateMessages{ 0.1 };

		UE::Audio::Insights::TAnalyzerMessageQueue<FBusFinalValuesUpdateMessage> BusFinalValuesUpdateMessages{ 0.1 };

		UE::Audio::Insights::TAnalyzerMessageQueue<FModulationMatrixDeactivateMessage> DeactivateMessages{ 0.1 };

		friend class FModulationMatrixTraceProvider;
	};

} // namespace AudioModulationInsights

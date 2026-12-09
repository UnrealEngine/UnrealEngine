// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "AudioModulationDestinationTraceMessages.h"

#include "Trace/TraceWriter.h"
#include "TraceWriter/CacheWriteHandler.h"

namespace AudioModulationInsights
{
	using UE::Audio::Insights::IAudioCachedMessage;

	FModulationDestinationMessageBase::FModulationDestinationMessageBase(const UE::Trace::IAnalyzer::FOnEventContext& InContext)
	{
		const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;
		Timestamp = InContext.EventTime.AsSeconds(EventData.GetValue<uint64>("Timestamp"));
		DeviceId = static_cast<::Audio::FDeviceId>(EventData.GetValue<uint32>("DeviceId"));
		DestinationId = EventData.GetValue<uint32>("DestinationId");
	}

	uint64 FModulationDestinationMessageBase::GetID() const
	{
		return DestinationId;
	}

	uint32 FModulationDestinationMessageBase::GetSizeOf() const
	{
		return sizeof(FModulationDestinationMessageBase);
	}

	FModulationDestinationIsAlivePingMessage::FModulationDestinationIsAlivePingMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext) : FModulationDestinationMessageBase(InContext)
	{
		const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

		DestinationType = EventData.GetValue<EModulationDestinationTraceType>("OwnerType");
		OwnerId = EventData.GetValue<uint32>("OwnerId");

		EventData.GetString("OwnerName", OwnerName);
		EventData.GetString("DestinationName", DestinationName);
		EventData.GetString("UnitDisplayName", UnitDisplayName);

		bIsValueNormalized = EventData.GetValue<bool>("IsValueNormalized");
	}

	uint32 FModulationDestinationIsAlivePingMessage::GetSizeOf() const
	{
		return (sizeof(FModulationDestinationIsAlivePingMessage) + OwnerName.GetAllocatedSize() + DestinationName.GetAllocatedSize() + UnitDisplayName.GetAllocatedSize());
	}

	const FName FModulationDestinationIsAlivePingMessage::GetMessageName() const
	{
		return ModulationDestinationTraceMessageNames::ModulationDestinationIsAlivePing;
	}

	UE::Audio::Insights::FCacheWriteHandler FModulationDestinationIsAlivePingMessage::GetCacheWriteHandler() const
	{
		return {
			[](UE::Trace::FTraceWriter& Writer) -> uint32
			{
				return Writer.DeclareEvent(ANSITEXTVIEW("Audio"), ANSITEXTVIEW("ModulationDestinationIsAlivePing"))
					.Field(ANSITEXTVIEW("DeviceId"),          UE::Trace::ETraceWriterFieldType::Uint32)
					.Field(ANSITEXTVIEW("Timestamp"),         UE::Trace::ETraceWriterFieldType::Uint64)
					.Field(ANSITEXTVIEW("DestinationId"),     UE::Trace::ETraceWriterFieldType::Uint32)
					.Field(ANSITEXTVIEW("OwnerType"),         UE::Trace::ETraceWriterFieldType::Uint8)
					.Field(ANSITEXTVIEW("OwnerId"),           UE::Trace::ETraceWriterFieldType::Uint32)
					.Field(ANSITEXTVIEW("OwnerName"),         UE::Trace::ETraceWriterFieldType::WideString)
					.Field(ANSITEXTVIEW("DestinationName"),   UE::Trace::ETraceWriterFieldType::WideString)
					.Field(ANSITEXTVIEW("UnitDisplayName"),   UE::Trace::ETraceWriterFieldType::WideString)
					.Field(ANSITEXTVIEW("IsValueNormalized"), UE::Trace::ETraceWriterFieldType::Bool)
					.End();
			},
			[](UE::Trace::FTraceWriter& Writer, uint32 EventId, const IAudioCachedMessage& BaseMsg, uint64 TimestampCycles)
			{
				const FModulationDestinationIsAlivePingMessage& Msg = static_cast<const FModulationDestinationIsAlivePingMessage&>(BaseMsg);

				Writer.WriteEvent(EventId)
					.Field("DeviceId",          Msg.DeviceId)
					.Field("Timestamp",         TimestampCycles)
					.Field("DestinationId",     Msg.DestinationId)
					.Field("OwnerType",         static_cast<uint8>(Msg.DestinationType))
					.Field("OwnerId",           Msg.OwnerId)
					.Field("OwnerName",         FStringView(Msg.OwnerName))
					.Field("DestinationName",   FStringView(Msg.DestinationName))
					.Field("UnitDisplayName",   FStringView(Msg.UnitDisplayName))
					.Field("IsValueNormalized", Msg.bIsValueNormalized)
					.End();
			}
		};
	}

	FUpdateModulationDestinationMessage::FUpdateModulationDestinationMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext) : FModulationDestinationMessageBase(InContext)
	{
		const UE::Trace::IAnalyzer::FEventData& EventData = InContext.EventData;

		Value = EventData.GetValue<float>("Value");

		const TArrayView<const FModulatorId> ReadOnlyModulatorIds = EventData.GetArrayView<FModulatorId>("ModulatorIds");
		ModulatorIds.Append(ReadOnlyModulatorIds.GetData(), ReadOnlyModulatorIds.Num());
	}

	uint32 FUpdateModulationDestinationMessage::GetSizeOf() const
	{
		return (sizeof(FUpdateModulationDestinationMessage) + ModulatorIds.GetAllocatedSize());
	}

	const FName FUpdateModulationDestinationMessage::GetMessageName() const
	{
		return ModulationDestinationTraceMessageNames::UpdateModulationDestination;
	}

	UE::Audio::Insights::FCacheWriteHandler FUpdateModulationDestinationMessage::GetCacheWriteHandler() const
	{
		return {
			[](UE::Trace::FTraceWriter& Writer) -> uint32
			{
				return Writer.DeclareEvent(ANSITEXTVIEW("Audio"), ANSITEXTVIEW("UpdateModulationDestination"))
					.Field(ANSITEXTVIEW("DeviceId"),      UE::Trace::ETraceWriterFieldType::Uint32)
					.Field(ANSITEXTVIEW("Timestamp"),     UE::Trace::ETraceWriterFieldType::Uint64)
					.Field(ANSITEXTVIEW("DestinationId"), UE::Trace::ETraceWriterFieldType::Uint32)
					.Field(ANSITEXTVIEW("ModulatorIds"),  UE::Trace::ETraceWriterFieldType::Uint32 | UE::Trace::ETraceWriterFieldType::ArrayFlag)
					.Field(ANSITEXTVIEW("Value"),         UE::Trace::ETraceWriterFieldType::Float32)
					.End();
			},
			[](UE::Trace::FTraceWriter& Writer, uint32 EventId, const IAudioCachedMessage& BaseMsg, uint64 TimestampCycles)
			{
				const FUpdateModulationDestinationMessage& Msg = static_cast<const FUpdateModulationDestinationMessage&>(BaseMsg);

				Writer.WriteEvent(EventId)
					.Field("DeviceId",      Msg.DeviceId)
					.Field("Timestamp",     TimestampCycles)
					.Field("DestinationId", Msg.DestinationId)
					.Field("ModulatorIds",  TConstArrayView<uint32>(Msg.ModulatorIds.GetData(), Msg.ModulatorIds.Num()))
					.Field("Value",         Msg.Value)
					.End();
			}
		};
	}

	FDeactivateModulationDestinationMessage::FDeactivateModulationDestinationMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext) : FModulationDestinationMessageBase(InContext) {}

	const FName FDeactivateModulationDestinationMessage::GetMessageName() const
	{
		return ModulationDestinationTraceMessageNames::DeactivateModulationDestination;
	}

	UE::Audio::Insights::FCacheWriteHandler FDeactivateModulationDestinationMessage::GetCacheWriteHandler() const
	{
		return {
			[](UE::Trace::FTraceWriter& Writer) -> uint32
			{
				return Writer.DeclareEvent(ANSITEXTVIEW("Audio"), ANSITEXTVIEW("DeactivateModulationDestination"))
					.Field(ANSITEXTVIEW("DeviceId"),      UE::Trace::ETraceWriterFieldType::Uint32)
					.Field(ANSITEXTVIEW("Timestamp"),     UE::Trace::ETraceWriterFieldType::Uint64)
					.Field(ANSITEXTVIEW("DestinationId"), UE::Trace::ETraceWriterFieldType::Uint32)
					.End();
			},
			[](UE::Trace::FTraceWriter& Writer, uint32 EventId, const IAudioCachedMessage& BaseMsg, uint64 TimestampCycles)
			{
				const FDeactivateModulationDestinationMessage& Msg = static_cast<const FDeactivateModulationDestinationMessage&>(BaseMsg);

				Writer.WriteEvent(EventId)
					.Field("DeviceId",      Msg.DeviceId)
					.Field("Timestamp",     TimestampCycles)
					.Field("DestinationId", Msg.DestinationId)
					.End();
			}
		};
	}

} // namespace AudioModulationInsights

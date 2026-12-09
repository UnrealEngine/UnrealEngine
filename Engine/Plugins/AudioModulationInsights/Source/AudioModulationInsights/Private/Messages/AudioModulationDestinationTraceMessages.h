// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AudioDefines.h"
#include "AudioModulationDataTypes.h"
#include "Cache/IAudioCachedMessage.h"
#include "Trace/Analyzer.h"

namespace AudioModulationInsights
{
	namespace ModulationDestinationTraceMessageNames
	{
		inline const FName ModulationDestinationIsAlivePing(TEXT("ModulationDestinationIsAlivePing"));
		inline const FName UpdateModulationDestination(TEXT("UpdateModulationDestination"));
		inline const FName DeactivateModulationDestination(TEXT("DeactivateModulationDestination"));
	}

	// Mirrors MODULATION_DESTINATION_TRACE_MESSAGE_BASE: Engine/Source/Runtime/Engine/Private/SoundModulationDestination.cpp
	struct FModulationDestinationMessageBase : public UE::Audio::Insights::IAudioCachedMessage
	{
		FModulationDestinationMessageBase() = default;
		FModulationDestinationMessageBase(const UE::Trace::IAnalyzer::FOnEventContext& InContext);

		// from UE::Audio::Insights::IAudioCachedMessage
		virtual uint64 GetID() const override;
		virtual uint32 GetSizeOf() const override;

		Audio::FDeviceId DeviceId = INDEX_NONE;
		uint32 DestinationId { 0u };
	};

	// Mirrors ModulationDestinationIsAlivePing: Engine/Source/Runtime/Engine/Private/SoundModulationDestination.cpp
	struct FModulationDestinationIsAlivePingMessage final : public FModulationDestinationMessageBase
	{
		FModulationDestinationIsAlivePingMessage() = default;
		FModulationDestinationIsAlivePingMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext);

		// from UE::Audio::Insights::IAudioCachedMessage
		virtual uint32 GetSizeOf() const override;
		virtual const FName GetMessageName() const override;
		virtual UE::Audio::Insights::FCacheWriteHandler GetCacheWriteHandler() const override;

		EModulationDestinationTraceType DestinationType { EModulationDestinationTraceType::COUNT };
		uint32 OwnerId { 0u };
		FString OwnerName;
		FString DestinationName;
		FString UnitDisplayName;
		bool bIsValueNormalized { false };
	};

	// Mirrors UpdateModulationDestination: Engine/Source/Runtime/Engine/Private/SoundModulationDestination.cpp
	struct FUpdateModulationDestinationMessage final : public FModulationDestinationMessageBase
	{
		FUpdateModulationDestinationMessage() = default;
		FUpdateModulationDestinationMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext);

		// from UE::Audio::Insights::IAudioCachedMessage
		virtual uint32 GetSizeOf() const override;
		virtual const FName GetMessageName() const override;
		virtual UE::Audio::Insights::FCacheWriteHandler GetCacheWriteHandler() const override;

		TArray<FModulatorId> ModulatorIds;
		float Value { 0.0f };
	};

	// Mirrors DeactivateModulationDestination: Engine/Source/Runtime/Engine/Private/SoundModulationDestination.cpp
	struct FDeactivateModulationDestinationMessage final : public FModulationDestinationMessageBase
	{
		FDeactivateModulationDestinationMessage() = default;
		FDeactivateModulationDestinationMessage(const UE::Trace::IAnalyzer::FOnEventContext& InContext);

		// from UE::Audio::Insights::IAudioCachedMessage
		virtual const FName GetMessageName() const override;
		virtual UE::Audio::Insights::FCacheWriteHandler GetCacheWriteHandler() const override;
	};

} // namespace AudioModulationInsights

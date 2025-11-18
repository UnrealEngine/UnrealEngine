// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreTypes.h"
#include "HAL/Platform.h"
#include "Templates/TypeHash.h"

namespace UE::Audio::Insights
{
	enum class ESignalFlowEntryType : uint8
	{
		OwnerObject,
		SoundSource,
		AudioBus,
		Submix,
		AudioDevice
	};

	struct FSignalFlowEntryKey
	{
		FSignalFlowEntryKey() = default;
		FSignalFlowEntryKey(const ESignalFlowEntryType InEntryType, const uint32 InEntryID)
			: EntryType(InEntryType)
			, EntryID(InEntryID)
		{
		}

		friend uint32 GetTypeHash(const FSignalFlowEntryKey& Key)
		{
			return HashCombine(GetTypeHash(static_cast<uint32>(Key.EntryType)), GetTypeHash(Key.EntryID));
		}

		bool operator==(const FSignalFlowEntryKey& InOther) const
		{
			return EntryType == InOther.EntryType && EntryID == InOther.EntryID;
		}

		bool operator<(const FSignalFlowEntryKey& InOther) const
		{
			return EntryType == InOther.EntryType ? EntryID < InOther.EntryID 
												  : static_cast<uint32>(EntryType) < static_cast<uint32>(InOther.EntryType);
		}

		ESignalFlowEntryType EntryType = ESignalFlowEntryType::SoundSource;
		uint32 EntryID = INDEX_NONE;
	};
} // namespace UE::Audio::Insights

// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreTypes.h"
#include "HAL/Platform.h"
#include "Templates/TypeHash.h"

namespace UE::Audio::Insights
{
	// Which render stage does this node belong to.
	// This enum is in the order the render stages occur - from root to audio device
	enum class ESignalFlowEntryType : int32
	{
		OwnerObject = 0,
		SoundSource,
		AudioBus,
		Submix,
		AudioDevice,

		///
		InvalidLow = TNumericLimits<int32>::Lowest(),
		InvalidMax = TNumericLimits<int32>::Max()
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
			return HashCombine(GetTypeHash(static_cast<int32>(Key.EntryType)), GetTypeHash(Key.EntryID));
		}

		bool operator==(const FSignalFlowEntryKey& InOther) const
		{
			return EntryType == InOther.EntryType && EntryID == InOther.EntryID;
		}

		bool operator<(const FSignalFlowEntryKey& InOther) const
		{
			return EntryType == InOther.EntryType ? EntryID < InOther.EntryID 
												  : static_cast<int32>(EntryType) < static_cast<int32>(InOther.EntryType);
		}

		ESignalFlowEntryType EntryType = ESignalFlowEntryType::SoundSource;
		uint32 EntryID = INDEX_NONE;
	};
} // namespace UE::Audio::Insights

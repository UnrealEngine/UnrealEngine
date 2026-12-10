// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Common.h"
#include "Command.h"

#include "Algo/BinarySearch.h"
#include "IO/Serialization/OnDemandContainerToc.h"
#include "Misc/KeyChainUtilities.h"

namespace UE::IoStore::Tool::Common
{

////////////////////////////////////////////////////////////////////////////////
FKeyChain LoadCryptoKeys(const FContext& Context)
{
	FKeyChain Ret;

	const FString Path = FString(Context.Get<FStringView>(TEXT("-CryptoKeys")));
	if (Path.IsEmpty())
	{
		return Ret;
	}

	KeyChainUtilities::LoadKeyChainFromFile(*Path, Ret);

	return Ret;
}

////////////////////////////////////////////////////////////////////////////////
TBitArray<> GetUploadedPartitions(const Serialization::V2::FOnDemandContainerTocView& Container)
{
	using namespace UE::IoStore::Serialization::V2;

	TBitArray<> Uploaded(false, Container.PartitionEntries.Num());
	for (int32 EntryIndex = 0; EntryIndex < Container.ChunkEntries.Num(); ++EntryIndex)
	{
		const uint32 PartitionIndex = Container.ChunkEntries[EntryIndex].PartitionIndex;
		if (PartitionIndex >= uint32(Uploaded.Num()) || Uploaded[int32(PartitionIndex)])
		{
			continue;
		}

		const bool bAttached = Algo::BinarySearchBy(Container.AttachedChunkEntries, Container.ChunkIds[EntryIndex], &FOnDemandAttachedChunkEntry::ChunkId) != INDEX_NONE;
		if (!bAttached)
		{
			Uploaded[int32(PartitionIndex)] = true;
		}
	}
	return Uploaded;
}

} // namespace UE::IoStore::Tool::Common

// Copyright Epic Games, Inc. All Rights Reserved.

#include "IoStoreAssetMetadataProvider.h"
#include "IoStoreAssetMetadataRegistry.h"

namespace UE::IoStore
{

TMap<FName, FIoStorePriorityValue> FIoStoreAssetMetadataProvider::GetAssetContext(const FIoChunkId& ChunkId) const
{
	TMap<FName, FIoStorePriorityValue> Context;
	FIoStoreAssetMetadataRegistry::Get().GetMetadata(ChunkId, Context);
	return Context;
}

} // namespace UE::IoStore

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/SharedString.h"
#include "CoreTypes.h"
#include "DerivedDataCacheKey.h"
#include "DerivedDataValueId.h"
#include "Hash/Blake3.h"
#include "Memory/MemoryView.h"
#include "Memory/SharedBuffer.h"
#include "Serialization/CustomVersion.h"
#include "Tasks/Task.h"
#include "Templates/Function.h"

class FArchive;

namespace UE::DerivedData { class FRequestOwner; }

namespace UE::MeshPartition
{

bool IsMeshPartitionDerivedDataReadEnabled();

bool IsMeshPartitionDerivedDataWriteEnabled();

/**
 * Identifies one family of Mesh Partition derived data in the cache.
 */
struct FDerivedDataChannel
{
	UE::DerivedData::FCacheBucket Bucket;
	UE::DerivedData::FValueId ValueId;
	UE::FSharedString DisplayName;
};

/**
 * Issues a non-blocking DDC get for the passed key on InOwner. When the get completes, InConsumePayload is launched as a
 * task: on a hit it receives the decompressed payload; on a miss or cancel it receives a null buffer.
 * Safe to call concurrently on the same owner.
 *
 * @return An event triggered after InConsumePayload has run.
 */
UE::Tasks::FTaskEvent RequestDerivedDataPayload(const FDerivedDataChannel& InChannel, const FBlake3Hash& InBuildKey, UE::DerivedData::FRequestOwner& InOwner, TUniqueFunction<void(FSharedBuffer&&)>&& InConsumePayload);

/**
 * Synchronous variant of RequestDerivedDataPayload which blocks the calling thread until the request is complete.
 * Only use where the caller must decide on hit/miss inline; prefer the asynchronous variant
 */
TOptional<FSharedBuffer> TryGetDerivedDataPayload(const FDerivedDataChannel& InChannel, const FBlake3Hash& InBuildKey);

/**
 * Compresses a payload and stores it in the DDC under the passed key. The put completes
 * asynchronously and the payload view only needs to stay valid for the duration of this call.
 */
int64 SaveDerivedDataPayload(const FDerivedDataChannel& InChannel, const FBlake3Hash& InBuildKey, FMemoryView InPayload);

/**
 * Harvests the custom versions a payload serializer consumes by running it over an empty payload into a throwaway archive.
 *
 * These values should be hashed into the ddc key to ensure that if serialization versions change for structs we depend on
 * we will get a cache miss rather than try to deserialize bad data.
 */
FCustomVersionContainer HarvestPayloadCustomVersions(TFunctionRef<void(FArchive&)> InSerializeEmptyPayload);
} // namespace UE::MeshPartition

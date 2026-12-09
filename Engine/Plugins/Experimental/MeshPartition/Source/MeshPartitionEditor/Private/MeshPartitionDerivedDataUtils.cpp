// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionDerivedDataUtils.h"

#include "DerivedDataCache.h"
#include "DerivedDataRequestOwner.h"
#include "HAL/IConsoleManager.h"
#include "MeshPartitionEditorModule.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Serialization/MemoryWriter.h"

static TAutoConsoleVariable<bool> CVarMeshPartitionDDCReadEnabled(
	TEXT("MeshPartition.DDC.Read"),
	true,
	TEXT("Enables fetching Mesh Partition derived data from the derived data cache.")
);

static TAutoConsoleVariable<bool> CVarMeshPartitionDDCWriteEnabled(
	TEXT("MeshPartition.DDC.Write"),
	true,
	TEXT("Enables storing Mesh Partition derived data in the derived data cache.")
);

namespace UE::MeshPartition
{

bool IsMeshPartitionDerivedDataReadEnabled()
{
	return CVarMeshPartitionDDCReadEnabled.GetValueOnAnyThread();
}

bool IsMeshPartitionDerivedDataWriteEnabled()
{
	return CVarMeshPartitionDDCWriteEnabled.GetValueOnAnyThread();
}

UE::Tasks::FTaskEvent RequestDerivedDataPayload(const FDerivedDataChannel& InChannel, const FBlake3Hash& InBuildKey, UE::DerivedData::FRequestOwner& InOwner, TUniqueFunction<void(FSharedBuffer&&)>&& InConsumePayload)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::RequestDerivedDataPayload);

	using namespace UE::DerivedData;

	FCacheKey CacheKey;
	CacheKey.Bucket = InChannel.Bucket;
	CacheKey.Hash = InBuildKey;

	const FCacheGetRequest Request = { InChannel.DisplayName, CacheKey, ECachePolicy::Default };

	UE::Tasks::FTaskEvent ConsumeCompleteEvent{ UE_SOURCE_LOCATION };

	// Because multiple requests may be submitted under the same shared owner, we can't assume anything and have to add a barrier here.
	FRequestBarrier Barrier(InOwner, ERequestBarrierFlags::Priority);

	GetCache().Get(MakeArrayView(&Request, 1), InOwner,
		[Channel = InChannel, ConsumePayload = MoveTemp(InConsumePayload), ConsumeCompleteEvent](FCacheGetResponse&& Response) mutable
		{
			FCompressedBuffer CompressedPayload;
			if (Response.Status == EStatus::Ok)
			{
				CompressedPayload = Response.Record.GetValue(Channel.ValueId).GetData();
				UE_LOGF(LogMegaMeshEditor, Verbose, "%ls DDC Hit %ls", *Channel.DisplayName, *LexToString(Response.Record.GetKey().Hash));
			}

			UE::Tasks::FTask ConsumeTask = UE::Tasks::Launch(TEXT("MeshPartitionConsumeDerivedDataPayload"),
				[CompressedPayload = MoveTemp(CompressedPayload), ConsumePayload = MoveTemp(ConsumePayload)]() mutable
				{
					ConsumePayload(CompressedPayload.Decompress());
				});

			ConsumeCompleteEvent.AddPrerequisites(UE::Tasks::Prerequisites(ConsumeTask));
			ConsumeCompleteEvent.Trigger();
		}
	);

	return ConsumeCompleteEvent;
}

TOptional<FSharedBuffer> TryGetDerivedDataPayload(const FDerivedDataChannel& InChannel, const FBlake3Hash& InBuildKey)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::TryGetDerivedDataPayload);

	using namespace UE::DerivedData;

	FCacheKey CacheKey;
	CacheKey.Bucket = InChannel.Bucket;
	CacheKey.Hash = InBuildKey;

	const FCacheGetRequest Request = { InChannel.DisplayName, CacheKey, ECachePolicy::Default };

	// Blocking priority because we know this thread will be blocked waiting on the request.
	FRequestOwner RequestOwner(EPriority::Blocking);

	TOptional<FSharedBuffer> Payload;

	GetCache().Get(MakeArrayView(&Request, 1), RequestOwner,
				   [&Payload, &InChannel](FCacheGetResponse&& Response)
				   {
					   if (Response.Status == EStatus::Ok)
					   {
						   const FCompressedBuffer& CompressedBuffer = Response.Record.GetValue(InChannel.ValueId).GetData();
						   Payload.Emplace(CompressedBuffer.Decompress());
						   UE_LOGF(LogMegaMeshEditor, Log, "%ls DDC Hit %ls", *InChannel.DisplayName, *LexToString(Response.Record.GetKey().Hash));
					   }
				   });

	RequestOwner.Wait();

	return Payload;
}

int64 SaveDerivedDataPayload(const FDerivedDataChannel& InChannel, const FBlake3Hash& InBuildKey, const FMemoryView InPayload)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::SaveDerivedDataPayload);

	using namespace UE::DerivedData;

	FCacheKey CacheKey;
	CacheKey.Bucket = InChannel.Bucket;
	CacheKey.Hash = InBuildKey;

	FCacheRecordBuilder RecordBuilder(CacheKey);
	RecordBuilder.AddValue(InChannel.ValueId, FValue::Compress(FSharedBuffer::MakeView(InPayload)));

	FRequestOwner RequestOwner(EPriority::Normal);
	const FCachePutRequest PutRequest = { InChannel.DisplayName, RecordBuilder.Build(), ECachePolicy::Default };
	GetCache().Put(MakeArrayView(&PutRequest, 1), RequestOwner);

	// Keep the put request alive when the RequestOwner goes out of scope to ensure it continues to process the request asynchronously.
	RequestOwner.KeepAlive();

	UE_LOGF(LogMegaMeshEditor, Verbose, "%ls DDC Put %ls", *InChannel.DisplayName, *LexToString(CacheKey.Hash));
	return static_cast<int64>(InPayload.GetSize());
}

FCustomVersionContainer HarvestPayloadCustomVersions(TFunctionRef<void(FArchive&)> InSerializeEmptyPayload)
{
	TArray<uint8> Scratch;
	FMemoryWriter Ar(Scratch, /*bIsPersistent*/ true);
	InSerializeEmptyPayload(Ar);
	return Ar.GetCustomVersions();
}

} // namespace UE::MeshPartition

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Async/Mutex.h"
#include "CoreTypes.h"
#include "DerivedDataCache.h"
#include "Templates/PimplPtr.h"

#define UE_API DERIVEDDATACACHE_API

class FArchive;
class FCbObjectView;
class FCbWriter;

namespace UE::DerivedData { class FCacheKeyFilter; }
namespace UE::DerivedData { class FCacheMethodFilter; }
namespace UE::DerivedData { class ICacheStoreOwner; }
namespace UE::DerivedData { class ILegacyCacheStore; }
namespace UE::DerivedData { enum class ECachePolicy : uint32; }
namespace UE::DerivedData { enum class EPriority : uint8; }

namespace UE::DerivedData
{

class ICacheReplayWriter
{
public:
	UE_API void Write(TConstArrayView<FCachePutRequest> Requests, EPriority Priority);
	UE_API void Write(TConstArrayView<FCacheGetRequest> Requests, TConstArrayView<FCacheGetResponse> Responses, EPriority Priority);
	UE_API void Write(TConstArrayView<FCachePutValueRequest> Requests, EPriority Priority);
	UE_API void Write(TConstArrayView<FCacheGetValueRequest> Requests, TConstArrayView<FCacheGetValueResponse> Responses, EPriority Priority);
	UE_API void Write(TConstArrayView<FCacheGetChunkRequest> Requests, TConstArrayView<FCacheGetChunkResponse> Responses, EPriority Priority);

	ICacheReplayWriter() = default;
	virtual ~ICacheReplayWriter() = default;

	// Do not call directly unless forwarding from another ICacheReplayWriter.
	virtual void SerializeBatch(const FCbWriter& Batch) = 0;
};

class FCacheReplayArchiveWriter final : public ICacheReplayWriter
{
public:
	UE_API explicit FCacheReplayArchiveWriter(FArchive& Ar, uint64 CompressionBlockSize = 256 * 1024);
	UE_API ~FCacheReplayArchiveWriter() final;

	FCacheReplayArchiveWriter(const FCacheReplayArchiveWriter&) = delete;
	FCacheReplayArchiveWriter& operator=(const FCacheReplayArchiveWriter&) = delete;

	void SerializeBatch(const FCbWriter& Batch) final;

private:
	void WriteCompressedBinaryToArchive(const FSharedBuffer& RawBinary);
	void FlushCompressedBinaryToArchive();

	FArchive& Ar;
	FUniqueBuffer RawBlock;
	FMutableMemoryView RawBlockTail;
	FMutex Mutex;
};

class FCacheReplayReader
{
public:
	static constexpr uint64 DefaultScratchSize = 1024;

	UE_API explicit FCacheReplayReader(ILegacyCacheStore* TargetCache);

	UE_API void SetKeyFilter(FCacheKeyFilter KeyFilter);
	UE_API void SetMethodFilter(FCacheMethodFilter MethodFilter);
	UE_API void SetPolicyTransform(ECachePolicy AddFlags, ECachePolicy RemoveFlags);
	UE_API void SetPriorityOverride(EPriority Priority);

	UE_API void ReadFromFileAsync(const TCHAR* ReplayPath, ICacheStoreOwner* Owner, uint64 ScratchSize = DefaultScratchSize);
	UE_API bool ReadFromFile(const TCHAR* ReplayPath, uint64 ScratchSize = DefaultScratchSize);
	UE_API bool ReadFromArchive(FArchive& ReplayAr, uint64 ScratchSize = DefaultScratchSize);
	UE_API bool ReadFromObject(FCbObjectView Object);

	UE_API void WaitForAsyncReads();

private:
	class FState;
	TPimplPtr<FState> State;
};

} // UE::DerivedData

#undef UE_API

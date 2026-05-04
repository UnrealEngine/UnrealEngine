// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreTypes.h"
#include "AutoRTFM.h"
#include "HAL/PlatformMath.h"
#include "UObject/RemoteExecutor.h"
#include "RemoteHeap.generated.h"

namespace UE
{
// Sends a cache line to another server (for read or exclusive response)
// Includes LastMutatorServerId so the receiver knows the sharing tree root
extern TDelegate<void(uint64 /*Address*/, FRemoteServerId /*Destination*/,
	TConstArrayView<uint8> /*Data*/, FRemoteServerId /*LastMutatorServerId*/,
	uint64 /*LineVersion*/, uint64 /*AllocationBase*/, uint64 /*AllocationSize*/)>
	RemoteHeapSendLineDelegate;

// Requests a cache line for read (Shared) access
extern TDelegate<void(uint64 /*Address*/, FRemoteServerId /*ExpectedOwner*/,
	FRemoteWorkPriority /*Priority*/, FRemoteServerId /*Destination*/)>
	RemoteHeapRequestLineReadDelegate;

// Requests a cache line for exclusive (write) access
// HasDataAtVersion: the line version the requester currently holds; 0 means
// the requester has no data. An ack-server must send the line data iff its
// LocalLineVersion > HasDataAtVersion. Line versions start at 1 (see the
// allocator), so 0 is an unambiguous "no data" sentinel.
extern TDelegate<void(uint64 /*Address*/, FRemoteServerId /*ExpectedOwner*/,
	FRemoteWorkPriority /*Priority*/, FRemoteServerId /*Destination*/,
	uint64 /*HasDataAtVersion*/)>
	RemoteHeapRequestLineExclusiveDelegate;

// Acknowledge eviction of a cache line for exclusive request
// Includes the list of servers the evicting server forwarded the invalidation to
extern TDelegate<void(FRemoteServerId /*Destination*/,
	uint64 /*Address*/, uint64 /*LineVersion*/,
	const TArray<FRemoteServerId>& /*ForwardedServers*/)>
	RemoteHeapExclusiveAckDelegate;

extern TDelegate<void(uint64 /*Address*/, FRemoteServerId /*Owner*/)> RemoteHeapDeallocateDelegate;

// Notifies a server that a line it requested has been deallocated by the allocating server
extern TDelegate<void(uint64 /*Address*/, FRemoteServerId /*Destination*/)>
	RemoteHeapNotifyLineDeallocatedDelegate;

const uint64 RemoteHeapSizePerServer = 0x0000000400000000ull; // 16GiB
constexpr uint64 RemoteHeapLineSize = 128;

class FRemoteHeapBuddyAllocator
{
	static constexpr int32 MinBlockSizeLog2 = (int32)FPlatformMath::FloorLog2_64(RemoteHeapLineSize);
	static constexpr int32 OrderCount = (int32)FPlatformMath::FloorLog2_64(RemoteHeapSizePerServer) - MinBlockSizeLog2 + 1;

	// FreeBitmap holds one bit per buddy block at this order. Summary holds one
	// bit per word of FreeBitmap, set iff that word is non-zero, so Allocate can
	// skip large empty regions instead of scanning every FreeBitmap word.
	struct FOrderBitmap
	{
		TArray<uint64> FreeBitmap;
		TArray<uint64> Summary;

		void Init(int32 BlockCount);
		int32 FindFirstSet() const;
		bool TestBit(int32 BitIndex) const;
		void SetBit(int32 BitIndex);
		void ClearBit(int32 BitIndex);
	};

	uint64 Base = 0;
	FOrderBitmap OrderBitmaps[OrderCount];

public:
	void SetBase(uint64 InBase);
	uint64 Allocate(uint64 Size);
	void Free(uint64 Address, uint64 Size);
};

enum class ERemoteHeapLineState : uint8
{
	Exclusive,
	Shared,
	Remote,
};

struct SRemoteHeapLineData
{
	uint8 Data[RemoteHeapLineSize] = {};
	uint64 Address = 0;
};

struct SRemoteHeapLineEntry : SRemoteHeapLineData
{
	ERemoteHeapLineState State = ERemoteHeapLineState::Exclusive;
	FRemoteServerId LastMutatorServerId;
	TArray<FRemoteServerId> RemoteServers;
	uint64 LineVersion = 0;
	uint64 AllocationBase = 0;
	uint64 AllocationSize = 0;
};

struct FRemoteHeapSpeculativeLine
{
	static constexpr int32 NumMaskWords = (RemoteHeapLineSize + 63) / 64;

	uint64 Address = 0;
	TArray<uint8> Data;
	uint64 WrittenMask[NumMaskWords] = {};

	// Sets the bits in WrittenMask covering bytes [Offset, Offset+Count). Count > 0.
	void MarkBytesWritten(uint64 Offset, uint64 Count);

	// Returns true iff every bit covering bytes [Offset, Offset+Count) is set. Count > 0.
	bool TestAllBytesWritten(uint64 Offset, uint64 Count) const;
};

class FRemoteHeapRequest
{
public:
	FRemoteTransactionId RequestId;
	FRemoteWorkPriority Priority;

	TMap<uint64, ERemoteHeapLineState> RequestedLines;

	// Exclusive heap lines copied here for mutation. Also receives Shared lines
	// promoted speculatively (in which case bHasSpeculativeWrites is set).
	TMap<uint64, SRemoteHeapLineData> LocalMutatedLines;

	// Lines written speculatively because we did not have Exclusive and don't
	// have any of the line data. Reads of bytes not set in WrittenMask abort.
	TMap<uint64, FRemoteHeapSpeculativeLine> LocalSpeculativeMutatedLines;

	bool bHasSpeculativeWrites = false;

	// Cached pointers for the most recently looked-up line
	// CachedLineAddress == 0 means the cache is empty.
	uint64 CachedLineAddress = 0;
	SRemoteHeapLineData* CachedMutatedLine = nullptr;
	FRemoteHeapSpeculativeLine* CachedSpeculativeLine = nullptr;
	SRemoteHeapLineEntry* CachedHeapLineEntry = nullptr;

	void InvalidateLineLookupCache()
	{
		CachedLineAddress = 0;
		CachedMutatedLine = nullptr;
		CachedSpeculativeLine = nullptr;
		CachedHeapLineEntry = nullptr;
	}
};

class FRemoteHeapOutgoingLineRequest
{
public:
	uint64 Address = 0;
	FRemoteServerId DestinationServerId;
	FRemoteWorkPriority RequestPriority;
	ERemoteHeapLineState RequestedAccess;
	uint64 HasDataAtVersion = 0;

	FString ToString() const
	{
		return FString::Format(TEXT("[address %llx dest %s %s %s has-data-v%llu]"),
			{Address,
			*DestinationServerId.ToString(),
			*RequestPriority.ToString(),
			RequestedAccess == ERemoteHeapLineState::Exclusive ? TEXT("exclusive") : TEXT("read"),
			HasDataAtVersion});
	}
};

class FRemoteHeapOutgoingLineRequests
{
public:
	uint64 Address = 0;

	// IndividualRequests is sorted by priority (highest first)
	TArray<FRemoteHeapOutgoingLineRequest> IndividualRequests;
};

class FRemoteHeapLineRequest
{
public:
	uint64 Address = 0;
	FRemoteWorkPriority RequestPriority;
	ERemoteHeapLineState RequestedAccess;
	uint64 AckVersion = 0;
	TSet<FRemoteServerId> NeededAcks;
	TSet<FRemoteServerId> ReceivedAcks;

	bool AreAcksSatisfied() const
	{
		if (ReceivedAcks.Num() < NeededAcks.Num())
		{
			return false;
		}
		for (const FRemoteServerId& Needed : NeededAcks)
		{
			if (!ReceivedAcks.Contains(Needed))
			{
				return false;
			}
		}
		return true;
	}
};

class FRemoteHeap : public FRemoteSubsystem<FRemoteHeap, FRemoteHeapRequest>
{
	using FRemoteSubsystem::FRemoteSubsystem;

	FRemoteHeapBuddyAllocator BuddyAllocator;

	TMap<uint64, SRemoteHeapLineEntry> HeapLines;

	// this is a list of heap lines that we have locally that 
	// other servers are asking for
	TArray<FRemoteHeapOutgoingLineRequests> OutgoingLineRequests;

	// this is a list of heap lines that we have sent requests
	// for and are awaiting responses
	TArray<FRemoteHeapLineRequest> PendingLineRequests;

	void NotifyIndividualRequestsDeallocated(const TArray<FRemoteHeapOutgoingLineRequest>& IndividualRequests);
	void ForwardIndividualRequests(FRemoteServerId DestinationServer, const TArray<FRemoteHeapOutgoingLineRequest>& IndividualRequests);

	enum class ELineRequestAction { Consumed, Advance, Retry };
	SRemoteHeapLineEntry* FindHeapLine(uint64 Address);
	const SRemoteHeapLineEntry* FindHeapLine(uint64 Address) const;

	SRemoteHeapLineEntry* AddHeapLine(uint64 Address);
	void RemoveHeapLine(uint64 Address);

	void LookupLineWithCache(uint64 LineAddress);
	ELineRequestAction ProcessExclusiveLineRequest(FRemoteHeapOutgoingLineRequests& LineRequests, SRemoteHeapLineEntry& LineEntry, const FRemoteHeapOutgoingLineRequest& HighestPriorityRequest);
	ELineRequestAction ProcessSharedLineRequest(FRemoteHeapOutgoingLineRequests& LineRequests, SRemoteHeapLineEntry& LineEntry, const FRemoteHeapOutgoingLineRequest& HighestPriorityRequest);


public:
	static void CreateInstance(class FRemoteExecutor* Executor, FRemoteServerId LocalServerId);
	static uint64 GetRemoteHeapBaseAddressForServerId(FRemoteServerId ServerId);

	const TMap<uint64, SRemoteHeapLineEntry>& GetHeapLinesForTesting() const { return HeapLines; }

	const TCHAR* NameForDebug() final { return TEXT("RemoteHeap"); }
	void BeginRequest() final;
	void TickSubsystem() final;
	void TickRequest() final;
	void TickRequestPreCommit() final;
	void TickAbortedRequest() final;
	bool AreDependenciesSatisfied() const final;
	void EndRequest(bool bTransactionCommitted) final;

	void BeginMultiServerCommit(TArray<FRemoteServerId>& OutMultiServerCommitRemoteServers) final;
	void ExecuteMultiServerCommit() final;
	void AbortMultiServerCommit() final;
	void CommitMultiServerCommit() final;
	
	void OnLineReceived(uint64 Address, TConstArrayView<uint8> Data,
		FRemoteServerId LastMutatorServerId, uint64 LineVersion,
		FRemoteServerId SenderServerId, uint64 AllocationBase, uint64 AllocationSize);

	void OnReadLineRequested(uint64 Address, FRemoteWorkPriority Priority,
		FRemoteServerId Destination);

	void OnExclusiveRequested(uint64 Address, FRemoteWorkPriority Priority,
		FRemoteServerId Destination, uint64 HasDataAtVersion);

	void OnExclusiveAck(uint64 Address, uint64 LineVersion,
		FRemoteServerId AckingServer,
		const TArray<FRemoteServerId>& ForwardedServers);

	void OnLineDeallocated(uint64 Address);

	void ExtractHeapRangeReadonly(uint64 StartAddress, uint64 Size, void* DstData, bool bWillWriteHint);
	void InsertHeapRangeMutable(uint64 StartAddress, uint64 Size, const void* SrcData);

	uint8 RemoteHeapRead1(uint64 Addr, bool bWillWriteHint);
	void RemoteHeapWrite1(uint64 Addr, uint8 Value);

	uint16 RemoteHeapRead2(uint64 Addr, bool bWillWriteHint);
	void RemoteHeapWrite2(uint64 Addr, uint16 Value);

	uint32 RemoteHeapRead4(uint64 Addr, bool bWillWriteHint);
	void RemoteHeapWrite4(uint64 Addr, uint32 Value);

	uint64 RemoteHeapRead8(uint64 Addr, bool bWillWriteHint);
	void RemoteHeapWrite8(uint64 Addr, uint64 Value);

	void RemoteHeapRead(void* DestPointer, uint64 Size, uint64 SourceAddress, bool bWillWriteHint);
	void RemoteHeapWrite(uint64 DestAddress, uint64 Size, const void* SourcePointer);

	void* RemoteHeapAllocate(uint64 Size);
	void RemoteHeapDeallocate(void* Ptr);
};

void RemoteHeapOnLineReceived(uint64 Address, TConstArrayView<uint8> Data,
	FRemoteServerId LastMutatorServerId, uint64 LineVersion,
	FRemoteServerId SenderServerId, uint64 AllocationBase, uint64 AllocationSize);
void RemoteHeapOnLineRequested(uint64 Address, FRemoteWorkPriority Priority,
	FRemoteServerId Destination);
void RemoteHeapOnExclusiveRequested(uint64 Address, FRemoteWorkPriority Priority,
	FRemoteServerId Destination, uint64 HasDataAtVersion);
void RemoteHeapOnExclusiveAck(uint64 Address, uint64 LineVersion,
	FRemoteServerId AckingServer,
	const TArray<FRemoteServerId>& ForwardedServers);
void RemoteHeapOnLineDeallocated(uint64 Address);
void RemoteHeapDeallocate(uint64 Address);

} // namespace UE

inline const TCHAR* LexToString(UE::ERemoteHeapLineState State)
{
	switch (State)
	{
	case UE::ERemoteHeapLineState::Exclusive: return TEXT("Exclusive");
	case UE::ERemoteHeapLineState::Shared:    return TEXT("Shared");
	case UE::ERemoteHeapLineState::Remote:    return TEXT("Remote");
	default:                                  return TEXT("Unknown");
	}
}

// ERemoteHeapCoverageFlow is declared at global scope (outside namespace UE) so that
// UHT can generate reflection data for it via UENUM(). The enum is always present;
// only the mutable FRemoteHeapCoverage tracking struct is compiled out in non-test builds.
UENUM()
enum class ERemoteHeapCoverageFlow : uint32
{
	// TickSubsystem flows
	TickSubsystem_LineNotFound_AllocatingServer         UMETA(DisplayName="TickSubsystem: line not found, we are allocator -> notify deallocated"),
	TickSubsystem_LineRemote_Forward                    UMETA(DisplayName="TickSubsystem: line is Remote -> forward to LastMutatorServerId"),
	TickSubsystem_ExclusiveRequest_LineLocked           UMETA(DisplayName="TickSubsystem: lower-priority remote exclusive -> deferred"),
	TickSubsystem_ExclusiveRequest_FromExclusive        UMETA(DisplayName="TickSubsystem: evict Exclusive line, empty ForwardedServers"),
	TickSubsystem_ExclusiveRequest_FromShared_NoPendingWrite UMETA(DisplayName="TickSubsystem: evict Shared line, build ForwardedServers"),
	TickSubsystem_ExclusiveRequest_FromShared_PendingWrite   UMETA(DisplayName="TickSubsystem: yield pending write to higher-priority requester"),
	TickSubsystem_SharedRequest_LineLocked              UMETA(DisplayName="TickSubsystem: lower-priority remote read -> deferred"),
	TickSubsystem_SharedRequest_Served                  UMETA(DisplayName="TickSubsystem: send copy, downgrade Exclusive->Shared if needed"),
	TickSubsystem_SharedRequest_HasPendingExclusiveUpgrade   UMETA(DisplayName="TickSubsystem: add new child to NeededAcks, request eviction"),

	// TickRequest flows
	TickRequest_AlreadySatisfied                        UMETA(DisplayName="TickRequest: line present at required access level, skip"),
	TickRequest_NewExclusiveRequest                     UMETA(DisplayName="TickRequest: no pending write request -> send new exclusive RPC"),
	TickRequest_BoostExclusiveRequest                   UMETA(DisplayName="TickRequest: pending write exists at lower priority -> re-send at higher"),
	TickRequest_NewReadRequest                          UMETA(DisplayName="TickRequest: no pending read request -> send new read RPC"),
	TickRequest_BoostReadRequest                        UMETA(DisplayName="TickRequest: pending read exists at lower priority -> re-send at higher"),
	TickRequest_ReadSkipped_HigherPriorityWrite         UMETA(DisplayName="TickRequest: higher-priority write pending -> skip read request"),

	// OnLineReceived flows
	OnLineReceived_SharedRequestSatisfied               UMETA(DisplayName="OnLineReceived: pending Shared request satisfied, removed"),
	OnLineReceived_ExclusiveRequest_WaitingForAcks      UMETA(DisplayName="OnLineReceived: pending Exclusive request, data arrived, still waiting on acks"),

	// OnExclusiveAck flows
	OnExclusiveAck_Abandoned                            UMETA(DisplayName="OnExclusiveAck: no matching write request -> forward ack onward"),
	OnExclusiveAck_NewerVersion                         UMETA(DisplayName="OnExclusiveAck: ack version newer than tracked -> reset ack tracking"),
	OnExclusiveAck_SameVersion_Promoted                 UMETA(DisplayName="OnExclusiveAck: all acks collected and data present -> promote to Exclusive"),

	// OnLineDeallocated flow
	OnLineDeallocated                                   UMETA(DisplayName="OnLineDeallocated: remove line and pending requests from local cache"),

	Count                                               UMETA(Hidden)
};

namespace UE
{

#if WITH_DEV_AUTOMATION_TESTS

struct FRemoteHeapCoverage
{
	// Clears coverage. Call at the start of each test.
	COREUOBJECT_API static void Reset();

	// Records that a flow was reached.
	COREUOBJECT_API static void RecordFlow(ERemoteHeapCoverageFlow Flow);

	// Returns the coverage bitfield (since last Reset).
	COREUOBJECT_API static uint64 GetCoveredFlows();

	// Returns true if the given flow was hit since the last Reset.
	COREUOBJECT_API static bool IsFlowCovered(ERemoteHeapCoverageFlow Flow);

	// Returns a mask with a bit set for every defined flow (i.e. full coverage).
	COREUOBJECT_API static uint64 GetFullCoverageMask();
};

#endif // WITH_DEV_AUTOMATION_TESTS

struct FRemoteHeapAllocator
{
	using SizeType = int32;

	enum { NeedsElementType = false };
	enum { RequireRangeCheck = true };

	template <typename ElementType>
	struct AllocatorAlignment
	{
		static constexpr size_t Value = RemoteHeapLineSize;
	};

	template<int32 ElementSize>
	using ElementAllocator = FRemoteHeapAllocator;

	COREUOBJECT_API static void* Allocate(uint32 Size);
	COREUOBJECT_API static void Deallocate(void* Pointer);

	struct ForAnyElementType
	{
		COREUOBJECT_API ~ForAnyElementType();

		void* GetAllocation() const
		{
			return Allocation;
		}

		SizeType GetInitialCapacity() const
		{
			return 0;
		}

		SizeType CalculateSlackReserve(SizeType NewMax, SizeType NumBytesPerElement) const
		{
			return DefaultCalculateSlackReserve(NewMax, NumBytesPerElement, false);
		}

		SizeType CalculateSlackShrink(SizeType NewMax, SizeType CurrentMax, SizeType NumBytesPerElement) const
		{
			return DefaultCalculateSlackShrink(NewMax, CurrentMax, NumBytesPerElement, false);
		}

		SizeType CalculateSlackGrow(SizeType NewMax, SizeType CurrentMax, SizeType NumBytesPerElement) const
		{
			return DefaultCalculateSlackGrow(NewMax, CurrentMax, NumBytesPerElement, false);
		}

		SizeType GetAllocatedSize(SizeType CurrentMax, SizeType NumBytesPerElement) const
		{
			return CurrentMax * NumBytesPerElement;
		}

		bool HasAllocation() const
		{
			return Allocation != nullptr;
		}

		COREUOBJECT_API void ResizeAllocation(SizeType CurrentNum, SizeType NewMax, SizeType NumBytesPerElement);

	private:
		void* Allocation = nullptr;
	};

	template<typename ElementType>
	struct ForElementType : public ForAnyElementType
	{
		ElementType* GetAllocation() const
		{
			return (ElementType*)ForAnyElementType::GetAllocation();
		}
	};
};

} // namespace UE

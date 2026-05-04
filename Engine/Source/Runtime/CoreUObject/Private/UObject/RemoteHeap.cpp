// Copyright Epic Games, Inc. All Rights Reserved.
#include "UObject/RemoteHeap.h"
#include "Templates/UnrealTemplate.h"
#include "AutoRTFM.h"


DECLARE_LOG_CATEGORY_EXTERN(LogRemoteHeap, Display, All);
DECLARE_LOG_CATEGORY_EXTERN(LogRemoteHeapDetail, Display, All);

DEFINE_LOG_CATEGORY(LogRemoteHeap);
DEFINE_LOG_CATEGORY(LogRemoteHeapDetail);

const uint64 RemoteHeapBaseAddress   = 0xAA00000000000000ull; // as signed, must be negative

const uint64 RemoteHeapReservedBitCount = 8;
const uint64 RemoteHeapServerIdBitCount = (REMOTE_OBJECT_SERVER_ID_BIT_SIZE + 3ull) & ~3ull;
const uint64 RemoteHeapServerIdMask = (1ull << RemoteHeapServerIdBitCount) - 1ull;

const uint64 RemoteHeapLineMask = ~(UE::RemoteHeapLineSize-1ull);

// Prevent us from having to match this definition to the declaration in the header just to initialize the delegate
#define DEFINE_REMOTE_HEAP_DELEGATE(x) decltype(x) x
	DEFINE_REMOTE_HEAP_DELEGATE(UE::RemoteHeapSendLineDelegate);
	DEFINE_REMOTE_HEAP_DELEGATE(UE::RemoteHeapRequestLineReadDelegate);
	DEFINE_REMOTE_HEAP_DELEGATE(UE::RemoteHeapRequestLineExclusiveDelegate);
	DEFINE_REMOTE_HEAP_DELEGATE(UE::RemoteHeapExclusiveAckDelegate);
	DEFINE_REMOTE_HEAP_DELEGATE(UE::RemoteHeapDeallocateDelegate);
	DEFINE_REMOTE_HEAP_DELEGATE(UE::RemoteHeapNotifyLineDeallocatedDelegate);
#undef DEFINE_REMOTE_HEAP_DELEGATE

#if WITH_DEV_AUTOMATION_TESTS

static uint64 GRemoteHeapCoverage = 0;

namespace UE
{
void FRemoteHeapCoverage::Reset()
{
	GRemoteHeapCoverage = 0;
}

void FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow Flow)
{
	GRemoteHeapCoverage |= 1ull << (uint32)Flow;
}

uint64 FRemoteHeapCoverage::GetCoveredFlows()
{
	return GRemoteHeapCoverage;
}

bool FRemoteHeapCoverage::IsFlowCovered(ERemoteHeapCoverageFlow Flow)
{
	return (GRemoteHeapCoverage & (1ull << (uint32)Flow)) != 0;
}

uint64 FRemoteHeapCoverage::GetFullCoverageMask()
{
	static_assert((uint32)ERemoteHeapCoverageFlow::Count <= 64,
		"ERemoteHeapCoverageFlow has more than 64 entries; switch to a wider type");
	return (1ull << (uint32)ERemoteHeapCoverageFlow::Count) - 1ull;
}
} // namespace UE

#endif // WITH_DEV_AUTOMATION_TESTS

static FRemoteServerId RemoteHeapGetOwnerServerId(uint64 Address)
{
	uint32 ServerIdNum = (uint32)((Address >> (64 - RemoteHeapReservedBitCount - RemoteHeapServerIdBitCount)) & RemoteHeapServerIdMask);
	return FRemoteServerId::FromIdNumber(ServerIdNum);
}

namespace UE
{

void FRemoteHeapSpeculativeLine::MarkBytesWritten(uint64 Offset, uint64 Count)
{
	// Exclusive end of the byte range (one past the last byte written).
	const uint64 End = Offset + Count;
	// Index into WrittenMask containing the first bit of the range.
	const uint64 FirstWord = Offset / 64;
	// Index into WrittenMask containing the last bit of the range (inclusive).
	const uint64 LastWord = (End - 1) / 64;
	// Bit position within FirstWord where the range starts.
	const uint64 FirstShift = Offset % 64;

	if (FirstWord == LastWord)
	{
		// Range fits entirely inside one mask word: build a contiguous bit-run of length Count
		// shifted up to FirstShift. The Count==64 branch avoids UB from (1ull << 64).
		const uint64 RangeMask = (Count == 64) ? ~0ull : (((1ull << Count) - 1) << FirstShift);
		WrittenMask[FirstWord] |= RangeMask;
	}
	else
	{
		// Range straddles word boundaries. Set the high bits of FirstWord, all bits of any
		// fully-covered middle words, then the low bits of LastWord.
		WrittenMask[FirstWord] |= (~0ull) << FirstShift;
		for (uint64 W = FirstWord + 1; W < LastWord; W++)
		{
			WrittenMask[W] = ~0ull;
		}
		// Number of bits to set in LastWord, counting from bit 0.
		const uint64 LastBits = ((End - 1) % 64) + 1;
		const uint64 LastMask = (LastBits == 64) ? ~0ull : ((1ull << LastBits) - 1);
		WrittenMask[LastWord] |= LastMask;
	}
}

bool FRemoteHeapSpeculativeLine::TestAllBytesWritten(uint64 Offset, uint64 Count) const
{
	// Exclusive end of the byte range to test.
	const uint64 End = Offset + Count;
	// Index into WrittenMask containing the first bit of the range.
	const uint64 FirstWord = Offset / 64;
	// Index into WrittenMask containing the last bit of the range (inclusive).
	const uint64 LastWord = (End - 1) / 64;
	// Bit position within FirstWord where the range starts.
	const uint64 FirstShift = Offset % 64;

	if (FirstWord == LastWord)
	{
		// Range fits in one word — the mask must equal the AND'd region.
		const uint64 RangeMask = (Count == 64) ? ~0ull : (((1ull << Count) - 1) << FirstShift);
		return (WrittenMask[FirstWord] & RangeMask) == RangeMask;
	}

	// Range straddles words: check the high bits of FirstWord, all bits of any middle
	// words, then the low bits of LastWord.
	const uint64 FirstMask = (~0ull) << FirstShift;
	if ((WrittenMask[FirstWord] & FirstMask) != FirstMask)
	{
		return false;
	}
	for (uint64 W = FirstWord + 1; W < LastWord; W++)
	{
		if (WrittenMask[W] != ~0ull)
		{
			return false;
		}
	}
	// Number of bits in LastWord that fall inside the range, counting from bit 0.
	const uint64 LastBits = ((End - 1) % 64) + 1;
	const uint64 LastMask = (LastBits == 64) ? ~0ull : ((1ull << LastBits) - 1);
	return (WrittenMask[LastWord] & LastMask) == LastMask;
}

uint64 FRemoteHeap::GetRemoteHeapBaseAddressForServerId(FRemoteServerId ServerId)
{
	uint64 ServerIdNum = ServerId.GetIdNumber();

	uint64 BaseAddress = RemoteHeapBaseAddress;
	BaseAddress |= (ServerIdNum << (64 - RemoteHeapReservedBitCount - RemoteHeapServerIdBitCount));

	return BaseAddress;
}

void FRemoteHeapBuddyAllocator::FOrderBitmap::Init(int32 BlockCount)
{
	check(BlockCount > 0);
	
	int32 WordCount = (BlockCount + 63) / 64;
	FreeBitmap.SetNumZeroed(WordCount);
	int32 SummaryWordCount = (WordCount + 63) / 64;
	Summary.SetNumZeroed(SummaryWordCount);
}

int32 FRemoteHeapBuddyAllocator::FOrderBitmap::FindFirstSet() const
{
	for (int32 SummaryIndex = 0; SummaryIndex < Summary.Num(); ++SummaryIndex)
	{
		uint64 SummaryWord = Summary[SummaryIndex];
		if (SummaryWord != 0)
		{
			int32 SummaryBit = (int32)FMath::CountTrailingZeros64(SummaryWord);
			int32 WordIndex = SummaryIndex * 64 + SummaryBit;
			uint64 Word = FreeBitmap[WordIndex];
			int32 BitIndex = (int32)FMath::CountTrailingZeros64(Word);
			return WordIndex * 64 + BitIndex;
		}
	}
	return -1;
}

bool FRemoteHeapBuddyAllocator::FOrderBitmap::TestBit(int32 BitIndex) const
{
	return (FreeBitmap[BitIndex / 64] & (1ull << (BitIndex % 64))) != 0;
}

void FRemoteHeapBuddyAllocator::FOrderBitmap::SetBit(int32 BitIndex)
{
	int32 WordIndex = BitIndex / 64;
	int32 BitInWord = BitIndex % 64;
	uint64& Word = FreeBitmap[WordIndex];
	bool bWasZero = (Word == 0);
	Word |= (1ull << BitInWord);
	if (bWasZero)
	{
		Summary[WordIndex / 64] |= (1ull << (WordIndex % 64));
	}
}

void FRemoteHeapBuddyAllocator::FOrderBitmap::ClearBit(int32 BitIndex)
{
	int32 WordIndex = BitIndex / 64;
	int32 BitInWord = BitIndex % 64;
	uint64& Word = FreeBitmap[WordIndex];
	Word &= ~(1ull << BitInWord);
	if (Word == 0)
	{
		Summary[WordIndex / 64] &= ~(1ull << (WordIndex % 64));
	}
}

void FRemoteHeapBuddyAllocator::SetBase(uint64 InBase)
{
	check(OrderCount > 0);

	Base = InBase;
	for (int32 Order = 0; Order < OrderCount; ++Order)
	{
		int32 BlockCount = (int32)(1ull << (OrderCount - 1 - Order));
		OrderBitmaps[Order].Init(BlockCount);
	}
	// Mark the single top-level block as free
	OrderBitmaps[OrderCount - 1].SetBit(0);
}

uint64 FRemoteHeapBuddyAllocator::Allocate(uint64 Size)
{
	// Round up to next power of two, minimum MinBlockSize
	if (Size <= (1ull << MinBlockSizeLog2))
	{
		Size = 1ull << MinBlockSizeLog2;
	}
	else
	{
		Size = FMath::RoundUpToPowerOfTwo64(Size);
	}

	int32 TargetOrder = (int32)FMath::FloorLog2_64(Size) - MinBlockSizeLog2;

	// Search for a free block starting at target order
	for (int32 Order = TargetOrder; Order < OrderCount; ++Order)
	{
		int32 BlockIndex = OrderBitmaps[Order].FindFirstSet();
		if (BlockIndex < 0)
		{
			continue;
		}

		OrderBitmaps[Order].ClearBit(BlockIndex);

		// Split down to target order
		int32 CurrentBlockIndex = BlockIndex;
		for (int32 SplitOrder = Order - 1; SplitOrder >= TargetOrder; --SplitOrder)
		{
			int32 LeftChild = CurrentBlockIndex * 2;
			int32 RightChild = LeftChild + 1;

			// Mark the right child (buddy) as free
			OrderBitmaps[SplitOrder].SetBit(RightChild);

			// Continue splitting the left child
			CurrentBlockIndex = LeftChild;
		}

		return Base + ((uint64)CurrentBlockIndex << (TargetOrder + MinBlockSizeLog2));
	}

	return 0; // allocation failed
}

void FRemoteHeapBuddyAllocator::Free(uint64 Address, uint64 Size)
{
	// Round up to next power of two, minimum MinBlockSize
	if (Size <= (1ull << MinBlockSizeLog2))
	{
		Size = 1ull << MinBlockSizeLog2;
	}
	else
	{
		Size = FMath::RoundUpToPowerOfTwo64(Size);
	}

	int32 Order = (int32)FMath::FloorLog2_64(Size) - MinBlockSizeLog2;
	int32 BlockIndex = (int32)((Address - Base) >> (Order + MinBlockSizeLog2));

	// Try to coalesce with buddy
	while (Order < OrderCount - 1)
	{
		int32 BuddyIndex = BlockIndex ^ 1;
		if (OrderBitmaps[Order].TestBit(BuddyIndex))
		{
			// Buddy is free - clear buddy's bit and merge up
			OrderBitmaps[Order].ClearBit(BuddyIndex);
			BlockIndex >>= 1;
			Order++;
		}
		else
		{
			break;
		}
	}

	// Mark our block as free
	OrderBitmaps[Order].SetBit(BlockIndex);
}

void RemoteHeapRedirectedLoad(void* DestPointer, uint64_t Size, uint64_t SourceAddress, bool bWillWriteHint)
{
	switch(Size)
	{
	case 8: *(uint64*)DestPointer = FRemoteHeap::Instance->RemoteHeapRead8(SourceAddress, bWillWriteHint); break;
	case 4: *(uint32*)DestPointer = FRemoteHeap::Instance->RemoteHeapRead4(SourceAddress, bWillWriteHint); break;
	case 2: *(uint16*)DestPointer = FRemoteHeap::Instance->RemoteHeapRead2(SourceAddress, bWillWriteHint); break;
	case 1: *(uint8*)DestPointer = FRemoteHeap::Instance->RemoteHeapRead1(SourceAddress, bWillWriteHint); break;
	default: FRemoteHeap::Instance->RemoteHeapRead(DestPointer, Size, SourceAddress, bWillWriteHint); break;
	}
}

void RemoteHeapRedirectedLoad8(void* DestPointer, uint64_t SourceAddress, bool bWillWriteHint)
{
	*(uint64*)DestPointer = FRemoteHeap::Instance->RemoteHeapRead8(SourceAddress, bWillWriteHint);
}

void RemoteHeapRedirectedLoad4(void* DestPointer, uint64_t SourceAddress, bool bWillWriteHint)
{
	*(uint32*)DestPointer = FRemoteHeap::Instance->RemoteHeapRead4(SourceAddress, bWillWriteHint);
}

void RemoteHeapRedirectedLoad2(void* DestPointer, uint64_t SourceAddress, bool bWillWriteHint)
{
	*(uint16*)DestPointer = FRemoteHeap::Instance->RemoteHeapRead2(SourceAddress, bWillWriteHint);
}

void RemoteHeapRedirectedLoad1(void* DestPointer, uint64_t SourceAddress, bool bWillWriteHint)
{
	*(uint8*)DestPointer = FRemoteHeap::Instance->RemoteHeapRead1(SourceAddress, bWillWriteHint);
}

void RemoteHeapRedirectedStore(uint64_t DestAddress, uint64_t Size, const void* SourcePointer)
{
	switch(Size)
	{
	case 8: FRemoteHeap::Instance->RemoteHeapWrite8(DestAddress, *(uint64*)SourcePointer); break;
	case 4: FRemoteHeap::Instance->RemoteHeapWrite4(DestAddress, *(uint32*)SourcePointer); break;
	case 2: FRemoteHeap::Instance->RemoteHeapWrite2(DestAddress, *(uint16*)SourcePointer); break;
	case 1: FRemoteHeap::Instance->RemoteHeapWrite1(DestAddress, *(uint8*)SourcePointer); break;
	default: FRemoteHeap::Instance->RemoteHeapWrite(DestAddress, Size, SourcePointer); break;
	}
}

void RemoteHeapRedirectedStore8(uint64_t DestAddress, const void* SourcePointer)
{
	FRemoteHeap::Instance->RemoteHeapWrite8(DestAddress, *(uint64*)SourcePointer);
}

void RemoteHeapRedirectedStore4(uint64_t DestAddress, const void* SourcePointer)
{
	FRemoteHeap::Instance->RemoteHeapWrite4(DestAddress, *(uint32*)SourcePointer);
}

void RemoteHeapRedirectedStore2(uint64_t DestAddress, const void* SourcePointer)
{
	FRemoteHeap::Instance->RemoteHeapWrite2(DestAddress, *(uint16*)SourcePointer);
}

void RemoteHeapRedirectedStore1(uint64_t DestAddress, const void* SourcePointer)
{
	FRemoteHeap::Instance->RemoteHeapWrite1(DestAddress, *(uint8*)SourcePointer);
}

void FRemoteHeap::CreateInstance(FRemoteExecutor* Executor, FRemoteServerId LocalServerId)
{
	FRemoteHeap* Heap = new FRemoteHeap(LocalServerId);
	Instance = Heap;

#if UE_WITH_REMOTE_OBJECT_HANDLE && UE_AUTORTFM
	RemoteExecutor::RegisterRemoteSubsystem(Executor, Heap);

	uint64 LocalServerHeapBaseAddress = GetRemoteHeapBaseAddressForServerId(LocalServerId);

	Heap->BuddyAllocator.SetBase(LocalServerHeapBaseAddress);

	// Register the heap redirect callbacks once (they route through FRemoteHeap::Instance)
	static bool bCallbacksRegistered = false;
	if (!bCallbacksRegistered)
	{
		AutoRTFM::FHeapRedirectCallbacks Callbacks;
		// the address space is encoded as the bottom nibble of the top byte
		Callbacks.AddressSpace = (RemoteHeapBaseAddress >> 56) & 0x0F;
		Callbacks.RedirectedLoad = &RemoteHeapRedirectedLoad;
		Callbacks.RedirectedLoad8 = &RemoteHeapRedirectedLoad8;
		Callbacks.RedirectedLoad4 = &RemoteHeapRedirectedLoad4;
		Callbacks.RedirectedLoad2 = &RemoteHeapRedirectedLoad2;
		Callbacks.RedirectedLoad1 = &RemoteHeapRedirectedLoad1;
		Callbacks.RedirectedStore = &RemoteHeapRedirectedStore;
		Callbacks.RedirectedStore8 = &RemoteHeapRedirectedStore8;
		Callbacks.RedirectedStore4 = &RemoteHeapRedirectedStore4;
		Callbacks.RedirectedStore2 = &RemoteHeapRedirectedStore2;
		Callbacks.RedirectedStore1 = &RemoteHeapRedirectedStore1;
		AutoRTFM::RegisterHeapRedirectCallbacks(Callbacks);
		bCallbacksRegistered = true;
	}

	UE_LOGF(LogRemoteHeap, Display, "FRemoteHeap Initialized: BaseAddress %llx", LocalServerHeapBaseAddress);
#endif
}

void FRemoteHeap::BeginRequest()
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	UE_LOGF(LogRemoteHeap, VeryVerbose, "BeginRequest: request %ls %ls",
		*ActiveRequest->RequestId.ToString(),
		*ActiveRequest->Priority.ToString());
#endif
}

void FRemoteHeap::ForwardIndividualRequests(FRemoteServerId DestinationServer, const TArray<FRemoteHeapOutgoingLineRequest>& IndividualRequests)
{
	for (int32 LineRequestIndex = 0; LineRequestIndex < IndividualRequests.Num(); LineRequestIndex++)
	{
		const FRemoteHeapOutgoingLineRequest& LineRequest = IndividualRequests[LineRequestIndex];

		if (DestinationServer != LineRequest.DestinationServerId)
		{
			if (LineRequest.RequestedAccess == ERemoteHeapLineState::Exclusive)
			{
				RemoteHeapRequestLineExclusiveDelegate.ExecuteIfBound(LineRequest.Address, DestinationServer, LineRequest.RequestPriority, LineRequest.DestinationServerId, LineRequest.HasDataAtVersion);
			}
			else
			{
				RemoteHeapRequestLineReadDelegate.ExecuteIfBound(LineRequest.Address, DestinationServer, LineRequest.RequestPriority, LineRequest.DestinationServerId);
			}

			UE_LOGF(LogRemoteHeap, VeryVerbose, "Forwarding request for line %llx to server %ls for %ls",
				LineRequest.Address,
				*DestinationServer.ToString(),
				*LineRequest.DestinationServerId.ToString());
		}
		else
		{
			UE_LOGF(LogRemoteHeap, VeryVerbose, "Dropping request-to-itself for line %llx to server %ls",
				LineRequest.Address,
				*DestinationServer.ToString());
		}

	}
}

void FRemoteHeap::NotifyIndividualRequestsDeallocated(const TArray<FRemoteHeapOutgoingLineRequest>& IndividualRequests)
{
	for (int32 LineRequestIndex = 0; LineRequestIndex < IndividualRequests.Num(); LineRequestIndex++)
	{
		const FRemoteHeapOutgoingLineRequest& LineRequest = IndividualRequests[LineRequestIndex];

		RemoteHeapNotifyLineDeallocatedDelegate.ExecuteIfBound(LineRequest.Address, LineRequest.DestinationServerId);

		UE_LOGF(LogRemoteHeap, Verbose, "Line %llx deallocated: notifying requesting server %ls",
			LineRequest.Address,
			*LineRequest.DestinationServerId.ToString());
	}
}


SRemoteHeapLineEntry* FRemoteHeap::FindHeapLine(uint64 Address)
{
	return HeapLines.Find(Address);
}

const SRemoteHeapLineEntry* FRemoteHeap::FindHeapLine(uint64 Address) const
{
	return HeapLines.Find(Address);
}

SRemoteHeapLineEntry* FRemoteHeap::AddHeapLine(uint64 Address)
{
	SRemoteHeapLineEntry& Entry = HeapLines.Add(Address);

	if (ActiveRequest)
	{
		ActiveRequest->InvalidateLineLookupCache();
	}

	return &Entry;
}

void FRemoteHeap::RemoveHeapLine(uint64 Address)
{
	HeapLines.Remove(Address);

	if (ActiveRequest)
	{
		ActiveRequest->InvalidateLineLookupCache();
	}
}

void FRemoteHeap::LookupLineWithCache(uint64 LineAddress)
{
	if (ActiveRequest->CachedLineAddress == LineAddress)
	{
		return;
	}

	ActiveRequest->CachedLineAddress = LineAddress;
	ActiveRequest->CachedMutatedLine = ActiveRequest->LocalMutatedLines.Find(LineAddress);
	ActiveRequest->CachedSpeculativeLine = ActiveRequest->LocalSpeculativeMutatedLines.Find(LineAddress);
	ActiveRequest->CachedHeapLineEntry = FindHeapLine(LineAddress);
}

FRemoteHeap::ELineRequestAction FRemoteHeap::ProcessExclusiveLineRequest(
	FRemoteHeapOutgoingLineRequests& LineRequests,
	SRemoteHeapLineEntry& LineEntry,
	const FRemoteHeapOutgoingLineRequest& HighestPriorityRequest)
{
	//
	// they are looking for exclusive access - are they higher priority than all of our requests for the line?
	//
	bool bLineLocked = false;

	for (int32 RequestIndex = 0; RequestIndex < GetRequestCount(); RequestIndex++)
	{
		FRemoteHeapRequest* LocalRequest = GetRequestByIndex(RequestIndex);

		if (IsHigherPriority(LocalRequest->Priority, HighestPriorityRequest.RequestPriority))
		{
			bLineLocked = LocalRequest->RequestedLines.Contains(LineEntry.Address);

			if (bLineLocked)
			{
				UE_LOGF(LogRemoteHeap, VeryVerbose, "TickSubsystem line %llx locked: remote exclusive request %ls is lower priority than local request %ls",
					HighestPriorityRequest.Address,
					*HighestPriorityRequest.RequestPriority.ToString(),
					*LocalRequest->Priority.ToString());
				break;
			}
		}
	}

	if (bLineLocked)
	{
#if WITH_DEV_AUTOMATION_TESTS
		FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::TickSubsystem_ExclusiveRequest_LineLocked);
#endif
		return ELineRequestAction::Advance;
	}

	//
	// we have the line data (Shared or Exclusive) and we are giving it up to an Exclusive requestor
	//

	// Send line data if the requestor's copy is stale (or they have none). The
	// requestor advertises the version of data they currently hold; if ours is
	// newer, they need the fresh copy before mutating.
	if (LineEntry.LineVersion > HighestPriorityRequest.HasDataAtVersion)
	{
		UE_LOGF(LogRemoteHeap, VeryVerbose, "ProcessExclusiveLineRequest: sending line %llx data to %ls (local v%llu > requestor v%llu)",
			LineEntry.Address, *HighestPriorityRequest.DestinationServerId.ToString(),
			LineEntry.LineVersion, HighestPriorityRequest.HasDataAtVersion);

		RemoteHeapSendLineDelegate.ExecuteIfBound(LineEntry.Address,
			HighestPriorityRequest.DestinationServerId, LineEntry.Data, HighestPriorityRequest.DestinationServerId,
			LineEntry.LineVersion, LineEntry.AllocationBase, LineEntry.AllocationSize);
	}
	else
	{
		UE_LOGF(LogRemoteHeap, VeryVerbose, "ProcessExclusiveLineRequest: NOT sending line %llx data to %ls (local v%llu <= requestor v%llu)",
			LineEntry.Address, *HighestPriorityRequest.DestinationServerId.ToString(),
			LineEntry.LineVersion, HighestPriorityRequest.HasDataAtVersion);
	}

	// now build the ForwardedServers list for them (the set of servers that the requestor needs
	// to hear an Ack from before they can consider the line exclusive to them)
	//
	// three situations:
	//
	// - we have the line Exclusive, ack it with empty ForwardedServers
	//
	// - we have the line Shared AND we have a write request in-progress:
	//   - ForwardedServers is just the servers we're waiting on Acks from
	//
	// - we have the line Shared and do NOT have a write request in-progress:
	//   - ForwardedServers is the LastMutator plus the servers we shared it with
	TArray<FRemoteServerId> ForwardedServers;

	if (LineEntry.State == ERemoteHeapLineState::Exclusive)
	{
#if WITH_DEV_AUTOMATION_TESTS
		FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::TickSubsystem_ExclusiveRequest_FromExclusive);
#endif
		UE_LOGF(LogRemoteHeap, VeryVerbose, "TickSubsystem evicting line %llx (v%llu) for exclusive request from %ls, forwarded to %d children",
			LineEntry.Address,
			LineEntry.LineVersion,
			*HighestPriorityRequest.DestinationServerId.ToString(),
			ForwardedServers.Num());

		RemoteHeapExclusiveAckDelegate.ExecuteIfBound(HighestPriorityRequest.DestinationServerId,
			LineEntry.Address, LineEntry.LineVersion, ForwardedServers);
	}
	else
	{
		check(LineEntry.State == ERemoteHeapLineState::Shared);

		FRemoteHeapLineRequest* PendingWriteRequest = nullptr;

		for (int32 PendingIndex = 0; PendingIndex < PendingLineRequests.Num(); PendingIndex++)
		{
			FRemoteHeapLineRequest& PendingRequest = PendingLineRequests[PendingIndex];

			if (PendingRequest.Address == LineEntry.Address)
			{
				check(PendingRequest.RequestedAccess == ERemoteHeapLineState::Exclusive);

				PendingWriteRequest = &PendingRequest;

				// we have an in-progress request to acquire Exclusive ownership of this line
				// but we are now yielding to this requester
				//
				// we need to forward their request to all of the NeededAcks servers
				for (const FRemoteServerId& NeededAckServer : PendingRequest.NeededAcks)
				{
					if (!PendingRequest.ReceivedAcks.Contains(NeededAckServer) &&
						(NeededAckServer != HighestPriorityRequest.DestinationServerId))
					{
						ForwardedServers.Add(NeededAckServer);

						// The requestor has our version now (either we just sent it or
						// it was already current), so tell the acker the requestor
						// holds v=LineEntry.LineVersion.
						RemoteHeapRequestLineExclusiveDelegate.ExecuteIfBound(LineEntry.Address, NeededAckServer,
							HighestPriorityRequest.RequestPriority, HighestPriorityRequest.DestinationServerId, LineEntry.LineVersion);
					}
				}
			}
		}

		if (!PendingWriteRequest)
		{
#if WITH_DEV_AUTOMATION_TESTS
			FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::TickSubsystem_ExclusiveRequest_FromShared_NoPendingWrite);
#endif
			if ((LineEntry.LastMutatorServerId != HighestPriorityRequest.DestinationServerId) &&
				(LineEntry.LastMutatorServerId != LocalServerId))
			{
				// if they are not themselves the last mutator, tell them who is
				ForwardedServers.Add(LineEntry.LastMutatorServerId);

				// The requestor now holds v=LineEntry.LineVersion via our send above.
				RemoteHeapRequestLineExclusiveDelegate.ExecuteIfBound(LineEntry.Address, LineEntry.LastMutatorServerId,
					HighestPriorityRequest.RequestPriority, HighestPriorityRequest.DestinationServerId, LineEntry.LineVersion);
			}

			// tell them about everyone we shared the line with and forward their request to them
			for (const FRemoteServerId& ChildServer : LineEntry.RemoteServers)
			{
				if (ChildServer != HighestPriorityRequest.DestinationServerId)
				{
					ForwardedServers.Add(ChildServer);

					// The requestor now holds v=LineEntry.LineVersion via our send above.
					RemoteHeapRequestLineExclusiveDelegate.ExecuteIfBound(LineEntry.Address, ChildServer,
						HighestPriorityRequest.RequestPriority, HighestPriorityRequest.DestinationServerId, LineEntry.LineVersion);
				}
			}
		}

		// Send ack with forwarded servers list
		RemoteHeapExclusiveAckDelegate.ExecuteIfBound(HighestPriorityRequest.DestinationServerId,
			LineEntry.Address, LineEntry.LineVersion, ForwardedServers);

		UE_LOGF(LogRemoteHeap, VeryVerbose, "TickSubsystem evicting line %llx (v%llu) for exclusive request from %ls, forwarded to %d children",
			LineEntry.Address,
			LineEntry.LineVersion,
			*HighestPriorityRequest.DestinationServerId.ToString(),
			ForwardedServers.Num());

		if (PendingWriteRequest)
		{
#if WITH_DEV_AUTOMATION_TESTS
			FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::TickSubsystem_ExclusiveRequest_FromShared_PendingWrite);
#endif
			// if we have a pending write request, clear our NeededAcks, replace it with
			// this requestor, and forward the request to them
			PendingWriteRequest->NeededAcks.Reset();

			PendingWriteRequest->NeededAcks.Add(HighestPriorityRequest.DestinationServerId);

			// We currently hold v=LineEntry.LineVersion but are about to lose the
			// line to the winner, who will bump to V+1 before our forwarded request
			// lands. V < V+1 guarantees the winner will refresh us.
			RemoteHeapRequestLineExclusiveDelegate.ExecuteIfBound(LineEntry.Address, HighestPriorityRequest.DestinationServerId,
				PendingWriteRequest->RequestPriority, LocalServerId, LineEntry.LineVersion);
		}
	}

	// Transition to Remote
	LineEntry.State = ERemoteHeapLineState::Remote;
	LineEntry.LineVersion = 0;
	LineEntry.LastMutatorServerId = HighestPriorityRequest.DestinationServerId;
	LineEntry.RemoteServers.Reset();

	// Forward remaining requests to the winner:

	// first remove the highest pri from the individual requests
	LineRequests.IndividualRequests.RemoveAt(0);

	// Preserve each loser's original HasDataAtVersion. The winner will have
	// bumped to V+1 by the time it serves these requests, which is strictly
	// greater than any loser's claim (<= V), so stale copies always refresh.
	ForwardIndividualRequests(HighestPriorityRequest.DestinationServerId, LineRequests.IndividualRequests);

	return ELineRequestAction::Consumed;
}

FRemoteHeap::ELineRequestAction FRemoteHeap::ProcessSharedLineRequest(
	FRemoteHeapOutgoingLineRequests& LineRequests,
	SRemoteHeapLineEntry& LineEntry,
	const FRemoteHeapOutgoingLineRequest& HighestPriorityRequest)
{
	//
	// they are looking for shared access - we can share it unless
	// we have a higher priority Write request
	//
	bool bLineLocked = false;

	for (int32 RequestIndex = 0; RequestIndex < GetRequestCount(); RequestIndex++)
	{
		FRemoteHeapRequest* ExistingRequest = GetRequestByIndex(RequestIndex);

		if (IsHigherPriority(ExistingRequest->Priority, HighestPriorityRequest.RequestPriority))
		{
			const ERemoteHeapLineState* LocalRequestedAccess = ExistingRequest->RequestedLines.Find(LineEntry.Address);
			if (LocalRequestedAccess && *LocalRequestedAccess == ERemoteHeapLineState::Exclusive)
			{
				bLineLocked = true;

				UE_LOGF(LogRemoteHeap, VeryVerbose, "TickSubsystem line %llx locked: remote read request %ls is lower priority than local write work %ls",
					HighestPriorityRequest.Address,
					*HighestPriorityRequest.RequestPriority.ToString(),
					*ExistingRequest->Priority.ToString());
				break;
			}
		}
	}

	if (bLineLocked)
	{
#if WITH_DEV_AUTOMATION_TESTS
		FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::TickSubsystem_SharedRequest_LineLocked);
#endif
		return ELineRequestAction::Advance;
	}

	UE_LOGF(LogRemoteHeap, VeryVerbose, "TickSubsystem sending copy of line %llx to %ls %ls",
		HighestPriorityRequest.Address,
		*HighestPriorityRequest.DestinationServerId.ToString(),
		*HighestPriorityRequest.RequestPriority.ToString());

#if WITH_DEV_AUTOMATION_TESTS
	FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::TickSubsystem_SharedRequest_Served);
#endif

	RemoteHeapSendLineDelegate.ExecuteIfBound(LineEntry.Address,
		HighestPriorityRequest.DestinationServerId, LineEntry.Data, LineEntry.LastMutatorServerId,
		LineEntry.LineVersion, LineEntry.AllocationBase, LineEntry.AllocationSize);

	// Track the new child. If we have a pending exclusive upgrade,
	// add to NeededAcks (which is the authoritative set during acquisition)
	// and immediately tell them to evict. Otherwise add to RemoteServers.
	for (FRemoteHeapLineRequest& PendingRequest : PendingLineRequests)
	{
		if ((PendingRequest.Address == LineEntry.Address) && (PendingRequest.RequestedAccess == ERemoteHeapLineState::Exclusive))
		{
#if WITH_DEV_AUTOMATION_TESTS
			FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::TickSubsystem_SharedRequest_HasPendingExclusiveUpgrade);
#endif
			PendingRequest.NeededAcks.Add(HighestPriorityRequest.DestinationServerId);

			// The new reader just received v=LineEntry.LineVersion via the send above.
			RemoteHeapRequestLineExclusiveDelegate.ExecuteIfBound(LineEntry.Address,
				HighestPriorityRequest.DestinationServerId,
				PendingRequest.RequestPriority, LocalServerId, LineEntry.LineVersion);
			break;
		}
	}

	LineEntry.RemoteServers.Add(HighestPriorityRequest.DestinationServerId);

	// If we were Exclusive, downgrade to Shared
	if (LineEntry.State == ERemoteHeapLineState::Exclusive)
	{
		LineEntry.State = ERemoteHeapLineState::Shared;
	}

	// satisfied this individual request; loop back if more remain
	LineRequests.IndividualRequests.RemoveAt(0, EAllowShrinking::No);
	return LineRequests.IndividualRequests.Num() > 0 ? ELineRequestAction::Retry : ELineRequestAction::Consumed;
}

void FRemoteHeap::TickSubsystem()
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	//
	// go through the pending outgoing line requests and see if we can satisfy any of them
	//
	for (int32 Index = 0; Index < OutgoingLineRequests.Num(); )
	{
		FRemoteHeapOutgoingLineRequests& LineRequests = OutgoingLineRequests[Index];

		UE_LOGF(LogRemoteHeap, VeryVerbose, "TickSubsystem processing (%d) requests for line %llx",
			LineRequests.IndividualRequests.Num(),
			LineRequests.Address);

		SRemoteHeapLineEntry* LineEntry = FindHeapLine(LineRequests.Address);

		if (!LineEntry)
		{
			//
			// we have no record of the line locally - we should be the allocating server
			// (other servers would have this line as Remote, not missing, and have to ask us)
			//
			FRemoteServerId AllocatingServer = RemoteHeapGetOwnerServerId(LineRequests.Address);
			check(AllocatingServer == LocalServerId);

			// We are the allocating server and don't have this line — it must have been deallocated.
			// Notify each requesting server so they can clean up.
			// Note that we don't need to maintain the LineVersion across deallocation because
			// all of the RPCs are ordered, and we are the only server able to allocate the memory
			// at this address, and deallocation requires Exclusive access, so there is no
			// chance of an in-flight message for this memory line at this point, and the
			// next one will originate from us (the LineVersion will start back at 0)
#if WITH_DEV_AUTOMATION_TESTS
			FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::TickSubsystem_LineNotFound_AllocatingServer);
#endif
			NotifyIndividualRequestsDeallocated(LineRequests.IndividualRequests);
			OutgoingLineRequests.RemoveAt(Index, EAllowShrinking::No);
			continue;
		}

		if (LineEntry->State == ERemoteHeapLineState::Remote)
		{
			//
			// We have a record of the line but don't have the contents locally - forward
			// all requests to the LastMutator or the AllocatingServer
			//
#if WITH_DEV_AUTOMATION_TESTS
			FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::TickSubsystem_LineRemote_Forward);
#endif
			ForwardIndividualRequests(LineEntry->LastMutatorServerId, LineRequests.IndividualRequests);
			OutgoingLineRequests.RemoveAt(Index, EAllowShrinking::No);
			continue;
		}

		//
		// We have the line (Exclusive or Shared) - IndividualRequests is sorted by priority so let's
		// consider the highest priority
		//
		// HighestPriorityRequest is taken by value here because the process functions may modify
		// LineRequests.IndividualRequests (e.g. RemoveAt(0)) before they finish using it
		//
		FRemoteHeapOutgoingLineRequest HighestPriorityRequest = LineRequests.IndividualRequests[0];

		ELineRequestAction Action;
		if (HighestPriorityRequest.RequestedAccess == ERemoteHeapLineState::Exclusive)
		{
			Action = ProcessExclusiveLineRequest(LineRequests, *LineEntry, HighestPriorityRequest);
		}
		else
		{
			Action = ProcessSharedLineRequest(LineRequests, *LineEntry, HighestPriorityRequest);
		}

		switch (Action)
		{
			case ELineRequestAction::Consumed:
				OutgoingLineRequests.RemoveAt(Index, EAllowShrinking::No);
				break; // Index now points at the next entry

			case ELineRequestAction::Advance:
				Index++;
				break;

			case ELineRequestAction::Retry:
				break; // same Index, next IndividualRequest is now at [0]
		}
	}
#endif
}

void FRemoteHeap::TickRequest()
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	ActiveRequest->LocalMutatedLines.Reset();
	ActiveRequest->LocalSpeculativeMutatedLines.Reset();
	ActiveRequest->bHasSpeculativeWrites = false;
	ActiveRequest->InvalidateLineLookupCache();

	// go through the list of RequestedLines and see if we need to send off requests for them
	for (const auto& RequestedLinePair : ActiveRequest->RequestedLines)
	{
		uint64 Address = RequestedLinePair.Key;
		ERemoteHeapLineState RequestedAccess = RequestedLinePair.Value;
		check((RequestedAccess == ERemoteHeapLineState::Exclusive) || (RequestedAccess == ERemoteHeapLineState::Shared));

		const SRemoteHeapLineEntry* HeapLineEntry = FindHeapLine(Address);

		if (HeapLineEntry)
		{
			//
			// we have a record of the line locally, check to see if the request
			// is already satisfied by what we have
			//
			bool bSatisfied = false;

			if (RequestedAccess == ERemoteHeapLineState::Exclusive)
			{
				bSatisfied = (HeapLineEntry->State == ERemoteHeapLineState::Exclusive);
			}
			else
			{
				bSatisfied = (HeapLineEntry->State == ERemoteHeapLineState::Exclusive) || (HeapLineEntry->State == ERemoteHeapLineState::Shared);
			}

			if (bSatisfied)
			{
#if WITH_DEV_AUTOMATION_TESTS
				FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::TickRequest_AlreadySatisfied);
#endif
				UE_LOGF(LogRemoteHeap, VeryVerbose, "TickRequest: line %llx already satisfied", Address);
				continue;
			}
		}

		//
		// Request is not satisfied - determine the server to request it from
		//
		FRemoteServerId ExpectedOwnerServerId;

		if (HeapLineEntry)
		{
			// if we have a record of the line, then we might have a more accurate server to ask
			// (the last server that we think mutated it)
			ExpectedOwnerServerId = HeapLineEntry->LastMutatorServerId;
		}
		else
		{
			// we have no record of the line, the originating allocating server will
			// always have some record of where it might be if it isn't deallocated
			ExpectedOwnerServerId = RemoteHeapGetOwnerServerId(Address);
		}


		//
		// before we consider sending out a request for the line, let's find
		// the highest priority local request for this line
		//
		FRemoteWorkPriority HighestRequestPriority = ActiveRequest->Priority;
		for (int32 RequestIndex = 0; RequestIndex < GetRequestCount(); RequestIndex++)
		{
			FRemoteHeapRequest* ExistingRequest = GetRequestByIndex(RequestIndex);
			const ERemoteHeapLineState* ExistingRequestedAccess = ExistingRequest->RequestedLines.Find(Address);
			if (ExistingRequestedAccess && (*ExistingRequestedAccess == ERemoteHeapLineState::Exclusive) && (RequestedAccess == ERemoteHeapLineState::Exclusive))
			{
				if (IsHigherPriority(ExistingRequest->Priority, HighestRequestPriority))
				{
					HighestRequestPriority = ExistingRequest->Priority;
				}
			}
		}

		if (RequestedAccess == ERemoteHeapLineState::Exclusive)
		{
			// 0 == "no data"; otherwise the version we currently hold.
			const uint64 HasDataAtVersion =
				(HeapLineEntry && HeapLineEntry->State != ERemoteHeapLineState::Remote)
					? HeapLineEntry->LineVersion
					: 0;

			//
			// see if we have an existing (pending) line request for Exclusive
			//
			FRemoteHeapLineRequest* WriteRequest = nullptr;
			for (FRemoteHeapLineRequest& ExistingRequest : PendingLineRequests)
			{
				if ((ExistingRequest.Address == Address) && (ExistingRequest.RequestedAccess == ERemoteHeapLineState::Exclusive))
				{
					WriteRequest = &ExistingRequest;
					break;
				}
			}

			if (WriteRequest)
			{
				if (IsHigherPriority(HighestRequestPriority, WriteRequest->RequestPriority))
				{
					//
					// we have a new request for this line at a higher priority - we need to
					// re-issue requests to all servers that we expect to hear from so
					// they can reconsider our request
					//
#if WITH_DEV_AUTOMATION_TESTS
					FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::TickRequest_BoostExclusiveRequest);
#endif
					UE_LOGF(LogRemoteHeap, VeryVerbose, "TickRequest: boosting exclusive request for %llx to %ls",
						Address, *HighestRequestPriority.ToString());

					WriteRequest->RequestPriority = HighestRequestPriority;

					// Re-send at higher priority to all servers we're still waiting on
					for (const FRemoteServerId& NeededServer : WriteRequest->NeededAcks)
					{
						if (!WriteRequest->ReceivedAcks.Contains(NeededServer))
						{
							RemoteHeapRequestLineExclusiveDelegate.Execute(Address, NeededServer,
								WriteRequest->RequestPriority, LocalServerId, HasDataAtVersion);
						}
					}
				}
			}
			else
			{
				//
				// we don't have an existing Write request, so we need to send it out
				//
#if WITH_DEV_AUTOMATION_TESTS
				FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::TickRequest_NewExclusiveRequest);
#endif

				//
				// we first check if there is an existing Read request - if it
				// is lower priority , we can discard it
				//
				for (int32 PendingIndex = 0; PendingIndex < PendingLineRequests.Num(); PendingIndex++)
				{
					FRemoteHeapLineRequest& PendingRequest = PendingLineRequests[PendingIndex];

					if ((PendingRequest.Address == Address) && (PendingRequest.RequestedAccess == ERemoteHeapLineState::Shared))
					{
						if (!IsHigherPriority(PendingRequest.RequestPriority, HighestRequestPriority))
						{
							PendingLineRequests.RemoveAtSwap(PendingIndex, EAllowShrinking::No);
						}
						break;
					}
				}

				UE_LOGF(LogRemoteHeap, VeryVerbose, "TickRequest: requesting exclusive for %llx from %ls at %ls",
					Address, *ExpectedOwnerServerId.ToString(), *HighestRequestPriority.ToString());

				WriteRequest = &PendingLineRequests.Emplace_GetRef();
				WriteRequest->Address = Address;
				WriteRequest->RequestPriority = HighestRequestPriority;
				WriteRequest->RequestedAccess = ERemoteHeapLineState::Exclusive;

				//
				// seed the NeededAcks list with the list of known servers we need to
				// receive Acks from before we can consider the line Exclusive to us.
				// each Ack that we receive may add more NeededAcks
				//
				if (ExpectedOwnerServerId != LocalServerId)
				{
					WriteRequest->NeededAcks.Add(ExpectedOwnerServerId);
					RemoteHeapRequestLineExclusiveDelegate.Execute(Address, ExpectedOwnerServerId,
						WriteRequest->RequestPriority, LocalServerId, HasDataAtVersion);
				}

				if (HeapLineEntry)
				{
					if (HeapLineEntry->RemoteServers.Num() > 0)
					{
						// if we have RemoteServers that should mean that the
						// line is currently Shared and we already have the data ourselves
						check (HeapLineEntry->State == ERemoteHeapLineState::Shared);
					}

					for (FRemoteServerId ChildServer : HeapLineEntry->RemoteServers)
					{
						WriteRequest->NeededAcks.Add(ChildServer);
						RemoteHeapRequestLineExclusiveDelegate.Execute(Address, ChildServer,
							WriteRequest->RequestPriority, LocalServerId, HasDataAtVersion);
					}
				}
			}
		}
		else
		{
			//
			// Read-only access
			//

			// Find existing Read pending request
			FRemoteHeapLineRequest* ReadRequest = nullptr;
			for (FRemoteHeapLineRequest& ExistingRequest : PendingLineRequests)
			{
				if ((ExistingRequest.Address == Address) && (ExistingRequest.RequestedAccess == ERemoteHeapLineState::Shared))
				{
					ReadRequest = &ExistingRequest;
					break;
				}
			}

			if (ReadRequest)
			{
				//
				// we haven an existing request - do we need to bump the priority?
				//
				if (IsHigherPriority(HighestRequestPriority, ReadRequest->RequestPriority))
				{
#if WITH_DEV_AUTOMATION_TESTS
					FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::TickRequest_BoostReadRequest);
#endif
					UE_LOGF(LogRemoteHeap, VeryVerbose, "TickRequest: boosting read request for %llx to %ls",
						Address, *HighestRequestPriority.ToString());

					ReadRequest->RequestPriority = HighestRequestPriority;
					RemoteHeapRequestLineReadDelegate.Execute(Address, ExpectedOwnerServerId,
						ReadRequest->RequestPriority, LocalServerId);
				}
			}
			else
			{
				//
				// we don't have an existing read request, but we should only create one
				// if there isn't already a higher priority write request
				//
				bool bHigherPriorityWriteRequestExists = false;
				for (const FRemoteHeapLineRequest& ExistingRequest : PendingLineRequests)
				{
					if ((ExistingRequest.Address == Address) && (ExistingRequest.RequestedAccess == ERemoteHeapLineState::Exclusive))
					{
						bHigherPriorityWriteRequestExists = IsHigherPriority(ExistingRequest.RequestPriority, HighestRequestPriority);
						break;
					}
				}

				if (bHigherPriorityWriteRequestExists)
				{
#if WITH_DEV_AUTOMATION_TESTS
					FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::TickRequest_ReadSkipped_HigherPriorityWrite);
#endif
				}
				else
				{
#if WITH_DEV_AUTOMATION_TESTS
					FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::TickRequest_NewReadRequest);
#endif
					UE_LOGF(LogRemoteHeap, VeryVerbose, "TickRequest: requesting read for %llx from %ls at %ls",
						Address, *ExpectedOwnerServerId.ToString(), *HighestRequestPriority.ToString());

					ReadRequest = &PendingLineRequests.Emplace_GetRef();
					ReadRequest->Address = Address;
					ReadRequest->RequestPriority = HighestRequestPriority;
					ReadRequest->RequestedAccess = ERemoteHeapLineState::Shared;

					RemoteHeapRequestLineReadDelegate.Execute(Address, ExpectedOwnerServerId,
						ReadRequest->RequestPriority, LocalServerId);
				}
			}
		}
	}
#endif
}

void FRemoteHeap::TickRequestPreCommit()
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	if (ActiveRequest && ActiveRequest->bHasSpeculativeWrites)
	{
		UE_LOGF(LogRemoteHeap, VeryVerbose,
			"TickRequestPreCommit: aborting due to speculative writes in request %ls",
			*ActiveRequest->RequestId.ToString());
		RemoteExecutor::AbortTransactionRequiresDependencies(
			TEXT("remote heap speculative writes"));
	}
#endif
}

void FRemoteHeap::TickAbortedRequest()
{
}

bool FRemoteHeap::AreDependenciesSatisfied() const
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	for (const auto& RequestedLinePair : ActiveRequest->RequestedLines)
	{
		uint64 Address = RequestedLinePair.Key;
		ERemoteHeapLineState NeededState = RequestedLinePair.Value;

		const SRemoteHeapLineEntry* HeapLine = FindHeapLine(Address);

		// Exclusive satisfies both Exclusive and Shared needs.
		// Shared satisfies only Shared needs.
		bool bFound = HeapLine &&
			((HeapLine->State == ERemoteHeapLineState::Exclusive) ||
			 (HeapLine->State == ERemoteHeapLineState::Shared && NeededState == ERemoteHeapLineState::Shared));

		if (!bFound)
		{
			UE_LOGF(LogRemoteHeap, VeryVerbose, "AreDependenciesSatisfied: dependency not satisfied for Address %llx, needed %ls got %ls",
				Address, LexToString(NeededState), HeapLine ? LexToString(HeapLine->State) : TEXT("not found"));

			return false;
		}
	}
#endif

	return true;
}

void FRemoteHeap::EndRequest(bool bTransactionCommitted)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	if (bTransactionCommitted)
	{
		// commit the mutated lines into the line cache
		for (TPair<uint64, SRemoteHeapLineData>& MutatedLinePair : ActiveRequest->LocalMutatedLines)
		{
			if (SRemoteHeapLineEntry* HeapLine = FindHeapLine(MutatedLinePair.Key))
			{
				FMemory::Memcpy(HeapLine->Data, MutatedLinePair.Value.Data, RemoteHeapLineSize);
			}
		}

		ActiveRequest->LocalMutatedLines.Reset();
		ActiveRequest->LocalSpeculativeMutatedLines.Reset();
		ActiveRequest->bHasSpeculativeWrites = false;
		ActiveRequest->InvalidateLineLookupCache();
	}
#endif
}

void FRemoteHeap::BeginMultiServerCommit(TArray<FRemoteServerId>& OutMultiServerCommitRemoteServers)
{
}

void FRemoteHeap::ExecuteMultiServerCommit()
{
}

void FRemoteHeap::AbortMultiServerCommit()
{
}

void FRemoteHeap::CommitMultiServerCommit()
{
}

void FRemoteHeap::OnLineReceived(uint64 Address, TConstArrayView<uint8> Data,
	FRemoteServerId InLastMutatorServerId, uint64 LineVersion,
	FRemoteServerId SenderServerId, uint64 AllocationBase, uint64 AllocationSize)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	UE_LOGF(LogRemoteHeap, VeryVerbose, "OnLineReceived: %llx (v%llu) from LastMutator %ls", Address, LineVersion, *InLastMutatorServerId.ToString());

	SRemoteHeapLineEntry* LineEntry = FindHeapLine(Address);

	if (LineEntry != nullptr)
	{
		UE_LOGF(LogRemoteHeap, VeryVerbose, "OnLineReceived: %llx : found existing line entry", Address);
	}
	else
	{
		LineEntry = AddHeapLine(Address);
		LineEntry->State = ERemoteHeapLineState::Shared;
		LineEntry->Address = Address;
		UE_LOGF(LogRemoteHeap, VeryVerbose, "OnLineReceived: %llx : created new line entry", Address);
	}

	ensure(Data.Num() == RemoteHeapLineSize);
	FMemory::Memcpy(LineEntry->Data, Data.GetData(), RemoteHeapLineSize);
	LineEntry->LastMutatorServerId = InLastMutatorServerId;
	LineEntry->LineVersion = LineVersion;
	LineEntry->AllocationBase = AllocationBase;
	LineEntry->AllocationSize = AllocationSize;

	//
	// check our pending requests
	//

	// the line is at least Shared in both the read-satisfied and write-waiting cases
	LineEntry->State = ERemoteHeapLineState::Shared;

	// If a pending read request exists for this line it is now satisfied — remove it
	for (int32 PendingIndex = 0; PendingIndex < PendingLineRequests.Num(); PendingIndex++)
	{
		if (PendingLineRequests[PendingIndex].Address == Address &&
			PendingLineRequests[PendingIndex].RequestedAccess == ERemoteHeapLineState::Shared)
		{
#if WITH_DEV_AUTOMATION_TESTS
			FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::OnLineReceived_SharedRequestSatisfied);
#endif
			PendingLineRequests.RemoveAtSwap(PendingIndex, EAllowShrinking::No);
			break;
		}
	}

	// If a pending write request exists for this line, update its ack tracking
	for (FRemoteHeapLineRequest& PendingRequest : PendingLineRequests)
	{
		if ((PendingRequest.Address != Address) || (PendingRequest.RequestedAccess != ERemoteHeapLineState::Exclusive))
			continue;

		// If this line version is newer, reset ack tracking
		if (LineVersion > PendingRequest.AckVersion)
		{
			PendingRequest.NeededAcks.Reset();
			PendingRequest.ReceivedAcks.Reset();
			PendingRequest.AckVersion = LineVersion;
		}

		// The server that sent us this data must also ack (confirming it evicted its copy)
		// before we can claim exclusive ownership
		PendingRequest.NeededAcks.Add(SenderServerId);

		// I don't believe it's possible to reach this point and have all acks already
		// satisfied, because the Ack from the server sending the line always comes after
		// the sending of the line, so we definitely don't have an ack from this server yet
		check(!PendingRequest.AreAcksSatisfied());

#if WITH_DEV_AUTOMATION_TESTS
		FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::OnLineReceived_ExclusiveRequest_WaitingForAcks);
#endif
		break; // at most one Exclusive request per address
	}
#endif
}

static void AddOutgoingLineRequest(TArray<FRemoteHeapOutgoingLineRequests>& OutgoingLineRequests,
	uint64 Address, FRemoteWorkPriority Priority, FRemoteServerId Destination,
	ERemoteHeapLineState RequestedAccess, uint64 HasDataAtVersion)
{
	FRemoteHeapOutgoingLineRequests* LineRequests = nullptr;

	for (FRemoteHeapOutgoingLineRequests& ExistingLineRequests : OutgoingLineRequests)
	{
		if (ExistingLineRequests.Address == Address)
		{
			LineRequests = &ExistingLineRequests;
		}
	}

	if (!LineRequests)
	{
		LineRequests = &OutgoingLineRequests.Emplace_GetRef();
		LineRequests->Address = Address;
	}

	FRemoteHeapOutgoingLineRequest* LineRequest = nullptr;

	for (FRemoteHeapOutgoingLineRequest& ExistingLineRequest : LineRequests->IndividualRequests)
	{
		if (ExistingLineRequest.DestinationServerId == Destination)
		{
			LineRequest = &ExistingLineRequest;

			// Only upgrade priority, access, and HasDataAtVersion — never downgrade.
			// For HasDataAtVersion the conservative direction is toward "less data"
			// (lower version or 0), so take the min of the two claims.
			if (IsHigherPriority(Priority, LineRequest->RequestPriority))
			{
				LineRequest->RequestPriority = Priority;
			}
			if (RequestedAccess == ERemoteHeapLineState::Exclusive)
			{
				LineRequest->RequestedAccess = ERemoteHeapLineState::Exclusive;
			}
			LineRequest->HasDataAtVersion = FMath::Min(LineRequest->HasDataAtVersion, HasDataAtVersion);
			break;
		}
	}

	if (LineRequest == nullptr)
	{
		LineRequest = &LineRequests->IndividualRequests.Emplace_GetRef();
		LineRequest->Address = Address;
		LineRequest->DestinationServerId = Destination;
		LineRequest->RequestPriority = Priority;
		LineRequest->RequestedAccess = RequestedAccess;
		LineRequest->HasDataAtVersion = HasDataAtVersion;
	}

	// re-sort the list by priority (either this is a new request,
	// or we may have updated the priority of an existing request)
	// Sort exclusive requests before read requests at the same priority
	LineRequests->IndividualRequests.Sort([](const FRemoteHeapOutgoingLineRequest& Lhs, const FRemoteHeapOutgoingLineRequest& Rhs) -> bool
		{
			if (IsHigherPriority(Lhs.RequestPriority, Rhs.RequestPriority))
				return true;
			if (IsHigherPriority(Rhs.RequestPriority, Lhs.RequestPriority))
				return false;

			// Same priority, sort exclusive requests first
			return (Lhs.RequestedAccess == ERemoteHeapLineState::Exclusive);
		});
}

void FRemoteHeap::OnReadLineRequested(uint64 Address, FRemoteWorkPriority Priority, FRemoteServerId Destination)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	UE_LOGF(LogRemoteHeap, Verbose, "OnReadLineRequested: %llx %ls %ls", Address, *Priority.ToString(), *Destination.ToString());

	// Read requests carry HasDataAtVersion=0: readers only ask when they don't
	// already have the line, and ProcessSharedLineRequest sends data unconditionally.
	AddOutgoingLineRequest(OutgoingLineRequests, Address, Priority, Destination, ERemoteHeapLineState::Shared, 0);
#endif
}

void FRemoteHeap::OnExclusiveRequested(uint64 Address, FRemoteWorkPriority Priority, FRemoteServerId Destination, uint64 HasDataAtVersion)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	UE_LOGF(LogRemoteHeap, Verbose, "OnExclusiveRequested: %llx %ls %ls HasDataAtVersion=%llu", Address, *Priority.ToString(), *Destination.ToString(), HasDataAtVersion);

	AddOutgoingLineRequest(OutgoingLineRequests, Address, Priority, Destination, ERemoteHeapLineState::Exclusive, HasDataAtVersion);
#endif
}

void FRemoteHeap::OnExclusiveAck(uint64 Address, uint64 LineVersion,
	FRemoteServerId AckingServer,
	const TArray<FRemoteServerId>& ForwardedServers)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	{
		TArray<FString> ForwardedStrings;
		ForwardedStrings.Reserve(ForwardedServers.Num());
		for (const FRemoteServerId& Server : ForwardedServers)
		{
			ForwardedStrings.Add(Server.ToString());
		}
		UE_LOGF(LogRemoteHeap, VeryVerbose, "OnExclusiveAck: %llx from %ls, forwarded %d servers [%ls]",
			Address, *AckingServer.ToString(), ForwardedServers.Num(), *FString::Join(ForwardedStrings, TEXT(", ")));
	}

	const SRemoteHeapLineEntry* HeapLineEntry = FindHeapLine(Address);

	// Find the pending exclusive request for this address
	FRemoteHeapLineRequest* MatchingRequest = nullptr;
	int32 MatchingIndex = -1;

	for (int32 PendingIndex = 0; PendingIndex < PendingLineRequests.Num(); PendingIndex++)
	{
		FRemoteHeapLineRequest& PendingRequest = PendingLineRequests[PendingIndex];
		if ((PendingRequest.Address == Address) && (PendingRequest.RequestedAccess == ERemoteHeapLineState::Exclusive))
		{
			MatchingRequest = &PendingRequest;
			MatchingIndex = PendingIndex;
			break;
		}
	}

	if (MatchingIndex == -1)
	{
		// this server has yielded the line to us and we expect more acks
		// from the list of ForwardedServers, but we are no longer requesting
		// write access to the line, so we need to forward this ack on to
		// either the last mutator or the allocating server
#if WITH_DEV_AUTOMATION_TESTS
		FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::OnExclusiveAck_Abandoned);
#endif

		FRemoteServerId ForwardServerId = HeapLineEntry ? HeapLineEntry->LastMutatorServerId : RemoteHeapGetOwnerServerId(Address);

		if (LocalServerId != ForwardServerId)
		{
			TArray<FRemoteServerId> CombinedForwarded = ForwardedServers;
			CombinedForwarded.Add(AckingServer);

			RemoteHeapExclusiveAckDelegate.ExecuteIfBound(ForwardServerId, Address, LineVersion, CombinedForwarded);

			UE_LOGF(LogRemoteHeap, VeryVerbose, "OnExclusiveAck: forwarding abandoned ack for %llx (v%llu) to %ls",
				Address, LineVersion, *ForwardServerId.ToString());
		}
	}
	else
	{
		if (LineVersion > MatchingRequest->AckVersion)
		{
			// Newer version: reset tracking and start fresh
#if WITH_DEV_AUTOMATION_TESTS
			FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::OnExclusiveAck_NewerVersion);
#endif
			UE_LOGF(LogRemoteHeap, VeryVerbose, "OnExclusiveAck: %llx newer version reset (v%llu -> v%llu) from %ls",
				Address, MatchingRequest->AckVersion, LineVersion, *AckingServer.ToString());

			MatchingRequest->NeededAcks.Reset();
			MatchingRequest->ReceivedAcks.Reset();
			MatchingRequest->AckVersion = LineVersion;
			MatchingRequest->NeededAcks = TSet<FRemoteServerId>(ForwardedServers);
			MatchingRequest->ReceivedAcks.Add(AckingServer);
		}
		else if (LineVersion == MatchingRequest->AckVersion)
		{
			// Same version: accumulate
			MatchingRequest->ReceivedAcks.Add(AckingServer);
			for (const FRemoteServerId& ForwardedServer : ForwardedServers)
			{
				MatchingRequest->NeededAcks.Add(ForwardedServer);
			}
		}
		else
		{
			// it is believed to be impossible to validly get a 'stale' ack because if
			// a server sends an ack, then it understands it has yielded the line to
			// an exclusive requester, so in order for anyone to full acquire that
			// line, all acks need to resolve. Only after all acks resolve can the
			// version be bumped, so it should not be possible to see an old ack version
			check(false); 

			UE_LOGF(LogRemoteHeap, VeryVerbose, "OnExclusiveAck: ignoring stale ack for %llx (v%llu < v%llu)",
				Address, LineVersion, MatchingRequest->AckVersion);
		}

		{
			TArray<FString> NeededStrings;
			for (const FRemoteServerId& Server : MatchingRequest->NeededAcks)
			{
				NeededStrings.Add(Server.ToString());
			}
			TArray<FString> ReceivedStrings;
			for (const FRemoteServerId& Server : MatchingRequest->ReceivedAcks)
			{
				ReceivedStrings.Add(Server.ToString());
			}

			UE_LOGF(LogRemoteHeap, VeryVerbose, "OnExclusiveAck: %llx NeededAcks=[%ls] ReceivedAcks=[%ls]",
				Address, *FString::Join(NeededStrings, TEXT(", ")), *FString::Join(ReceivedStrings, TEXT(", ")));
		}

		// Check if all acks collected and we have the data
		if (MatchingRequest->AreAcksSatisfied())
		{
			SRemoteHeapLineEntry* LineEntry = FindHeapLine(Address);

			// all acks are satisfied - the line data arrives before the ack from any particular
			// server, so we should already have the data
			check(LineEntry && LineEntry->LineVersion > 0);

			// Promote to Exclusive
#if WITH_DEV_AUTOMATION_TESTS
			FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::OnExclusiveAck_SameVersion_Promoted);
#endif
			LineEntry->State = ERemoteHeapLineState::Exclusive;
			LineEntry->LineVersion++;
			LineEntry->LastMutatorServerId = LocalServerId;
			LineEntry->RemoteServers.Reset();

			PendingLineRequests.RemoveAtSwap(MatchingIndex, EAllowShrinking::No);

			UE_LOGF(LogRemoteHeap, VeryVerbose, "OnExclusiveAck: line %llx promoted to Exclusive", Address);
		}
	}
#endif
}

void FRemoteHeap::OnLineDeallocated(uint64 Address)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	UE_LOGF(LogRemoteHeap, Verbose, "OnLineDeallocated: %llx", Address);
#if WITH_DEV_AUTOMATION_TESTS
	FRemoteHeapCoverage::RecordFlow(ERemoteHeapCoverageFlow::OnLineDeallocated);
#endif

	// Remove from HeapLines
	RemoveHeapLine(Address);

	// Remove all pending requests for this address (both Read and Write)
	for (int32 PendingIndex = 0; PendingIndex < PendingLineRequests.Num(); PendingIndex++)
	{
		int32 PendingIndexReversed = PendingLineRequests.Num() - PendingIndex - 1;
		if (PendingLineRequests[PendingIndexReversed].Address == Address)
		{
			PendingLineRequests.RemoveAtSwap(PendingIndexReversed, EAllowShrinking::No);
		}
	}

	// Remove from all active requests' RequestedLines maps so AreDependenciesSatisfied() no longer blocks
	for (int32 RequestIndex = 0; RequestIndex < GetRequestCount(); RequestIndex++)
	{
		FRemoteHeapRequest* Request = GetRequestByIndex(RequestIndex);
		Request->RequestedLines.Remove(Address);
	}
#endif
}

void FRemoteHeap::ExtractHeapRangeReadonly(uint64 StartAddress, uint64 Size, void* DstData, bool bWillWriteHint)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	uint64 LineAddressCursor = StartAddress & RemoteHeapLineMask;
	FRemoteServerId OwnerServerId = RemoteHeapGetOwnerServerId(StartAddress); 

	UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "ExtractHeapRangeReadonly StartAddress: %llx Size %llu | Owner %ls | bWillWriteHint %d", StartAddress, Size, *OwnerServerId.ToString(), bWillWriteHint);

	uint8* DstCursor = (uint8*)DstData;
	uint64 DstAddressCursor = StartAddress;
	uint64 DstSizeRemaining = Size;

	TArray<uint64, TInlineAllocator<8>> PendingUnavailable;

	while (DstSizeRemaining)
	{
		uint64 LineOffset = DstAddressCursor - LineAddressCursor;
		uint64 SizeToCopy = FMath::Min(DstSizeRemaining, RemoteHeapLineSize - LineOffset);
		check(SizeToCopy > 0);
		check(SizeToCopy <= Size);

		bool bFound = false;

		LookupLineWithCache(LineAddressCursor);

		// is this line locally mutable?
		if (SRemoteHeapLineData* MutableLine = ActiveRequest->CachedMutatedLine)
		{
			UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "ExtractHeapRangeReadonly: line %llx found in mutable section", LineAddressCursor);

			// found the data in the mutable section
			FMemory::Memcpy(DstCursor, &MutableLine->Data[(uint32)LineOffset], SizeToCopy);

			bFound = true;
		}
		else if (FRemoteHeapSpeculativeLine* SpecLine = ActiveRequest->CachedSpeculativeLine)
		{
			if (!SpecLine->TestAllBytesWritten(LineOffset, SizeToCopy))
			{
				// Reading bytes that were not written speculatively — we have no
				// valid data to return. Abort immediately so the executor can fetch
				// the line for the next run. The Exclusive request was already
				// recorded by the write path that created this speculative line.
				RemoteExecutor::AbortTransactionRequiresDependencies(
					TEXT("remote heap read of unwritten speculative byte"));
				return;
			}

			UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "ExtractHeapRangeReadonly: line %llx found in speculative section", LineAddressCursor);
			FMemory::Memcpy(DstCursor, &SpecLine->Data[(uint32)LineOffset], SizeToCopy);
			bFound = true;
		}
		else if (SRemoteHeapLineEntry* HeapLine = ActiveRequest->CachedHeapLineEntry)
		{
			// check the global cache
			if (HeapLine->State == ERemoteHeapLineState::Exclusive ||
				HeapLine->State == ERemoteHeapLineState::Shared)
			{
				UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "ExtractHeapRangeReadonly: line %llx found in readonly section", LineAddressCursor);
				FMemory::Memcpy(DstCursor, &HeapLine->Data[(uint32)LineOffset], SizeToCopy);

				bFound = true;
			}
		}

		if (!bFound)
		{
			PendingUnavailable.Add(LineAddressCursor);
		}

		LineAddressCursor += RemoteHeapLineSize;

		DstCursor += SizeToCopy;
		DstAddressCursor += SizeToCopy;
		DstSizeRemaining -= SizeToCopy;
	}

	if (PendingUnavailable.Num() > 0)
	{
		UE_AUTORTFM_OPEN
		{
			for (uint64 UnavailableLine : PendingUnavailable)
			{
				if (bWillWriteHint)
				{
					// Write subsumes Read — set Write directly
					ActiveRequest->RequestedLines.FindOrAdd(UnavailableLine) = ERemoteHeapLineState::Exclusive;
				}
				else
				{
					// if the line is already requested, don't overwrite it (it might be requested for
					// write, which we don't want to downgrade)
					ERemoteHeapLineState* Existing = ActiveRequest->RequestedLines.Find(UnavailableLine);
					if (!Existing)
					{
						ActiveRequest->RequestedLines.Add(UnavailableLine, ERemoteHeapLineState::Shared);
					}
				}
			}
		};

		if (bWillWriteHint)
		{
			RemoteExecutor::AbortTransactionRequiresDependencies(TEXT("remote heap read (with write hint)"));
		}
		else
		{
			RemoteExecutor::AbortTransactionRequiresDependencies(TEXT("remote heap read"));
		}
	}
#endif
}

void FRemoteHeap::InsertHeapRangeMutable(uint64 StartAddress, uint64 Size, const void* SrcData)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	uint64 LineAddressCursor = StartAddress & RemoteHeapLineMask;
	FRemoteServerId OwnerServerId = RemoteHeapGetOwnerServerId(StartAddress);

	UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "InsertHeapRangeMutable StartAddress: %llx Size %llu | Owner %ls", StartAddress, Size, *OwnerServerId.ToString());

	const uint8* SrcCursor = (const uint8*)SrcData;
	uint64 SrcAddressCursor = StartAddress;
	uint64 SrcSizeRemaining = Size;

	// Lines for which we need to record an Exclusive RequestedLines entry
	// (Shared promotions and Remote/missing speculative writes).
	TArray<uint64, TInlineAllocator<8>> NewlyRequestedLines;

	bool bAnySpeculative = false;

	while (SrcSizeRemaining)
	{
		uint64 LineOffset = SrcAddressCursor - LineAddressCursor;
		uint64 SizeToCopy = FMath::Min(SrcSizeRemaining, RemoteHeapLineSize - LineOffset);
		check(SizeToCopy > 0);
		check(SizeToCopy <= Size);

		LookupLineWithCache(LineAddressCursor);

		// 1) already in LocalMutatedLines?
		if (SRemoteHeapLineData* MutableHeapLine = ActiveRequest->CachedMutatedLine)
		{
			UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "InsertHeapRangeMutable: line %llx found in mutable section", LineAddressCursor);
			FMemory::Memcpy(&MutableHeapLine->Data[(uint32)LineOffset], SrcCursor, SizeToCopy);
		}
		// 2) already in LocalSpeculativeMutatedLines?
		else if (FRemoteHeapSpeculativeLine* SpecLine = ActiveRequest->CachedSpeculativeLine)
		{
			UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "InsertHeapRangeMutable: line %llx found in speculative section", LineAddressCursor);
			FMemory::Memcpy(&SpecLine->Data[(uint32)LineOffset], SrcCursor, SizeToCopy);
			SpecLine->MarkBytesWritten(LineOffset, SizeToCopy);
			bAnySpeculative = true;
		}
		else
		{
			SRemoteHeapLineEntry* HeapLine = ActiveRequest->CachedHeapLineEntry;

			if (HeapLine && HeapLine->State == ERemoteHeapLineState::Exclusive)
			{
				// 3) Exclusive — promote to LocalMutatedLines (existing behavior).
				UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "InsertHeapRangeMutable: line %llx found in readonly section, moving to mutable", LineAddressCursor);
				SRemoteHeapLineData& PromotedLine = ActiveRequest->LocalMutatedLines.Add(LineAddressCursor, *HeapLine);
				FMemory::Memcpy(&PromotedLine.Data[(uint32)LineOffset], SrcCursor, SizeToCopy);

				ActiveRequest->CachedMutatedLine = &PromotedLine;
			}
			else if (HeapLine && HeapLine->State == ERemoteHeapLineState::Shared)
			{
				// 4) Shared — promote speculatively to LocalMutatedLines.
				UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "InsertHeapRangeMutable: line %llx Shared, promoting speculatively to mutable", LineAddressCursor);
				SRemoteHeapLineData& PromotedLine = ActiveRequest->LocalMutatedLines.Add(LineAddressCursor, *HeapLine);
				FMemory::Memcpy(&PromotedLine.Data[(uint32)LineOffset], SrcCursor, SizeToCopy);
				bAnySpeculative = true;
				NewlyRequestedLines.Add(LineAddressCursor);

				ActiveRequest->CachedMutatedLine = &PromotedLine;
			}
			else
			{
				// 5) Remote, or no HeapLines entry at all — record bytes + mask in LocalSpeculativeMutatedLines.
				check(!HeapLine || HeapLine->State == ERemoteHeapLineState::Remote);
				UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "InsertHeapRangeMutable: line %llx %ls, recording speculative bytes",
					LineAddressCursor, HeapLine ? TEXT("Remote") : TEXT("no entry"));
				FRemoteHeapSpeculativeLine& NewSpecLine = ActiveRequest->LocalSpeculativeMutatedLines.Add(LineAddressCursor);
				NewSpecLine.Address = LineAddressCursor;
				NewSpecLine.Data.SetNumZeroed(RemoteHeapLineSize);
				FMemory::Memcpy(&NewSpecLine.Data[(uint32)LineOffset], SrcCursor, SizeToCopy);
				NewSpecLine.MarkBytesWritten(LineOffset, SizeToCopy);
				bAnySpeculative = true;
				NewlyRequestedLines.Add(LineAddressCursor);

				ActiveRequest->CachedSpeculativeLine = &NewSpecLine;
			}
		}

		LineAddressCursor += RemoteHeapLineSize;
		SrcCursor += SizeToCopy;
		SrcAddressCursor += SizeToCopy;
		SrcSizeRemaining -= SizeToCopy;
	}

	if (bAnySpeculative)
	{
		UE_AUTORTFM_OPEN
		{
			for (uint64 RequestedLine : NewlyRequestedLines)
			{
				ActiveRequest->RequestedLines.FindOrAdd(RequestedLine) = ERemoteHeapLineState::Exclusive;
			}
		};

		ActiveRequest->bHasSpeculativeWrites = true;
	}

	// No abort here — TickRequestPreCommit will abort at the natural commit
	// point if speculative writes occurred this run.
#endif
}

uint8 FRemoteHeap::RemoteHeapRead1(uint64 Addr, bool bWillWriteHint)
{
	uint8 Result = 0;
	ExtractHeapRangeReadonly(Addr, sizeof(Result), &Result, bWillWriteHint);

	UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "RemoteHeapRead1: %llx %02x", Addr, (uint32)Result);
	return Result;
}

void FRemoteHeap::RemoteHeapWrite1(uint64 Addr, uint8 Value)
{
	InsertHeapRangeMutable(Addr, sizeof(Value), &Value);
	UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "RemoteHeapWrite1: %llx %02x", Addr, (uint32)Value);
}

uint16 FRemoteHeap::RemoteHeapRead2(uint64 Addr, bool bWillWriteHint)
{
	uint16 Result = 0;
	ExtractHeapRangeReadonly(Addr, sizeof(Result), &Result, bWillWriteHint);

	UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "RemoteHeapRead2: %llx %04x", Addr, Result);
	return Result;
}

void FRemoteHeap::RemoteHeapWrite2(uint64 Addr, uint16 Value)
{
	InsertHeapRangeMutable(Addr, sizeof(Value), &Value);
	UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "RemoteHeapWrite2: %llx %04x", Addr, Value);
}

uint32 FRemoteHeap::RemoteHeapRead4(uint64 Addr, bool bWillWriteHint)
{
	uint32 Result = 0;
	ExtractHeapRangeReadonly(Addr, sizeof(Result), &Result, bWillWriteHint);

	UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "RemoteHeapRead4: %llx %08x", Addr, Result);
	return Result;
}

void FRemoteHeap::RemoteHeapWrite4(uint64 Addr, uint32 Value)
{
	InsertHeapRangeMutable(Addr, sizeof(Value), &Value);
	UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "RemoteHeapWrite4: %llx %08x", Addr, Value);
}

uint64 FRemoteHeap::RemoteHeapRead8(uint64 Addr, bool bWillWriteHint)
{
	uint64 Result = 0;
	ExtractHeapRangeReadonly(Addr, sizeof(Result), &Result, bWillWriteHint);

	UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "RemoteHeapRead8: %llx %016llx", Addr, Result);
	return Result;
}

void FRemoteHeap::RemoteHeapWrite8(uint64 Addr, uint64 Value)
{
	InsertHeapRangeMutable(Addr, sizeof(Value), &Value);
	UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "RemoteHeapWrite8: %llx %016llx", Addr, Value);
}

void FRemoteHeap::RemoteHeapRead(void* DestPointer, uint64 Size, uint64 SourceAddress, bool bWillWriteHint)
{
	ExtractHeapRangeReadonly(SourceAddress, Size, DestPointer, bWillWriteHint);
	UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "RemoteHeapRead: %llx (size %llu)", SourceAddress, Size);
}

void FRemoteHeap::RemoteHeapWrite(uint64 DestAddress, uint64 Size, const void* SourcePointer)
{
	InsertHeapRangeMutable(DestAddress, Size, SourcePointer);
	UE_LOGF(LogRemoteHeapDetail, VeryVerbose, "RemoteHeapWrite: %llx (size %llu)", DestAddress, Size);
}

void* FRemoteHeap::RemoteHeapAllocate(uint64 Size)
{
	void* Result = nullptr;

	UE_LOGF(LogRemoteHeap, Verbose, "RemoteHeapAllocate: (size %llu)", Size);

#if UE_WITH_REMOTE_OBJECT_HANDLE && UE_AUTORTFM
	// pad allocations to a multiple of the line size
	// so separate allocations never get shared and can
	// be migrated separately
	Size = (Size + RemoteHeapLineSize-1) & RemoteHeapLineMask;

	Result = (void*)BuddyAllocator.Allocate(Size);

	uint64 AllocationBase = (uint64)Result;
	uint64 LineAddressCursor = AllocationBase;
	uint64 LineAddressEnd = LineAddressCursor + Size;

	while(LineAddressCursor < LineAddressEnd)
	{
		SRemoteHeapLineEntry* NewHeapLine = FRemoteHeap::Instance->AddHeapLine(LineAddressCursor);
		NewHeapLine->Address = LineAddressCursor;
		NewHeapLine->State = ERemoteHeapLineState::Exclusive;
		NewHeapLine->LineVersion = 1;
		NewHeapLine->LastMutatorServerId = FRemoteHeap::Instance->LocalServerId;
		NewHeapLine->AllocationBase = AllocationBase;
		NewHeapLine->AllocationSize = Size;

		LineAddressCursor += RemoteHeapLineSize;
	}

	UE_LOGF(LogRemoteHeap, Verbose, "RemoteHeapAllocate: %llx (size %llu)", Result, Size);

#endif

	return Result;
}

void FRemoteHeap::RemoteHeapDeallocate(void* Ptr)
{
	if (Ptr == nullptr)
		return;

#if UE_WITH_REMOTE_OBJECT_HANDLE && UE_AUTORTFM
	uint64 Address = 0;
	FMemory::Memcpy(&Address, &Ptr, sizeof(uint64));

	uint64 LineAddress = Address & RemoteHeapLineMask;
	check(Address == LineAddress);

	// Validate the address falls inside the remote heap address space.
	checkf((LineAddress & 0xFF00000000000000ull) == RemoteHeapBaseAddress,
		TEXT("RemoteHeapDeallocate: address %llx is not in the remote heap address space"), LineAddress);

	FRemoteServerId OwnerServer = RemoteHeapGetOwnerServerId(Address);

	if (OwnerServer != LocalServerId)
	{
		// We are not the allocating server - forward the deallocation to the owner.
		// The allocating server is responsible for acquiring Exclusive access to all
		// lines before freeing, so we don't need to do that here. Our HeapLines
		// entries will be cleaned up via OnLineDeallocated once the allocating server
		// completes the deallocation.
		UE_AUTORTFM_ONCOMMIT(this, Address, OwnerServer)
		{
			UE_LOGF(LogRemoteHeap, Verbose, "RemoteHeapDeallocate (remote %ls): %llx", *OwnerServer.ToString(), Address);
			RemoteHeapDeallocateDelegate.ExecuteIfBound(Address, OwnerServer);
		};
		return;
	}


	// Find the first line to get the allocation metadata
	const SRemoteHeapLineEntry* FirstLine = FindHeapLine(LineAddress);
	check(FirstLine != nullptr);
	uint64 AllocBase = FirstLine->AllocationBase;
	uint64 AllocSize = FirstLine->AllocationSize;

	check(AllocBase != 0 && AllocSize != 0);
	check(Address == AllocBase);

	// We are the allocating server - require Exclusive access on ALL lines before
	// freeing to ensure all caches are evicted across all servers, otherwise we risk
	// stale data if the same address range is allocated again later
	bool bAllExclusive = true;

	for (uint64 LineCursor = AllocBase; LineCursor < AllocBase + AllocSize; LineCursor += RemoteHeapLineSize)
	{
		const SRemoteHeapLineEntry* HeapLine = FindHeapLine(LineCursor);
		if (!HeapLine || HeapLine->State != ERemoteHeapLineState::Exclusive)
		{
			bAllExclusive = false;
			break;
		}
	}

	if (!bAllExclusive)
	{
		// Request Write access for ALL lines in the allocation, not just the ones
		// currently non-Exclusive, because Exclusive lines could be evicted before retry
		UE_AUTORTFM_OPEN
		{
			for (uint64 LineCursor = AllocBase; LineCursor < AllocBase + AllocSize; LineCursor += RemoteHeapLineSize)
			{
				ActiveRequest->RequestedLines.FindOrAdd(LineCursor) = ERemoteHeapLineState::Exclusive;
			}
		};
		RemoteExecutor::AbortTransactionRequiresDependencies(TEXT("remote heap deallocate requires exclusive"));
		return;
	}

	UE_LOGF(LogRemoteHeap, Verbose, "RemoteHeapDeallocate (local): %llx size %llx", AllocBase, AllocSize);

	BuddyAllocator.Free(AllocBase, AllocSize);

	// Remove HeapLines entries for all lines in this allocation
	for (uint64 LineCursor = AllocBase; LineCursor < AllocBase + AllocSize; LineCursor += RemoteHeapLineSize)
	{
		RemoveHeapLine(LineCursor);
	}

#endif
}

void RemoteHeapOnLineReceived(uint64 Address, TConstArrayView<uint8> Data,
	FRemoteServerId LastMutatorServerId, uint64 LineVersion,
	FRemoteServerId SenderServerId,
	uint64 AllocationBase, uint64 AllocationSize)
{
	FRemoteHeap::Instance->OnLineReceived(Address, Data, LastMutatorServerId, LineVersion, SenderServerId, AllocationBase, AllocationSize);
}

void RemoteHeapOnLineRequested(uint64 Address, FRemoteWorkPriority Priority, FRemoteServerId Destination)
{
	FRemoteHeap::Instance->OnReadLineRequested(Address, Priority, Destination);
}

void RemoteHeapOnExclusiveRequested(uint64 Address, FRemoteWorkPriority Priority,
	FRemoteServerId Destination, uint64 HasDataAtVersion)
{
	FRemoteHeap::Instance->OnExclusiveRequested(Address, Priority, Destination, HasDataAtVersion);
}

void RemoteHeapOnExclusiveAck(uint64 Address, uint64 LineVersion,
	FRemoteServerId AckingServer,
	const TArray<FRemoteServerId>& ForwardedServers)
{
	FRemoteHeap::Instance->OnExclusiveAck(Address, LineVersion, AckingServer, ForwardedServers);
}

void RemoteHeapOnLineDeallocated(uint64 Address)
{
	FRemoteHeap::Instance->OnLineDeallocated(Address);
}

void RemoteHeapDeallocate(uint64 Address)
{
	FRemoteHeap::Instance->RemoteHeapDeallocate((void*)Address);
}

void* FRemoteHeapAllocator::Allocate(uint32 Size)
{
	FRemoteHeap* RemoteHeap = FRemoteHeap::Instance;

	void* Memory = nullptr;
	if (RemoteHeap)
	{
		Memory = RemoteHeap->RemoteHeapAllocate(Size);
	}
	else
	{
		// fallback to malloc
		Memory = FMemory::Malloc(Size);
	}

	return Memory;
}

void FRemoteHeapAllocator::Deallocate(void* Pointer)
{
	FRemoteHeap* RemoteHeap = FRemoteHeap::Instance;

	if (RemoteHeap)
	{
		RemoteHeap->RemoteHeapDeallocate(Pointer);
	}
	else
	{
		// fallback to malloc
		FMemory::Free(Pointer);
	}	
}

void FRemoteHeapAllocator::ForAnyElementType::ResizeAllocation(FRemoteHeapAllocator::SizeType CurrentNum, FRemoteHeapAllocator::SizeType NewMax, FRemoteHeapAllocator::SizeType NumBytesPerElement)
{
	FRemoteHeap* RemoteHeap = FRemoteHeap::Instance;

	if (RemoteHeap)
	{
		if (NewMax == 0)
		{
			RemoteHeap->RemoteHeapDeallocate(Allocation);
			Allocation = nullptr;
		}
		else
		{
			void* NewMemory = RemoteHeap->RemoteHeapAllocate(NewMax * NumBytesPerElement);

			if (CurrentNum != 0)
			{
				FMemory::Memcpy(NewMemory, Allocation, CurrentNum * NumBytesPerElement); //-V575
			}

			RemoteHeap->RemoteHeapDeallocate(Allocation);
			Allocation = NewMemory;
		}
	}
	else
	{
		// fallback to malloc
		void* NewMemory = FMemory::Malloc(NewMax * NumBytesPerElement);

		if (CurrentNum != 0)
		{
			FMemory::Memcpy(NewMemory, Allocation, CurrentNum * NumBytesPerElement); //-V575
		}
		
		FMemory::Free(Allocation);
		Allocation = NewMemory;
	}
}

FRemoteHeapAllocator::ForAnyElementType::~ForAnyElementType()
{
	FRemoteHeap* RemoteHeap = FRemoteHeap::Instance;

	if (RemoteHeap)
	{
		RemoteHeap->RemoteHeapDeallocate(Allocation);
	}
	else
	{
		// fallback to malloc
		FMemory::Free(Allocation);
	}

	Allocation = nullptr;
}

bool RemoteObject::IsPointerOnRemoteHeap(const void* Pointer)
{
	union
	{
		const void* P;
		uint64 Value;
	};

	P = Pointer;
	return (Value & 0xFF00000000000000ull) == RemoteHeapBaseAddress;
}

} // namespace UE

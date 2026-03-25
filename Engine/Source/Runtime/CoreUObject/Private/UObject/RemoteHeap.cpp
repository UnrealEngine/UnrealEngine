// Copyright Epic Games, Inc. All Rights Reserved.
#include "UObject/RemoteHeap.h"
#include "Templates/UnrealTemplate.h"
#include "AutoRTFM.h"

#if UE_WITH_REMOTE_OBJECT_HANDLE
#include "jit_heap_ue.h"
#endif

DECLARE_LOG_CATEGORY_EXTERN(LogRemoteHeap, Display, All);

DEFINE_LOG_CATEGORY(LogRemoteHeap);

const uint64 RemoteHeapBaseAddress   = 0xAA00000000000000ull; // as signed, must be negative
const uint64 RemoteHeapSizePerServer = 0x0000000400000000ull; // 16GiB

const uint64 RemoteHeapReservedBitCount = 8;
const uint64 RemoteHeapServerIdBitCount = (REMOTE_OBJECT_SERVER_ID_BIT_SIZE + 3ull) & ~3ull;
const uint64 RemoteHeapServerIdMask = (1ull << RemoteHeapServerIdBitCount) - 1ull;

const uint64 RemoteHeapLineSize = 128;
const uint64 RemoteHeapLineMask = ~(RemoteHeapLineSize-1ull);

// Prevent us from having to match this definition to the declaration in the header just to initialize the delegate
#define DEFINE_REMOTE_HEAP_DELEGATE(x) decltype(x) x
	DEFINE_REMOTE_HEAP_DELEGATE(UE::RemoteHeapSendLineDelegate);
	DEFINE_REMOTE_HEAP_DELEGATE(UE::RemoteHeapRequestLineDelegate);
	DEFINE_REMOTE_HEAP_DELEGATE(UE::RemoteHeapDeallocateDelegate);
#undef DEFINE_REMOTE_HEAP_DELEGATE

static uint64 RemoteHeapGetBaseAddressForServerId(FRemoteServerId ServerId)
{
	uint64 ServerIdNum = ServerId.GetIdNumber();

	uint64 BaseAddress = RemoteHeapBaseAddress;
	BaseAddress |= (ServerIdNum << (64 - RemoteHeapReservedBitCount - RemoteHeapServerIdBitCount));

	return BaseAddress;
}

static FRemoteServerId RemoteHeapGetOwnerServerId(uint64 Address)
{
	uint32 ServerIdNum = (uint32)((Address >> (64 - RemoteHeapReservedBitCount - RemoteHeapServerIdBitCount)) & RemoteHeapServerIdMask);
	return FRemoteServerId::FromIdNumber(ServerIdNum);
}

namespace UE
{
void RemoteHeapRedirectedLoad(void* DestPointer, uint64_t Size, uint64_t SourceAddress)
{
	switch(Size)
	{
	case 8: *(uint64*)DestPointer = FRemoteHeap::Instance->RemoteHeapRead8(SourceAddress); break;
	case 4: *(uint32*)DestPointer = FRemoteHeap::Instance->RemoteHeapRead4(SourceAddress); break;
	case 2: *(uint16*)DestPointer = FRemoteHeap::Instance->RemoteHeapRead2(SourceAddress); break;
	case 1: *(uint8*)DestPointer = FRemoteHeap::Instance->RemoteHeapRead1(SourceAddress); break;
	default: FRemoteHeap::Instance->RemoteHeapRead(DestPointer, Size, SourceAddress); break;
	}
}

void RemoteHeapRedirectedLoad8(void* DestPointer, uint64_t SourceAddress)
{
	*(uint64*)DestPointer = FRemoteHeap::Instance->RemoteHeapRead8(SourceAddress);
}

void RemoteHeapRedirectedLoad4(void* DestPointer, uint64_t SourceAddress)
{
	*(uint32*)DestPointer = FRemoteHeap::Instance->RemoteHeapRead4(SourceAddress);
}

void RemoteHeapRedirectedLoad2(void* DestPointer, uint64_t SourceAddress)
{
	*(uint16*)DestPointer = FRemoteHeap::Instance->RemoteHeapRead2(SourceAddress);
}

void RemoteHeapRedirectedLoad1(void* DestPointer, uint64_t SourceAddress)
{
	*(uint8*)DestPointer = FRemoteHeap::Instance->RemoteHeapRead1(SourceAddress);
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

#if UE_WITH_REMOTE_OBJECT_HANDLE
	RemoteExecutor::RegisterRemoteSubsystem(Executor, Heap);

	uint64 LocalServerHeapBaseAddress = RemoteHeapGetBaseAddressForServerId(LocalServerId);

	pas_range heap_range = pas_range_create(LocalServerHeapBaseAddress, LocalServerHeapBaseAddress + RemoteHeapSizePerServer);
	jit_heap_add_fresh_memory(heap_range);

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

	UE_LOG(LogRemoteHeap, Display, TEXT("FRemoteHeap Initialized: BaseAddress %llx"), LocalServerHeapBaseAddress);
#endif
}

void FRemoteHeap::BeginRequest()
{
}

void FRemoteHeap::TickSubsystem()
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	// go through the pending line requests and see if we can satisfy any of them
	for (int32 LineRequestsIndex = 0; LineRequestsIndex < OutgoingLineRequests.Num(); )
	{
		FRemoteHeapOutgoingLineRequests& LineRequests = OutgoingLineRequests[LineRequestsIndex];

		UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("TickSubsystem processing (%d) requests for line %llx"),
			LineRequests.IndividualRequests.Num(),
			LineRequests.Address);

		// do we have the line?
		bool bFoundLineEntry = false;

		for (int32 HeapLineIndex = 0; HeapLineIndex < HeapLines.Num(); HeapLineIndex++)
		{
			SRemoteHeapLineEntry& LineEntry = HeapLines[HeapLineIndex];

			if (LineEntry.BaseAddress == LineRequests.Address)
			{
				bFoundLineEntry = true;

				if (LineEntry.State == ERemoteHeapLineState::Exclusive)
				{
					// yes, we have the line
					FRemoteHeapOutgoingLineRequest* HighestPriorityRequest = &LineRequests.IndividualRequests[0];

					bool bLineLocked = false;

					// search through all local transactions and see if the remote request is higher priority than all of them
					for (int32 RequestIndex = 0; RequestIndex < GetRequestCount(); RequestIndex++)
					{
						FRemoteHeapRequest* ExistingRequest = GetRequestByIndex(RequestIndex);

						if (IsHigherPriority(ExistingRequest->Priority, HighestPriorityRequest->RequestPriority))
						{
							// this ExistingRequest is higher priority than the remote request - does it access the same line?
							if (ExistingRequest->RequestedLines.Contains(LineEntry.BaseAddress))
							{
								// yes, the line is locked locally
								bLineLocked = true;

								UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("TickSubsystem line %llx locked: remote request %s is lower priority than local work %s"),
									HighestPriorityRequest->Address,
									*HighestPriorityRequest->RequestPriority.ToString(),
									*ExistingRequest->Priority.ToString());
								break;
							}
						}
					}

					if (bLineLocked)
					{
						LineRequestsIndex++;
					}
					else
					{
						// send the line away

						if (UE_LOG_ACTIVE(LogRemoteHeap, VeryVerbose))
						{
							TCHAR LineText[RemoteHeapLineSize*3+1];
							static const TCHAR HexDigits[] = TEXT("0123456789abcdef");

							TCHAR* LineTextCursor = &LineText[0];
							for (int32 I = 0; I < LineEntry.Data.Num(); I++)
							{
								uint8 Byte = LineEntry.Data[I];

								uint8 ByteHigh = (Byte / 16);
								uint8 ByteLow = (Byte % 16);

								*LineTextCursor++ = HexDigits[ByteHigh];
								*LineTextCursor++ = HexDigits[ByteLow];
								*LineTextCursor++ = TEXT(' ');
							}

							*LineTextCursor++ = TEXT('\0');

							UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("TickSubsystem sending line %llx to %s %s | Line data: %s"),
								HighestPriorityRequest->Address,
								*HighestPriorityRequest->DestinationServerId.ToString(),
								*HighestPriorityRequest->RequestPriority.ToString(),
								LineText);
						}

						RemoteHeapSendLineDelegate.ExecuteIfBound(LineEntry.BaseAddress, HighestPriorityRequest->DestinationServerId, LineEntry.Data);

						// for every other request, forward the request on to the new server
						for (int32 LineRequestIndex = 1; LineRequestIndex < LineRequests.IndividualRequests.Num(); LineRequestIndex++)
						{
							FRemoteHeapOutgoingLineRequest& LineRequest = LineRequests.IndividualRequests[LineRequestIndex];
							RemoteHeapRequestLineDelegate.ExecuteIfBound(LineEntry.BaseAddress, HighestPriorityRequest->DestinationServerId, LineRequest.RequestPriority, LineRequest.DestinationServerId);

							UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("Forwarding request for line %llx to %s for %s"),
								HighestPriorityRequest->Address,
								*HighestPriorityRequest->DestinationServerId.ToString(),
								*LineRequest.DestinationServerId.ToString());
						}

						// clear the data and keep track of where it went
						LineEntry.State = ERemoteHeapLineState::Remote;
						LineEntry.Data.Reset();
						LineEntry.RemoteServers.Add(HighestPriorityRequest->DestinationServerId);

						// all done, delete pending requests for this line
						OutgoingLineRequests.RemoveAt(LineRequestsIndex, EAllowShrinking::No);
						// do not increment LineRequestsIndex
					}
				}
				else
				{
					// we don't have the line, forward the requests
					for (int32 LineRequestIndex = 0; LineRequestIndex < LineRequests.IndividualRequests.Num(); LineRequestIndex++)
					{
						FRemoteHeapOutgoingLineRequest& LineRequest = LineRequests.IndividualRequests[LineRequestIndex];
						RemoteHeapRequestLineDelegate.ExecuteIfBound(LineEntry.BaseAddress, LineEntry.RemoteServers[0], LineRequest.RequestPriority, LineRequest.DestinationServerId);

						UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("Forwarding request for line %llx to %s for %s"),
							LineEntry.BaseAddress,
							*LineEntry.RemoteServers[0].ToString(),
							*LineRequest.DestinationServerId.ToString());
					}

					// all done, delete pending requests for this line
					OutgoingLineRequests.RemoveAt(LineRequestsIndex, EAllowShrinking::No);
					// do not increment LineRequestsIndex
				}
				break;
			}
		}

		check(bFoundLineEntry);
	}
#endif
}

void FRemoteHeap::TickRequest()
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	ActiveRequest->LocalMutatedLines.Reset();

	// go through the list of RequestedLines and see if we need to send off requests for them
	for (uint64 Address : ActiveRequest->RequestedLines)
	{
		bool bFound = false;
		const SRemoteHeapLineEntry* HeapLineEntry = nullptr;

		for (const SRemoteHeapLineEntry& HeapLine : HeapLines)
		{
			if (HeapLine.BaseAddress == Address)
			{
				HeapLineEntry = &HeapLine;

				if (HeapLine.State == ERemoteHeapLineState::Exclusive)
				{
					bFound = true;
					break;
				}
			}
		}

		if (!bFound)
		{
			// find the highest priority request that needs this line
			FRemoteHeapRequest* HighestPriorityRequest = ActiveRequest;

			for (int32 RequestIndex = 0; RequestIndex < GetRequestCount(); RequestIndex++)
			{
				FRemoteHeapRequest* ExistingRequest = GetRequestByIndex(RequestIndex);

				if (ExistingRequest->RequestedLines.Contains(Address))
				{
					if (IsHigherPriority(ExistingRequest->Priority, HighestPriorityRequest->Priority))
					{
						HighestPriorityRequest = ExistingRequest;
					}
				}
			}

			FRemoteServerId ExpectedOwnerServerId;

			if (HeapLineEntry)
			{
				ExpectedOwnerServerId = HeapLineEntry->RemoteServers[0];
				UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("Requesting %llx from %s from existing line entry"), Address, *ExpectedOwnerServerId.ToString());
			}
			else
			{
				// we don't know, extract it from the address
				ExpectedOwnerServerId = RemoteHeapGetOwnerServerId(Address);;
				UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("Requesting %llx from %s via deduction"), Address, *ExpectedOwnerServerId.ToString());
			}

			bool bFoundExistingRequest = false;

			for (int32 PendingRequestIndex = 0; PendingRequestIndex < PendingLineRequests.Num(); PendingRequestIndex++)
			{
				FRemoteHeapLineRequest* PendingRequest = &PendingLineRequests[PendingRequestIndex];

				if (PendingRequest->Address == Address)
				{
					bFoundExistingRequest = true;

					if (IsHigherPriority(HighestPriorityRequest->Priority, PendingRequest->RequestPriority))
					{
						// send a request and bump the priority
						PendingRequest->RequestPriority = HighestPriorityRequest->Priority;
						RemoteHeapRequestLineDelegate.Execute(Address, ExpectedOwnerServerId, PendingRequest->RequestPriority, LocalServerId);
					}
				}
			}

			if (!bFoundExistingRequest)
			{
				FRemoteHeapLineRequest* PendingRequest = &PendingLineRequests.Emplace_GetRef();
				PendingRequest->Address = Address;
				PendingRequest->RequestPriority = HighestPriorityRequest->Priority;

				RemoteHeapRequestLineDelegate.Execute(Address, ExpectedOwnerServerId, PendingRequest->RequestPriority, LocalServerId);
			}
		}
	}
#endif
}

void FRemoteHeap::TickAbortedRequest()
{
}

bool FRemoteHeap::AreDependenciesSatisfied() const
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	for (uint64 Address : ActiveRequest->RequestedLines)
	{
		bool bFound = false;

		for (const SRemoteHeapLineEntry& HeapLine : HeapLines)
		{
			if (HeapLine.BaseAddress == Address)
			{
				if (HeapLine.State == ERemoteHeapLineState::Exclusive)
				{
					bFound = true;
					break;
				}
			}
		}

		if (!bFound)
		{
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
		for (SRemoteHeapLineData& MutatedLine : ActiveRequest->LocalMutatedLines)
		{
			for (SRemoteHeapLineEntry& HeapLine : HeapLines)
			{
				if (HeapLine.BaseAddress == MutatedLine.BaseAddress)
				{
					HeapLine.Data = MoveTempIfPossible(MutatedLine.Data);
					break;
				}
			}
		}

		ActiveRequest->LocalMutatedLines.Reset();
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

void FRemoteHeap::OnLineReceived(uint64 Address, const TArray<uint8>& Data)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE

	if (UE_LOG_ACTIVE(LogRemoteHeap, VeryVerbose))
	{
		// dump the actual data when VeryVerbose
		TCHAR LineText[RemoteHeapLineSize*3+1] = {};
		static const TCHAR HexDigits[] = TEXT("0123456789abcdef");

		TCHAR* LineTextCursor = &LineText[0];
		for (int32 I = 0; I < Data.Num(); I++)
		{
			uint8 Byte = Data[I];

			uint8 ByteHigh = (Byte / 16);
			uint8 ByteLow = (Byte % 16);

			*LineTextCursor++ = HexDigits[ByteHigh];
			*LineTextCursor++ = HexDigits[ByteLow];
			*LineTextCursor++ = TEXT(' ');
		}

		*LineTextCursor++ = TEXT('\0');

		UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("OnLineReceived: %llx : %s"), Address, LineText);
	}

	SRemoteHeapLineEntry* LineEntry = nullptr;

	for (SRemoteHeapLineEntry& ExistingLineEntry : HeapLines)
	{
		if (ExistingLineEntry.BaseAddress == Address)
		{
			LineEntry = &ExistingLineEntry;
		}
	}

	if (LineEntry == nullptr)
	{
		LineEntry = &HeapLines.Emplace_GetRef();
	}

	LineEntry->State = ERemoteHeapLineState::Exclusive;
	ensure(Data.Num() == RemoteHeapLineSize);
	LineEntry->Data = Data;
	LineEntry->BaseAddress = Address;
	LineEntry->RemoteServers.Reset();

	for (int32 PendingRequestIndex = 0; PendingRequestIndex < PendingLineRequests.Num(); PendingRequestIndex++)
	{
		FRemoteHeapLineRequest* PendingRequest = &PendingLineRequests[PendingRequestIndex];

		if (PendingRequest->Address == Address)
		{
			PendingLineRequests.RemoveAtSwap(PendingRequestIndex, EAllowShrinking::No);
			break;
		}
	}
#endif
}

void FRemoteHeap::OnLineRequested(uint64 Address, FRemoteWorkPriority Priority, FRemoteServerId Destination)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	UE_LOG(LogRemoteHeap, Verbose, TEXT("OnLineRequested: %llx %s %s"), Address, *Priority.ToString(), *Destination.ToString());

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

			// update the priority
			LineRequest->RequestPriority = Priority;
			break;
		}
	}

	if (LineRequest == nullptr)
	{
		LineRequest = &LineRequests->IndividualRequests.Emplace_GetRef();
		LineRequest->Address = Address;
		LineRequest->DestinationServerId = Destination;
		LineRequest->RequestPriority = Priority;
	}

	// re-sort the list by priority (either this is a new request,
	// or we may have updated the priority of an existing request
	LineRequests->IndividualRequests.Sort([](const FRemoteHeapOutgoingLineRequest& Lhs, const FRemoteHeapOutgoingLineRequest& Rhs) -> bool
		{
			return IsHigherPriority(Lhs.RequestPriority, Rhs.RequestPriority);
		});
#endif
}

void FRemoteHeap::ExtractHeapRangeReadonly(uint64 StartAddress, uint64 Size, void* DstData)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	uint64 LineAddressCursor = StartAddress & RemoteHeapLineMask;
	FRemoteServerId OwnerServerId = RemoteHeapGetOwnerServerId(StartAddress); 

	UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("ExtractHeapRangeReadonly StartAddress: %llx Size %llu | Owner %s"), StartAddress, Size, *OwnerServerId.ToString());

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

		// is this line locally mutable?
		for(SRemoteHeapLineData& HeapLine : ActiveRequest->LocalMutatedLines)
		{
			if (HeapLine.BaseAddress == LineAddressCursor)
			{
				UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("ExtractHeapRangeReadonly: line %llx found in mutable section"), LineAddressCursor);
					
				// found the data in the mutable section
				FMemory::Memcpy(DstCursor, &HeapLine.Data[(uint32)LineOffset], SizeToCopy);

				bFound = true;
				break;
			}
		}

		if (!bFound)
		{
			// check the global cache
			for(SRemoteHeapLineEntry& HeapLine : HeapLines)
			{
				if (HeapLine.BaseAddress == LineAddressCursor)
				{
					if (HeapLine.State == ERemoteHeapLineState::Exclusive)
					{
						UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("ExtractHeapRangeReadonly: line %llx found in readonly section"), LineAddressCursor);
						FMemory::Memcpy(DstCursor, &HeapLine.Data[(uint32)LineOffset], SizeToCopy);

						bFound = true;
					}

					break;
				}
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
				ActiveRequest->RequestedLines.Add(UnavailableLine);
			}
		};

		RemoteExecutor::AbortTransactionRequiresDependencies(TEXT("remote heap read"));
	}
#endif
}

void FRemoteHeap::InsertHeapRangeMutable(uint64 StartAddress, uint64 Size, const void* SrcData)
{
#if UE_WITH_REMOTE_OBJECT_HANDLE
	uint64 LineAddressCursor = StartAddress & RemoteHeapLineMask;
	FRemoteServerId OwnerServerId = RemoteHeapGetOwnerServerId(StartAddress);

	UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("InsertHeapRangeMutable StartAddress: %llx Size %llu | Owner %s"), StartAddress, Size, *OwnerServerId.ToString());

	const uint8* SrcCursor = (const uint8*)SrcData;
	uint64 SrcAddressCursor = StartAddress;
	uint64 SrcSizeRemaining = Size;

	TArray<uint64, TInlineAllocator<8>> PendingUnavailable;

	while (SrcSizeRemaining)
	{
		uint64 LineOffset = SrcAddressCursor - LineAddressCursor;
		uint64 SizeToCopy = FMath::Min(SrcSizeRemaining, RemoteHeapLineSize - LineOffset);
		check(SizeToCopy > 0);
		check(SizeToCopy <= Size);

		bool bFound = false;

		// is this line locally mutable?
		for(SRemoteHeapLineData& MutableHeapLine : ActiveRequest->LocalMutatedLines)
		{
			if (MutableHeapLine.BaseAddress == LineAddressCursor)
			{
				// found the data in the mutable section

				UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("InsertHeapRangeMutable: line %llx found in mutable section"), LineAddressCursor);
				FMemory::Memcpy(&MutableHeapLine.Data[(uint32)LineOffset], SrcCursor, SizeToCopy);

				bFound = true;
				break;
			}
		}

		if (!bFound)
		{
			// can we pull a line into the mutable section?
			for(SRemoteHeapLineEntry& HeapLine : HeapLines)
			{
				if (HeapLine.BaseAddress == LineAddressCursor)
				{
					if (HeapLine.State == ERemoteHeapLineState::Exclusive)
					{
						UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("InsertHeapRangeMutable: line %llx found in readonly section, moving to mutable"), LineAddressCursor);

						// make a copy of the cached line into the mutable section
						SRemoteHeapLineData& MutableHeapLine = ActiveRequest->LocalMutatedLines.Emplace_GetRef(HeapLine);
						FMemory::Memcpy(&MutableHeapLine.Data[(uint32)LineOffset], SrcCursor, SizeToCopy);

						bFound = true;
					}

					break;
				}
			}
		}

		if (!bFound)
		{
			PendingUnavailable.Add(LineAddressCursor);
		}

		LineAddressCursor += RemoteHeapLineSize;

		SrcCursor += SizeToCopy;
		SrcAddressCursor += SizeToCopy;
		SrcSizeRemaining -= SizeToCopy;
	}

	if (PendingUnavailable.Num() > 0)
	{
		UE_AUTORTFM_OPEN
		{
			for (uint64 UnavailableLine : PendingUnavailable)
			{
				ActiveRequest->RequestedLines.Add(UnavailableLine);
			}
		};

		RemoteExecutor::AbortTransactionRequiresDependencies(TEXT("remote heap write"));
	}
#endif
}

uint8 FRemoteHeap::RemoteHeapRead1(uint64 Addr)
{
	uint8 Result = 0;
	ExtractHeapRangeReadonly(Addr, sizeof(Result), &Result);

	UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("RemoteHeapRead1: %llx %02x"), Addr, (uint32)Result);
	return Result;
}

void FRemoteHeap::RemoteHeapWrite1(uint64 Addr, uint8 Value)
{
	InsertHeapRangeMutable(Addr, sizeof(Value), &Value);
	UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("RemoteHeapWrite1: %llx %02x"), Addr, (uint32)Value);
}

uint16 FRemoteHeap::RemoteHeapRead2(uint64 Addr)
{
	uint16 Result = 0;
	ExtractHeapRangeReadonly(Addr, sizeof(Result), &Result);

	UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("RemoteHeapRead2: %llx %04x"), Addr, Result);
	return Result;
}

void FRemoteHeap::RemoteHeapWrite2(uint64 Addr, uint16 Value)
{
	InsertHeapRangeMutable(Addr, sizeof(Value), &Value);
	UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("RemoteHeapWrite2: %llx %04x"), Addr, Value);
}

uint32 FRemoteHeap::RemoteHeapRead4(uint64 Addr)
{
	uint32 Result = 0;
	ExtractHeapRangeReadonly(Addr, sizeof(Result), &Result);

	UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("RemoteHeapRead4: %llx %08x"), Addr, Result);
	return Result;
}

void FRemoteHeap::RemoteHeapWrite4(uint64 Addr, uint32 Value)
{
	InsertHeapRangeMutable(Addr, sizeof(Value), &Value);
	UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("RemoteHeapWrite4: %llx %08x"), Addr, Value);
}

uint64 FRemoteHeap::RemoteHeapRead8(uint64 Addr)
{
	uint64 Result = 0;
	ExtractHeapRangeReadonly(Addr, sizeof(Result), &Result);

	UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("RemoteHeapRead8: %llx %016llx"), Addr, Result);
	return Result;
}

void FRemoteHeap::RemoteHeapWrite8(uint64 Addr, uint64 Value)
{
	InsertHeapRangeMutable(Addr, sizeof(Value), &Value);
	UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("RemoteHeapWrite8: %llx %016llx"), Addr, Value);
}

void FRemoteHeap::RemoteHeapRead(void* DestPointer, uint64 Size, uint64 SourceAddress)
{
	ExtractHeapRangeReadonly(SourceAddress, Size, DestPointer);
	UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("RemoteHeapRead: %llx (size %llu)"), SourceAddress, Size);
}

void FRemoteHeap::RemoteHeapWrite(uint64 DestAddress, uint64 Size, const void* SourcePointer)
{
	InsertHeapRangeMutable(DestAddress, Size, SourcePointer);
	UE_LOG(LogRemoteHeap, VeryVerbose, TEXT("RemoteHeapWrite: %llx (size %llu)"), DestAddress, Size);
}

void* FRemoteHeap::RemoteHeapAllocate(uint64 Size)
{
	void* Result = nullptr;

#if UE_WITH_REMOTE_OBJECT_HANDLE
	// pad allocations to a multiple of the line size
	// so separate allocations never get shared and can
	// be migrated separately
	Size = (Size + RemoteHeapLineSize-1) & RemoteHeapLineMask;

	UE_AUTORTFM_OPEN
	{
		Result = jit_heap_try_allocate(Size);
	};

	UE_AUTORTFM_ONABORT(Result)
	{
		jit_heap_deallocate(Result);
	};

	uint64 LineAddressCursor = (uint64)Result;
	uint64 LineAddressEnd = LineAddressCursor + Size;

	while(LineAddressCursor < LineAddressEnd)
	{
		SRemoteHeapLineEntry& NewHeapLine = FRemoteHeap::Instance->HeapLines.Emplace_GetRef();
		NewHeapLine.BaseAddress = LineAddressCursor;
		NewHeapLine.State = ERemoteHeapLineState::Exclusive;
		NewHeapLine.Data.SetNum(RemoteHeapLineSize);

		LineAddressCursor += RemoteHeapLineSize;
	}

	UE_LOG(LogRemoteHeap, Verbose, TEXT("RemoteHeapAllocate: %llx (size %llu)"), Result, Size);

#endif

	return Result;
}

void FRemoteHeap::RemoteHeapDeallocate(void* Ptr)
{
	if (Ptr == nullptr)
		return;

#if UE_WITH_REMOTE_OBJECT_HANDLE
	// did we allocate this memory?
	uint64 Address = 0;
	FMemory::Memcpy(&Address, &Ptr, sizeof(uint64));

	FRemoteServerId OwnerServer = RemoteHeapGetOwnerServerId(Address);

	UE_AUTORTFM_ONCOMMIT(this, Ptr, Address, OwnerServer)
	{
		if (OwnerServer == LocalServerId)
		{
			UE_LOG(LogRemoteHeap, Verbose, TEXT("RemoteHeapDeallocate (local): %llx"), Address);
			jit_heap_deallocate((void*)Ptr);
		}
		else
		{
			UE_LOG(LogRemoteHeap, Verbose, TEXT("RemoteHeapDeallocate (remote %s): %llx"), *OwnerServer.ToString(), Address);
			RemoteHeapDeallocateDelegate.ExecuteIfBound(Address, OwnerServer);
		}
	};

#endif
}

void RemoteHeapOnLineReceived(uint64 Address, const TArray<uint8>& Data)
{
	FRemoteHeap::Instance->OnLineReceived(Address, Data);
}

void RemoteHeapOnLineRequested(uint64 Address, FRemoteWorkPriority Priority, FRemoteServerId Destination)
{
	FRemoteHeap::Instance->OnLineRequested(Address, Priority, Destination);
}

void RemoteHeapDeallocate(uint64 Address)
{
	FRemoteHeap::Instance->RemoteHeapDeallocate((void*)Address);
}

void FRemoteHeapAllocator::ForAnyElementType::ResizeAllocation(FRemoteHeapAllocator::SizeType CurrentNum, FRemoteHeapAllocator::SizeType NewMax, FRemoteHeapAllocator::SizeType NumBytesPerElement)
{
	if (NewMax == 0)
	{
		FRemoteHeap::Instance->RemoteHeapDeallocate(Allocation);
		Allocation = nullptr;
	}
	else
	{
		void* NewMemory = FRemoteHeap::Instance->RemoteHeapAllocate(NewMax * NumBytesPerElement);

		if (CurrentNum != 0)
		{
			FMemory::Memcpy(NewMemory, Allocation, CurrentNum * NumBytesPerElement); //-V575
		}

		FRemoteHeap::Instance->RemoteHeapDeallocate(Allocation);
		Allocation = NewMemory;
	}
}

FRemoteHeapAllocator::ForAnyElementType::~ForAnyElementType()
{
	FRemoteHeap::Instance->RemoteHeapDeallocate(Allocation);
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

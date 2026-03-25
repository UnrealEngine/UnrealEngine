// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once
#include "CoreTypes.h"
#include "AutoRTFM.h"
#include "UObject/RemoteExecutor.h"

namespace UE
{
extern TDelegate<void(uint64 /*Address*/, FRemoteServerId /*Destination*/, const TArray<uint8>& /*Data*/)> RemoteHeapSendLineDelegate;
extern TDelegate<void(uint64 /*Address*/, FRemoteServerId /*ExpectedOwner*/, FRemoteWorkPriority /*Priority*/, FRemoteServerId /*Destination*/)> RemoteHeapRequestLineDelegate;
extern TDelegate<void(uint64 /*Address*/, FRemoteServerId /*Owner*/)> RemoteHeapDeallocateDelegate;

enum class ERemoteHeapLineState : uint8
{
	Exclusive,
	//Shared, // TODO
	Remote,
};

struct SRemoteHeapLineData
{
	uint64 BaseAddress = 0;
	TArray<uint8> Data;
};

struct SRemoteHeapLineEntry : SRemoteHeapLineData
{
	ERemoteHeapLineState State = ERemoteHeapLineState::Exclusive;
	TArray<FRemoteServerId> RemoteServers;
};

class FRemoteHeapRequest
{
public:
	FRemoteTransactionId RequestId;
	FRemoteWorkPriority Priority;

	TSet<uint64> RequestedLines;

	// can only copy Exclusive heap lines here
	TArray<SRemoteHeapLineData> LocalMutatedLines;
};

class FRemoteHeapOutgoingLineRequest
{
public:
	uint64 Address = 0;
	FRemoteServerId DestinationServerId;
	FRemoteWorkPriority RequestPriority;

	FString ToString() const
	{
		return FString::Format(TEXT("[address %llx dest %s %s]"),
			{Address,
			*DestinationServerId.ToString(),
			*RequestPriority.ToString()});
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
};

class FRemoteHeap : public FRemoteSubsystem<FRemoteHeap, FRemoteHeapRequest>
{
	using FRemoteSubsystem::FRemoteSubsystem;

	TArray<SRemoteHeapLineEntry> HeapLines;

	// this is a list of heap lines that we have locally that 
	// other servers are asking for
	TArray<FRemoteHeapOutgoingLineRequests> OutgoingLineRequests;

	// this is a list of heap lines that we have sent requests
	// for and are awaiting responses
	TArray<FRemoteHeapLineRequest> PendingLineRequests;

public:
	static void CreateInstance(class FRemoteExecutor* Executor, FRemoteServerId LocalServerId);

	const TCHAR* NameForDebug() final { return TEXT("RemoteHeap"); }
	void BeginRequest() final;
	void TickSubsystem() final;
	void TickRequest() final;
	void TickAbortedRequest() final;
	bool AreDependenciesSatisfied() const final;
	void EndRequest(bool bTransactionCommitted) final;

	void BeginMultiServerCommit(TArray<FRemoteServerId>& OutMultiServerCommitRemoteServers) final;
	void ExecuteMultiServerCommit() final;
	void AbortMultiServerCommit() final;
	void CommitMultiServerCommit() final;
	
	void OnLineReceived(uint64 Address, const TArray<uint8>& Data);
	void OnLineRequested(uint64 Address, FRemoteWorkPriority Priority, FRemoteServerId Destination);

	void ExtractHeapRangeReadonly(uint64 BaseAddress, uint64 Size, void* DstData);
	void InsertHeapRangeMutable(uint64 StartAddress, uint64 Size, const void* SrcData);

	uint8 RemoteHeapRead1(uint64 Addr);
	void RemoteHeapWrite1(uint64 Addr, uint8 Value);

	uint16 RemoteHeapRead2(uint64 Addr);
	void RemoteHeapWrite2(uint64 Addr, uint16 Value);

	uint32 RemoteHeapRead4(uint64 Addr);
	void RemoteHeapWrite4(uint64 Addr, uint32 Value);

	uint64 RemoteHeapRead8(uint64 Addr);
	void RemoteHeapWrite8(uint64 Addr, uint64 Value);

	void RemoteHeapRead(void* DestPointer, uint64 Size, uint64 SourceAddress);
	void RemoteHeapWrite(uint64 DestAddress, uint64 Size, const void* SourcePointer);

	void* RemoteHeapAllocate(uint64 Size);
	void RemoteHeapDeallocate(void* Ptr);
};

void RemoteHeapOnLineReceived(uint64 Address, const TArray<uint8>& Data);
void RemoteHeapOnLineRequested(uint64 Address, FRemoteWorkPriority Priority, FRemoteServerId Destination);
void RemoteHeapDeallocate(uint64 Address);

struct FRemoteHeapAllocator
{
	using SizeType = int32;

	enum { NeedsElementType = false };
	enum { RequireRangeCheck = true };

	struct ForAnyElementType
	{
		~ForAnyElementType();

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

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ThreadRegistry.h"

#if TRACE_PRIVATE_MINIMAL_ENABLED

#include "Trace/Detail/Atomic.h"
#include "Trace/Platform.h"

namespace UE::Trace::Private {

////////////////////////////////////////////////////////////////////////////////
void*	Writer_MemoryAllocate(SIZE_T, uint32);
void	Writer_MemoryFree(void*, uint32);

extern FStatistics GTraceStatistics;

static volatile FThreadGroupNode*				GGroupsHead;			// = nullptr;
static volatile FThreadGroupNode*				GGroupsTail;			// = nullptr;
static volatile FThreadInfoNode*				GThreadsHead;			// = nullptr;
static volatile FThreadInfoNode*				GThreadsTail;			// = nullptr;
static volatile FThreadRegistryBlock*			GRegistryBlockHead;		// = nullptr;
static volatile uint8							GRegistryAllocLock;		// = 0;

// The group the calling thread puts the threads it creates in, with the groups that were current when the open
// ThreadGroupBegin calls were made, so that ThreadGroupEnd restores the previous group when the pairs nest. Nesting
// is not only lexical: a blocking wait on a task worker lets the scheduler create a replacement worker on that very
// thread, inside the scheduler's own ThreadGroupBegin/End pair, from inside whatever pair the thread already had
// open (a thread pool creating its workers, for instance). Only ever read and written by its own thread, so plain
// thread-locals are enough: pointers and an integer with no destructor, like GTlsState, which is safe on all
// platforms.
static constexpr uint32							MaxThreadGroupDepth = 8;
static thread_local const FThreadGroupNode*		GCurrentThreadGroup;							// = nullptr;
static thread_local const FThreadGroupNode*		GPreviousThreadGroups[MaxThreadGroupDepth];		// = {};
static thread_local uint32						GThreadGroupDepth;								// = 0; keeps counting past MaxThreadGroupDepth

////////////////////////////////////////////////////////////////////////////////
FThreadRegistryBlock* RegistryAllocateBlock()
{
	FThreadRegistryBlock* Block = (FThreadRegistryBlock*)Writer_MemoryAllocate(BlockAllocSize, 16);
	Block->Size = BlockAllocSize - sizeof(FThreadRegistryBlock);
	Block->Allocated = 0;
	Block->Next = nullptr;
#if TRACE_PRIVATE_STATISTICS
	AtomicAddRelaxed(&GTraceStatistics.ThreadRegistryAllocated, uint32(BlockAllocSize));
#endif
	return Block;
}

////////////////////////////////////////////////////////////////////////////////
template <typename T>
static T* RegistryAllocate()
{
	constexpr uint32 Size = sizeof(T);
	static_assert(Size % 8 == 0);

	FThreadRegistryBlock* Block;
	while (true)
	{
		Block = (FThreadRegistryBlock*)AtomicLoadAcquire(&GRegistryBlockHead);
		if (Block)
		{
			// Claim some space in current block
			uint32 Allocated = AtomicLoadRelaxed(&Block->Allocated);
			const uint32 Free = Block->Size - Allocated;
			if (Free >= Size)
			{
				uint32 NewAllocated = Allocated + Size;
				if (AtomicCompareExchangeRelease(&Block->Allocated, NewAllocated, Allocated))
				{
					return (T*) &Block->Data[Allocated];
				}
				continue;
			}
		}

		// Only one thread is allowed to allocate at one time
		if (!AtomicCompareExchangeAcquire(&GRegistryAllocLock, uint8(1u), uint8(0u)))
		{
			ThreadSleep(0);
			continue;
		}

		// If the block is still the same, we are safe to allocate
		if (AtomicLoadAcquire(&GRegistryBlockHead) == Block)
		{
			volatile FThreadRegistryBlock* NewBlock = RegistryAllocateBlock();
			NewBlock->Next = AtomicLoadRelaxed(&GRegistryBlockHead);
			AtomicStoreRelease(&GRegistryBlockHead, NewBlock);
		}
		AtomicStoreRelease(&GRegistryAllocLock, uint8(0u));
	}
}

////////////////////////////////////////////////////////////////////////////////
// Appends a node to a list whose nodes are never freed. The tail is only a hint
// of where the end is: an appender that finds the link taken steps over the
// node that took it instead of waiting for the thread that linked it to move
// the tail, so a thread preempted between its two steps cannot stall the others.
template <typename NodeType>
static void RegistryAppend(volatile NodeType* volatile* Head, volatile NodeType* volatile* TailHint, volatile NodeType* NewNode)
{
	volatile NodeType* Hint = AtomicLoadAcquire(TailHint);
	volatile NodeType* volatile* Link = (Hint != nullptr) ? &Hint->Next : Head;
	while (!AtomicCompareExchangeRelease(Link, NewNode, (volatile NodeType*)nullptr))
	{
		// The exchange can also fail spuriously, leaving the link still free.
		if (volatile NodeType* Next = AtomicLoadAcquire(Link))
		{
			Link = &Next->Next;
		}
	}

	// Racing appenders may store out of order. A hint that is behind the end
	// still leads to it.
	AtomicStoreRelease(TailHint, NewNode);
}

////////////////////////////////////////////////////////////////////////////////
static FThreadGroupNode* CreateThreadGroup(const ANSICHAR* Name)
{
	FThreadGroupNode* Group = RegistryAllocate<FThreadGroupNode>();
	Group->Next = nullptr;

	if (Name != nullptr)
	{
		memcpy(Group->GroupName, Name, strlen(Name) + 1);
	}
	else
	{
		Group->GroupName[0] = '\0';
	}

	return Group;
}

////////////////////////////////////////////////////////////////////////////////
static FThreadInfoNode* CreateThreadInfo(const ANSICHAR* Name, uint32 ThreadId, uint32 SystemId, uint32 Priority, uint64 AffinityMask, const FThreadGroupNode* Group)
{
	FThreadInfoNode* Thread = RegistryAllocate<FThreadInfoNode>();
	Thread->Next = nullptr;
	Thread->GroupName = (Group != nullptr) ? Group->GroupName : nullptr;
	Thread->ThreadId = ThreadId;
	Thread->SystemId = SystemId;
	Thread->Priority = Priority;
	Thread->AffinityMask = AffinityMask;
	memcpy(Thread->Name, Name, strlen(Name) + 1);

	return Thread;
}

////////////////////////////////////////////////////////////////////////////////
const FThreadGroupNode* Writer_FindOrAddThreadGroup(const ANSICHAR* Name)
{
	if (Name == nullptr)
	{
		Name = "";
	}

	for (volatile FThreadGroupNode* Group = AtomicLoadAcquire(&GGroupsHead); Group != nullptr; Group = AtomicLoadAcquire(&Group->Next))
	{
		if (!strcmp((const ANSICHAR*)Group->GroupName, Name))
		{
			return (const FThreadGroupNode*)Group;
		}
	}

	volatile FThreadGroupNode* NewGroup = CreateThreadGroup(Name);
	RegistryAppend(&GGroupsHead, &GGroupsTail, NewGroup);

	return (const FThreadGroupNode*)NewGroup;
}

////////////////////////////////////////////////////////////////////////////////
const ANSICHAR* Writer_AddThreadInfo(uint32 ThreadId, uint32 SystemId, uint32 Priority, uint64 AffinityMask, const ANSICHAR* Name, const FThreadGroupNode* Group)
{
	volatile FThreadInfoNode* NewThread = CreateThreadInfo(Name, ThreadId, SystemId, Priority, AffinityMask, Group);
	RegistryAppend(&GThreadsHead, &GThreadsTail, NewThread);

	return NewThread->GroupName;
}

////////////////////////////////////////////////////////////////////////////////
void Writer_EnumerateThreads(FThreadInfoCallback Callback)
{
	for (volatile FThreadInfoNode* Thread = AtomicLoadAcquire(&GThreadsHead); Thread != nullptr; Thread = AtomicLoadAcquire(&Thread->Next))
	{
		Callback(Thread);
	}
}

////////////////////////////////////////////////////////////////////////////////
const FThreadGroupNode* Writer_GetCurrentThreadGroup()
{
	return GCurrentThreadGroup;
}

////////////////////////////////////////////////////////////////////////////////
void Writer_SetCurrentThreadGroup(const FThreadGroupNode* Group)
{
	GCurrentThreadGroup = Group;
}

////////////////////////////////////////////////////////////////////////////////
void Writer_PushThreadGroup(const FThreadGroupNode* Group)
{
	if (GThreadGroupDepth < MaxThreadGroupDepth)
	{
		GPreviousThreadGroups[GThreadGroupDepth] = GCurrentThreadGroup;
	}
	++GThreadGroupDepth;
	GCurrentThreadGroup = Group;
}

////////////////////////////////////////////////////////////////////////////////
void Writer_PopThreadGroup()
{
	if (GThreadGroupDepth == 0)
	{
		// An end without a begin: there is nothing to restore.
		GCurrentThreadGroup = nullptr;
		return;
	}

	--GThreadGroupDepth;
	// Past the depth the stack remembers the previous group is unknown, so the thread is left with no group.
	GCurrentThreadGroup = (GThreadGroupDepth < MaxThreadGroupDepth) ? GPreviousThreadGroups[GThreadGroupDepth] : nullptr;
}

} // namespace UE::Trace::Private

#endif // TRACE_PRIVATE_MINIMAL_ENABLED

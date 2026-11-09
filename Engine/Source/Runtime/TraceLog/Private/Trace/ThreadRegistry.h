// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Trace/Config.h"

#if TRACE_PRIVATE_MINIMAL_ENABLED

namespace UE::Trace::Private
{

////////////////////////////////////////////////////////////////////////////////
static constexpr uint8	MaxNameLength = 96;
static constexpr SIZE_T BlockAllocSize = 4 << 10;

////////////////////////////////////////////////////////////////////////////////
struct FThreadInfoNode
{
	volatile FThreadInfoNode*	Next;
	uint32						ThreadId;
	uint32						SystemId;
	int32						SortHint;
	uint32						_Padding; // ensures Name is 8-bytes aligned
	ANSICHAR					Name[MaxNameLength];
};

////////////////////////////////////////////////////////////////////////////////
struct FThreadGroupNode
{
	volatile FThreadGroupNode*	Next;
	volatile FThreadInfoNode*	ThreadInfoHead;
	ANSICHAR					GroupName[MaxNameLength];
};

////////////////////////////////////////////////////////////////////////////////
struct FThreadRegistryBlock
{
	uint32							Size;
	volatile uint32					Allocated;
	volatile FThreadRegistryBlock*	Next;
	uint8							Data[];
};

////////////////////////////////////////////////////////////////////////////////
typedef void (*FThreadGroupCallback)(volatile FThreadGroupNode*);
typedef void (*FThreadInfoCallback)(volatile FThreadInfoNode*);

////////////////////////////////////////////////////////////////////////////////
/**
 * Closes the current thread group and appends a new group to a linked list of groups.
 *
 * @param Name ANSI string name of the group (max 95 chars + null terminator).
 */
bool Writer_AddThreadGroupBegin(const ANSICHAR* Name);
/**
 * Closes the current thread group.
 */
void Writer_AddThreadGroupEnd();
/**
 * Adds thread information to the current thread group.
 *
 * @param ThreadId Trace thread identifier.
 * @param SystemId Operating system thread ID.
 * @param SortHint Hint for sorting threads in analysis (-1 for default).
 * @param Name ANSI string name of the thread (max 95 chars + null terminator).
 * @return The name of the group the thread was added to, or nullptr if ungrouped.
 */
const ANSICHAR* Writer_AddThreadInfo(uint32 ThreadId, uint32 SystemId, int32 SortHint, const ANSICHAR* Name);
/**
 * Enumerates the registered threads: first the ungrouped threads, then the groups
 * with threads. A thread registering during the enumeration may be missed.
 *
 * @param ThreadCallback Called with each ungrouped thread.
 * @param GroupCallback Called with each group that has threads.
 */
void Writer_EnumerateThreads(FThreadInfoCallback ThreadCallback, FThreadGroupCallback GroupCallback);


} // namespace UE::Trace::Private

#endif // TRACE_PRIVATE_MINIMAL_ENABLED

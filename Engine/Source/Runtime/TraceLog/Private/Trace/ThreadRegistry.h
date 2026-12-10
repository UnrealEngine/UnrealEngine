// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Trace/Config.h"

#if TRACE_PRIVATE_MINIMAL_ENABLED

namespace UE::Trace::Private
{

////////////////////////////////////////////////////////////////////////////////
static constexpr uint8	MaxNameLength = 96;
static constexpr SIZE_T BlockAllocSize = 4 << 10;

////////////////////////////////////////////////////////////////////////////////
struct FThreadGroupNode
{
	volatile FThreadGroupNode*	Next;
	ANSICHAR					GroupName[MaxNameLength];
};

////////////////////////////////////////////////////////////////////////////////
struct FThreadInfoNode
{
	volatile FThreadInfoNode*	Next;
	const ANSICHAR*				GroupName; // name of the group node the thread belongs to, or nullptr
	uint32						ThreadId;
	uint32						SystemId;
	uint64						AffinityMask;
	uint32						Priority;
	uint32						_Padding; // ensures Name is 8-bytes aligned
	ANSICHAR					Name[MaxNameLength];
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
typedef void (*FThreadInfoCallback)(volatile FThreadInfoNode*);

////////////////////////////////////////////////////////////////////////////////
/**
 * Finds the thread group with the given name, or appends a new group to the linked list of groups. Group nodes
 * are never freed, so the returned pointer stays valid for the lifetime of the process. The lookup is best effort:
 * two threads adding the same name at the same time may both append a node; analysis groups threads by name.
 *
 * @param Name ANSI string name of the group (max 95 chars + null terminator).
 * @returns the group node.
 */
const FThreadGroupNode* Writer_FindOrAddThreadGroup(const ANSICHAR* Name);
/**
 * Appends thread information to the linked list of threads.
 *
 * @param ThreadId Trace thread identifier.
 * @param SystemId Operating system thread ID.
 * @param Priority Starting priority, as an EThreadPriority value (Core), or UE::Trace::ThreadPriorityUnknown
 * @param AffinityMask Bitmask for core affinity
 * @param Name ANSI string name of the thread (max 95 chars + null terminator).
 * @param Group Thread group the thread belongs to, or nullptr.
 * @returns the name of the group the thread was put in, or nullptr.
 */
const ANSICHAR* Writer_AddThreadInfo(uint32 ThreadId, uint32 SystemId, uint32 Priority, uint64 AffinityMask, const ANSICHAR* Name, const FThreadGroupNode* Group);
/**
 * Enumerates over the linked list of threads, in registration order.
 *
 * @param Callback Pointer to the thread node.
 */
void Writer_EnumerateThreads(FThreadInfoCallback Callback);
/**
 * @returns the current thread group of the calling thread, or nullptr.
 */
const FThreadGroupNode* Writer_GetCurrentThreadGroup();
/**
 * Sets the current thread group of the calling thread. Does not touch the groups saved by Writer_PushThreadGroup.
 *
 * @param Group Group node from Writer_FindOrAddThreadGroup, or nullptr for no group.
 */
void Writer_SetCurrentThreadGroup(const FThreadGroupNode* Group);
/**
 * Makes the group the current thread group of the calling thread and saves the group that was current, so that
 * Writer_PopThreadGroup restores it. Pushes nest up to a fixed depth; past it the saved groups are lost.
 *
 * @param Group Group node from Writer_FindOrAddThreadGroup.
 */
void Writer_PushThreadGroup(const FThreadGroupNode* Group);
/**
 * Restores the thread group that was current before the matching Writer_PushThreadGroup on the calling thread.
 * Without a matching push, or past the saved depth, the calling thread is left with no group.
 */
void Writer_PopThreadGroup();


} // namespace UE::Trace::Private

#endif // TRACE_PRIVATE_MINIMAL_ENABLED

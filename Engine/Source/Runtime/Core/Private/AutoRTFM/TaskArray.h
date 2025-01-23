// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AutoRTFM/Utils.h"
#include "BlockAllocator.h"
#include "Containers/Map.h"
#include "HAL/Platform.h"
#include "Misc/CoreMiscDefines.h"
#include "Templates/UnrealTemplate.h"
#include <cstddef>

namespace AutoRTFM
{

// A sequential linked-list of tasks, with the ability to tag some tasks with a
// key. Those tagged with a key can be removed from the list in LIFO order
// (stack-like).
// Tasks can be traversed bi-directionally.
//
// Template parameters:
// Task            - the task data type
// Key             - the data type used as a key for push / pop.
// InlineTaskCount - the number of tasks that can be allocated before a performing heap allocations.
template<typename TaskType, typename KeyType = const void*, size_t InlineTaskCount = 256>
class TTaskArray
{
	// A task entry used by the array and pool.
	// Holds an intrusive linked list as well as the task.
	class FEntry
	{
	public:
		// The next task in the sequential list.
		FEntry* Next = nullptr;
		// The previous task in the sequential list.
		FEntry* Prev = nullptr;

		// Returns a reference to the task.
		TaskType& Task()
		{
			return *reinterpret_cast<TaskType*>(TaskData);
		}

		// Unlinks this entry from the doubly-linked list, updating the provided
		// head and tail pointers as necessary.
		void Unlink(FEntry*& ListHead, FEntry*& ListTail)
		{
			if (ListHead == this) { ListHead = Next; }
			if (ListTail == this) { ListTail = Prev; }
			if (Next) { Next->Prev = Prev; }
			if (Prev) { Prev->Next = Next; }
			Next = nullptr;
			Prev = nullptr;
		}

		// Links this entry to the doubly-linked list's tail pointer.
		// This entry must be unlinked before calling.
		void Link(FEntry*& ListHead, FEntry*& ListTail)
		{
			ASSERT(Next == nullptr && Prev == nullptr);
			if (!ListHead)
			{
				ListHead = this;
			}
			Prev = ListTail;
			if (Prev)
			{
				Prev->Next = this;
			}
			ListTail = this;
		}
	private:
		alignas(alignof(TaskType)) std::byte TaskData[sizeof(TaskType)];
	};

public:
	// A pool of reusable tasks that can be shared between transactions.
	class FPool
	{
	public:
		// Constructor
		FPool() = default;

		// Acquires a new FEntry from the task pool, forward-constructing the task with Task.
		template<typename TaskParam>
		FEntry* TakeTask(TaskParam&& Task)
		{
			FEntry* Entry = nullptr;
			if (FreeEntries)
			{
				// Take from the free list.
				Entry = FreeEntries;
				FreeEntries = Entry->Next;
				Entry->Prev = nullptr;
				Entry->Next = nullptr;
			}
			else
			{
				// Free list is empty. Allocate another entry.
				Entry = Allocator.template New<FEntry>();
				NumAllocated++;
			}

			// Move the task into the entry.
			new (&Entry->Task()) TaskType(Forward<TaskParam>(Task));

			ASSERT(NumInUse < NumAllocated);
			NumInUse++;

			return Entry;
		}

		// Destructs the entry's Task and returns the entry back to the pool so
		// it can be reused.
		// Entry must be unlinked before calling.
		void ReturnTask(FEntry* Entry)
		{
			// Destruct the task
			Entry->Task().~TaskType();

			// Place the entry onto the free list
			Entry->Prev = nullptr;
			Entry->Next = FreeEntries;
			FreeEntries = Entry;

			ASSERT(NumInUse > 0);
			NumInUse--;
		}

		// Destructs each entry's Task and returns the linked list of entries
		// back to the pool so they can be reused.
		void ReleaseTasks(FEntry* List)
		{
			if (UNLIKELY(!List))
			{
				return;
			}

			// Walk the list to destruct each of the tasks.
			size_t ListCount = 0;
			for (FEntry* Entry = List; Entry; Entry = Entry->Next)
			{
				// Destruct the task
				Entry->Task().~TaskType();
				ListCount++;
			}

			// Link the entries onto the free list.
			List->Prev = nullptr;
			List->Next = FreeEntries;
			FreeEntries = List;

			ASSERT(NumInUse >= ListCount);
			NumInUse -= ListCount;
		}

		// Frees the memory allocated for the task list.
		// No tasks can be in use when calling.
		void Reset()
		{
			ASSERT(NumInUse == 0);
			Allocator.FreeAll();
			NumAllocated = 0;
			FreeEntries = nullptr;
		}

		// Returns the number of tasks allocated.
		size_t GetNumAllocated() const { return NumAllocated; }

		// Returns the number of tasks currently in use (not returned).
		size_t GetNumInUse() const { return NumInUse; }

	private:
		UE_NONCOPYABLE(FPool);

		static constexpr size_t AllocatorInlineSize = InlineTaskCount * sizeof(TaskType);
		static constexpr size_t AllocatorAlignment = std::max<size_t>(alignof(TaskType), alignof(void*));

		TBlockAllocator<AllocatorInlineSize, AllocatorAlignment> Allocator;
		FEntry* FreeEntries = nullptr;

		// Number of entries allocated
		size_t NumAllocated = 0;
		// Number of entries currently in use
		size_t NumInUse = 0;
	};

	// Constructor. TaskPool is used to allocate new tasks.
	TTaskArray(FPool& TaskPool) : Pool{TaskPool}
	{}

	// Destructor. Returns all allocated tasks to the pool.
	~TTaskArray()
	{
		Reset();
	}

	// Returns all allocated tasks to the pool.
	void Reset()
	{
		Pool.ReleaseTasks(Head);
		Head = nullptr;
		Tail = nullptr;
		Keyed.Empty();
		Count = 0;
	}

	// Adds the unkeyed task to the end of the array.
	template<typename TaskParamType>
	void Add(TaskParamType&& Task)
	{
		FEntry* Entry = Pool.TakeTask(Forward<TaskParamType>(Task));
		Entry->Link(Head, Tail);
		Count++;
	}

	// Adds the keyed task to the end of the array.
	template<typename TaskParamType>
	void AddKeyed(KeyType Key, TaskParamType&& Task)
	{
		Add(Forward<TaskParamType>(Task));
		Keyed.FindOrAdd(Key).Add(Tail);
	}

	// Moves all the tasks from OtherArray to the end of this array, clearing
	// OtherArray.
	void AddAll(TTaskArray&& OtherArray)
	{
		if (Head)
		{
			// This array has tasks in the list.
			// Link the two task linked lists together.
			Tail->Next = OtherArray.Head;
			if (OtherArray.Head)
			{
				OtherArray.Head->Prev = Tail;
				Tail = OtherArray.Tail;
			}
		}
		else
		{
			// This array holds no tasks, so replace this list with OtherArray's.
			Head = OtherArray.Head;
			Tail = OtherArray.Tail;
		}

		// Append the keyed entries of OtherArray to this.
		for (auto& Iterator : OtherArray.Keyed)
		{
			KeyType Key = Iterator.template Get<0>();
			EntryStack& Stack = Iterator.template Get<1>();
			Keyed.FindOrAdd(Key).Append(MoveTemp(Stack));
		}

		// Add in OtherArray's count.
		Count += OtherArray.Count;

		// Everything stolen from OtherArray. Reset it.
		OtherArray.Head = nullptr;
		OtherArray.Tail = nullptr;
		OtherArray.Keyed.Reset();
		OtherArray.Count = 0;
	}

	// Removes the last added task with the given key.
	// Returns true if the task with the given key was removed, or false if
	// there are no remaining tasks with the given key.
	bool DeleteKey(KeyType Key)
	{
		if (EntryStack* Stack = Keyed.Find(Key); Stack && !Stack->IsEmpty())
		{
			Release(Stack->Pop(EAllowShrinking::No));

			if (Stack->IsEmpty())
			{
				Keyed.Remove(Key);
			}
			return true;
		}

		return false;
	}
	
	// Removes all the tasks with the given key.
	// Returns true if a task with the given key was removed, or false if
	// there are no remaining tasks with the given key.
	bool DeleteAllMatchingKeys(KeyType Key)
	{
		if (EntryStack* Stack = Keyed.Find(Key))
		{
			while (!Stack->IsEmpty())
			{
				Release(Stack->Pop(EAllowShrinking::No));
			}

			Keyed.Remove(Key);
			return true;
		}

		return false;
	}

	// Traverses the tasks from least recently added to most recently added,
	// calling Callback with each task, and removing each from the array.
	// Callback is a function-like type with the signature: void(TASK_TYPE&)
	template<typename CallbackType>
	void RemoveEachForward(CallbackType&& Callback)
	{
		while (FEntry* Entry = Head)
		{
			Callback(Entry->Task());
			Head = Entry->Next;
			Pool.ReturnTask(Entry);
		}
		Head = nullptr;
		Tail = nullptr;
		Keyed.Empty();
		Count = 0;
	}

	// Traverses the tasks from most recently added to least recently added,
	// calling Callback with each task, and removing each from the array.
	// Callback is a function-like type with the signature: void(TASK_TYPE&)
	template<typename CallbackType>
	void RemoveEachBackward(CallbackType&& Callback)
	{
		while (FEntry* Entry = Tail)
		{
			Callback(Entry->Task());
			Tail = Entry->Prev;
			Pool.ReturnTask(Entry);
		}
		Head = nullptr;
		Tail = nullptr;
		Keyed.Empty();
		Count = 0;
	}

	// Returns the total number of tasks held by the array.
	size_t Num() const
	{
		return Count;
	}

	// Returns true if there are no tasks held by the array.
	bool IsEmpty() const
	{
		return Count == 0;
	}

private:
	// An ordered vector of pointers to entries in the linked list.
	using EntryStack = TArray<FEntry*, TInlineAllocator<8>>;

	// Unlinks Entry and releases it back to the pool.
	// Also decrements the count.
	void Release(FEntry* Entry)
	{
		Entry->Unlink(Head, Tail);
		Pool.ReturnTask(Entry);
		Count--;
	}

	// The task pool. Holds the underlying allocator.
	FPool& Pool;

	// The doubly-linked list of tasks held by this array.
	FEntry* Head = nullptr;
	FEntry* Tail = nullptr;

	// A map of keyed tasks keys to their ordered task entries in the linked list.
	TMap<KeyType, EntryStack> Keyed;

	// Total number of tasks held by this array.
	size_t Count = 0;
};

} // namespace AutoRTFM

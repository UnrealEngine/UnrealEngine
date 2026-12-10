// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Templates/UnrealTemplate.h"
#include <atomic>
#include <type_traits>

// WARNING: This queue is planned for deprecation in favor of TSpscQueue or TMpscQueue

/**
 * Enumerates concurrent queue modes.
 */
enum class EQueueMode
{
	/** Multiple-producers, single-consumer queue. */
	Mpsc,

	/** Single-producer, single-consumer queue. */
	Spsc,

	/** Single-threaded - no guarantees of concurrent safety. */
	SingleThreaded,
};


/**
 * Template for queues.
 *
 * This template implements an unbounded non-intrusive queue using a lock-free linked
 * list that stores copies of the queued items. The template can operate in three modes:
 * Multiple-producers single-consumer (MPSC), Single-producer single-consumer (SPSC), and Single-threaded.
 *
 * The queue is thread-safe in both MPSC and SPSC modes. Enqueue() publishes each node with a sequentially
 * consistent atomic exchange that Dequeue() pairs with an acquire load, so the consumer always sees fully
 * constructed items. In multiple-producers scenarios, Enqueue() also claims the head with an atomic exchange.
 *
 * The queue is not thread-safe in single-threaded mode, as the name suggests. It performs no atomic operations
 * in that mode, so it can be used inside AutoRTFM transactions.
 *
 * @param T The type of items stored in the queue.
 * @param Mode The queue mode (single-producer, single-consumer by default).
 * @todo gmp: Implement node pooling.
 */
template<typename T, EQueueMode Mode = EQueueMode::Spsc>
class TQueue
{
public:
	using FElementType = T;

	/** Default constructor. */
	[[nodiscard]] TQueue()
	{
		Head = Tail = new TNode();
	}

	/** Destructor. */
	~TQueue()
	{
		while (Tail != nullptr)
		{
			TNode* Node = Tail;
			Tail = Tail->NextNode.load(std::memory_order_relaxed);

			delete Node;
		}
	}

	UE_NONCOPYABLE(TQueue);

	/**
	 * Removes and returns the item from the tail of the queue.
	 *
	 * @param OutValue Will hold the returned value.
	 * @return true if a value was returned, false if the queue was empty.
	 * @note To be called only from consumer thread.
	 * @see Empty, Enqueue, IsEmpty, Peek, Pop
	 */
	bool Dequeue(FElementType& OutItem)
	{
		TNode* Popped = Tail->NextNode.load(LoadOrder);

		if (Popped == nullptr)
		{
			return false;
		}

		OutItem = MoveTemp(Popped->Item);

		TNode* OldTail = Tail;
		Tail = Popped;
		Tail->Item = FElementType();
		delete OldTail;

		return true;
	}

	/**
	 * Empty the queue, discarding all items.
	 *
	 * @note To be called only from consumer thread.
	 * @see Dequeue, IsEmpty, Peek, Pop
	 */
	void Empty()
	{
		while (Pop());
	}

	/**
	 * Adds an item to the head of the queue.
	 *
	 * @param Item The item to add.
	 * @return true if the item was added, false otherwise.
	 * @note To be called only from producer thread(s).
	 * @see Dequeue, Pop
	 */
	bool Enqueue(const FElementType& Item)
	{
		TNode* NewNode = new TNode(Item);

		if (NewNode == nullptr)
		{
			return false;
		}

		EnqueueNode(NewNode);

		return true;
	}

	/**
	 * Adds an item to the head of the queue.
	 *
	 * @param Item The item to add.
	 * @return true if the item was added, false otherwise.
	 * @note To be called only from producer thread(s).
	 * @see Dequeue, Pop
	 */
	bool Enqueue(FElementType&& Item)
	{
		TNode* NewNode = new TNode(MoveTemp(Item));

		if (NewNode == nullptr)
		{
			return false;
		}

		EnqueueNode(NewNode);

		return true;
	}

	/**
	 * Checks whether the queue is empty.
	 *
	 * @return true if the queue is empty, false otherwise.
	 * @note To be called only from consumer thread.
	 * @see Dequeue, Empty, Peek, Pop
	 */
	[[nodiscard]] bool IsEmpty() const
	{
		return (Tail->NextNode.load(LoadOrder) == nullptr);
	}

	/**
	 * Peeks at the queue's tail item without removing it.
	 *
	 * @param OutItem Will hold the peeked at item.
	 * @return true if an item was returned, false if the queue was empty.
	 * @note To be called only from consumer thread.
	 * @see Dequeue, Empty, IsEmpty, Pop
	 */
	bool Peek(FElementType& OutItem) const
	{
		TNode* Next = Tail->NextNode.load(LoadOrder);

		if (Next == nullptr)
		{
			return false;
		}

		OutItem = Next->Item;

		return true;
	}

	/**
	 * Peek at the queue's tail item without removing it.
	 *
	 * This version of Peek allows peeking at a queue of items that do not allow
	 * copying, such as TUniquePtr.
	 *
	 * @return Pointer to the item, or nullptr if queue is empty
	 */
	[[nodiscard]] FElementType* Peek()
	{
		TNode* Next = Tail->NextNode.load(LoadOrder);

		if (Next == nullptr)
		{
			return nullptr;
		}

		return &Next->Item;
	}

	[[nodiscard]] UE_FORCEINLINE_HINT const FElementType* Peek() const
	{
		return const_cast<TQueue*>(this)->Peek();
	}

	/**
	 * Removes the item from the tail of the queue.
	 *
	 * @return true if a value was removed, false if the queue was empty.
	 * @note To be called only from consumer thread.
	 * @see Dequeue, Empty, Enqueue, IsEmpty, Peek
	 */
	bool Pop()
	{
		TNode* Popped = Tail->NextNode.load(LoadOrder);

		if (Popped == nullptr)
		{
			return false;
		}

		TNode* OldTail = Tail;
		Tail = Popped;
		Tail->Item = FElementType();
		delete OldTail;

		return true;
	}

private:

	/** The consumer acquires the nodes published by EnqueueNode(); single-threaded mode needs no ordering. */
	static constexpr std::memory_order LoadOrder = Mode == EQueueMode::SingleThreaded ? std::memory_order_relaxed : std::memory_order_acquire;

	struct TNode;

	/** Plain pointer exposing the subset of the std::atomic interface used here, for single-threaded mode. */
	struct FPlainNodePtr
	{
		FPlainNodePtr(TNode* InPtr = nullptr) : Ptr(InPtr) {}
		TNode* load(std::memory_order) const { return Ptr; }
		void store(TNode* InPtr, std::memory_order) { Ptr = InPtr; }
		TNode* operator=(TNode* InPtr) { return Ptr = InPtr; }

		TNode* Ptr;
	};

	using FNodePtr = std::conditional_t<Mode == EQueueMode::SingleThreaded, FPlainNodePtr, std::atomic<TNode*>>;

	/** Structure for the internal linked list. */
	struct TNode
	{
		/** Holds a pointer to the next node in the list. */
		FNodePtr NextNode = nullptr;

		/** Holds the node's item. */
		FElementType Item;

		/** Default constructor. */
		[[nodiscard]] TNode() = default;

		/** Creates and initializes a new node. */
		[[nodiscard]] explicit TNode(const FElementType& InItem)
			: Item(InItem)
		{
		}

		/** Creates and initializes a new node. */
		[[nodiscard]] explicit TNode(FElementType&& InItem)
			: Item(MoveTemp(InItem))
		{
		}
	};

	/** Links a new node at the head of the list and publishes it to the consumer. */
	void EnqueueNode(TNode* NewNode)
	{
		TNode* OldHead;

		if constexpr (Mode == EQueueMode::Mpsc)
		{
			// acquire: OldHead may have been constructed by another producer, and we write to OldHead->NextNode below
			OldHead = Head.exchange(NewNode, std::memory_order_acq_rel);
		}
		else
		{
			OldHead = Head.load(std::memory_order_relaxed);
			Head.store(NewNode, std::memory_order_relaxed);
		}

		if constexpr (Mode == EQueueMode::SingleThreaded)
		{
			OldHead->NextNode.store(NewNode, std::memory_order_relaxed);
		}
		else
		{
			// A full barrier rather than a release store, so that loads following Enqueue() can't be reordered before the
			// node is published (e.g. a producer checking whether the consumer is waiting after enqueuing).
			OldHead->NextNode.exchange(NewNode, std::memory_order_seq_cst);
		}
	}

	/** Holds a pointer to the head of the list. */
	alignas(16) FNodePtr Head;

	/** Holds a pointer to the tail of the list. */
	TNode* Tail;
};

#if UE_ENABLE_INCLUDE_ORDER_DEPRECATED_IN_6_0
#include "HAL/PlatformAtomics.h"
#include "HAL/PlatformMisc.h"
#endif

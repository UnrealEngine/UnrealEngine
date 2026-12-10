// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if UE_AUTORTFM

#include "Allocator.h"
#include "Interval.h"
#include "Utils.h"

#include <algorithm>
#include <new>

namespace AutoRTFM
{

// An insert-only B+ tree of disjoint half-open intervals. Touching intervals may
// be stored separately. The caches are accelerators, never substitutes for the tree.
struct AUTORTFM_INTERNAL FMemoryTracker final
{
private:
	static constexpr uint32_t LeafCapacity = 15;
	static constexpr uint32_t InnerCapacity = 15;
	static constexpr uint32_t InsertCacheCapacity = 8;
	static constexpr uint32_t QueryCacheCapacity = 4;
	static constexpr size_t TargetFootprint = sizeof(uintptr_t) * 8 + sizeof(uint32_t) * 2;
	static constexpr uint32_t NodeSize = 256;
	static constexpr size_t NodeAlignment = NodeSize;
	static constexpr uint32_t InitialChunkCapacity = 4;
	static constexpr uint32_t MaxChunkCapacity = 65536 / NodeSize;
	static constexpr size_t MinRebuildMergeCount = 32;
	static constexpr size_t RebuildMergeRatio = 4;

	struct FInner;

	struct FNode
	{
		// The parent pointer is aligned to NodeAlignment. Bit 0 marks a leaf,
		// and bits 1 through 4 store the entry count.
		static constexpr uintptr_t LeafBit = 1;
		static constexpr unsigned CountShift = 1;
		static constexpr uint32_t MaxCount = 0xF;
		static constexpr uintptr_t CountMask = uintptr_t{MaxCount} << CountShift;
		static constexpr uintptr_t HeaderMask = LeafBit | CountMask;
		static_assert(LeafCapacity <= MaxCount && InnerCapacity <= MaxCount);
		static_assert(NodeAlignment > HeaderMask && (NodeAlignment & (NodeAlignment - 1)) == 0);

		explicit FNode(bool bIsLeaf) : ParentAndHeader(bIsLeaf ? LeafBit : 0) {}

		bool IsLeaf() const { return (ParentAndHeader & LeafBit) != 0; }

		uint32_t Count() const { return static_cast<uint32_t>((ParentAndHeader & CountMask) >> CountShift); }
		void SetCount(uint32_t NewCount)
		{
			AUTORTFM_ASSERT_DEBUG(NewCount <= MaxCount);
			ParentAndHeader = (ParentAndHeader & ~CountMask) | (static_cast<uintptr_t>(NewCount) << CountShift);
		}
		uint32_t GetAndIncrementCount()
		{
			const uint32_t Old = Count();
			SetCount(Old + 1);
			return Old;
		}

		FInner* Parent() const { return reinterpret_cast<FInner*>(ParentAndHeader & ~HeaderMask); }
		void SetParent(FInner* NewParent)
		{
			AUTORTFM_ASSERT_DEBUG((reinterpret_cast<uintptr_t>(NewParent) & HeaderMask) == 0);
			ParentAndHeader = reinterpret_cast<uintptr_t>(NewParent) | (ParentAndHeader & HeaderMask);
		}

	private:
		uintptr_t ParentAndHeader;
	};

	struct FLeaf : FNode
	{
		FLeaf() : FNode(true) {}

		FInterval Get(uint32_t Index) const { return {Starts[Index], Ends[Index]}; }

		FLeaf* Next = nullptr;
		uintptr_t Starts[LeafCapacity];
		uintptr_t Ends[LeafCapacity];
	};

	struct FInner : FNode
	{
		FInner() : FNode(false) {}

		// Keys[I] for I > 0 is the first address in Children[I]'s subtree and stays fixed for that child.
		// Descent ignores Keys[0], so FirstLeaf also covers addresses below FirstLeaf->Starts[0];
		// BuildInnerLevels stores each subtree's first address in Keys[0] while linking levels.
		uintptr_t Keys[InnerCapacity];
		FNode* Children[InnerCapacity];
	};

	static_assert(sizeof(FLeaf) <= NodeSize && sizeof(FInner) <= NodeSize);

	struct FCaches
	{
		FLeaf* Insert[InsertCacheCapacity] = {};
		// Stored intervals only grow or move across splits, never shrink, so any cached copy remains contained.
		FInterval Query[QueryCacheCapacity] = {};
		uint32_t QueryCount = 0;
	};

	struct FChunk
	{
		FChunk* Prev;
		uint32_t Capacity;
		uint32_t Used = 0;
	};

	struct FInitialChunk : FChunk
	{
		FCaches Caches;
	};

	struct FTree
	{
		FNode* Root = nullptr;
		FLeaf* FirstLeaf = nullptr;
		FChunk* Chunk = nullptr;
		FCaches* Caches = nullptr;
		uintptr_t BoundsStart = 0;
		uintptr_t BoundsEnd = 0;
		size_t NumIntervals = 0;
	};

public:
	FMemoryTracker() = default;
	~FMemoryTracker() { FreeChunks(); }

	FMemoryTracker(const FMemoryTracker&) = delete;
	FMemoryTracker& operator=(const FMemoryTracker&) = delete;

	// Returns false on overlap. An empty interval adds no bytes.
	bool Insert(const void* Address, size_t Size)
	{
		return Insert(FInterval{Address, Size});
	}

	// Returns true if the query overlaps any stored interval.
	UE_AUTORTFM_FORCEINLINE bool Contains(const void* Address, size_t Size) const
	{
		return !IsEmpty() && Query(Address, Size);
	}

	bool IsEmpty() const { return Tree.Root == nullptr; }

	// Clears all intervals, retaining the initial chunk and cache block when no further chunks were allocated.
	void Reset()
	{
		// An empty tree already has reset metadata and, if retained, an unused initial chunk and empty caches.
		if (AUTORTFM_LIKELY(IsEmpty()))
		{
			return;
		}
		if (!Tree.Chunk->Prev)
		{
			FChunk* Chunk = Tree.Chunk;
			FCaches* Caches = Tree.Caches;
			Chunk->Used = 0;
			std::fill_n(Caches->Insert, InsertCacheCapacity, nullptr);
			// Only the first QueryCount entries are live; leave the interval payloads alone.
			Caches->QueryCount = 0;
			Tree = {};
			Tree.Chunk = Chunk;
			Tree.Caches = Caches;
		}
		else
		{
			FreeChunks();
			Tree = {};
		}
	}

	// Inserts the source intervals in address order. Like Insert, rejects a
	// whole interval on overlap rather than adding just its uncovered bytes.
	UE_AUTORTFM_FORCENOINLINE void Merge(const FMemoryTracker& Other)
	{
		if (this == &Other || Other.IsEmpty())
		{
			return;
		}
		FIterator It = Other.begin();
		if (IsEmpty())
		{
			Insert(*It);
			++It;
		}

		FLeaf* Cursor = Tree.FirstLeaf;
		bool bRejected = false;
		for (; It != Other.end(); ++It)
		{
			const FInterval Interval = *It;
			if (!IsLeafFor(Cursor, Interval.Start))
			{
				Cursor = Cursor->Next && IsLeafFor(Cursor->Next, Interval.Start) ? Cursor->Next : FindLeaf(Interval.Start);
			}
			FInterval Stored;
			if (FLeaf* Holder = InsertIntoLeaf(Cursor, Interval, Stored))
			{
				Cursor = Holder;
			}
			else
			{
				bRejected = true;
			}
		}
		Tree.BoundsStart = Tree.FirstLeaf->Starts[0];
		Tree.BoundsEnd = std::max(Tree.BoundsEnd, Other.Tree.BoundsEnd);
		// On rejection the source's upper bound need not have been inserted.
		if (AUTORTFM_UNLIKELY(bRejected))
		{
			const FLeaf* Last = FindLeaf(Tree.BoundsEnd);
			Tree.BoundsEnd = Last->Ends[Last->Count() - 1];
		}
		PushInsertCache(Cursor);
	}

	// Merges Other with the same overlap rules as Merge, then resets Other.
	// It can reuse Other's tree or rebuild the combined tree.
	UE_AUTORTFM_FORCENOINLINE void MergeAndReset(FMemoryTracker& Other)
	{
		if (this == &Other)
		{
			Reset();
			return;
		}
		if (Other.IsEmpty())
		{
			return;
		}

		const size_t Smaller = std::min(Tree.NumIntervals, Other.Tree.NumIntervals);
		const size_t Larger = std::max(Tree.NumIntervals, Other.Tree.NumIntervals);
		if (Smaller >= MinRebuildMergeCount && Smaller >= (Larger - 1) / RebuildMergeRatio + 1)
		{
			if (!MergeByRebuild(Other))
			{
				Merge(Other);
			}
		}
		else
		{
			// Swapping is only equivalent to Merge for disjoint contents. Avoid
			// scanning when the bounds already prove disjointness.
			if (Tree.NumIntervals < Other.Tree.NumIntervals && (IsEmpty() || !Overlaps(Other)))
			{
				std::swap(Tree, Other.Tree);
			}
			Merge(Other);
		}
		Other.Reset();
	}

	struct FIterator
	{
		FInterval operator*() const { return Leaf->Get(Index); }

		FIterator& operator++()
		{
			if (++Index == Leaf->Count())
			{
				Leaf = Leaf->Next;
				Index = 0;
			}
			return *this;
		}

		bool operator==(const FIterator& Other) const = default;

	private:
		friend struct FMemoryTracker;
		explicit FIterator(const FLeaf* Leaf) : Leaf(Leaf) {}
		const FLeaf* Leaf;
		uint32_t Index = 0;
	};

	FIterator begin() const { return FIterator(Tree.FirstLeaf); }
	FIterator end() const { return FIterator(nullptr); }

	// Checks both tree order and the leaf chain, as well as bounds and cache ownership.
	bool IsStructureValid() const
	{
		if (IsEmpty())
		{
			if (Tree.FirstLeaf || Tree.NumIntervals || Tree.BoundsStart || Tree.BoundsEnd)
			{
				return false;
			}
			const FChunk* Chunk = Tree.Chunk;
			if (!Chunk)
			{
				return !Tree.Caches;
			}
			if (Chunk->Prev || Chunk->Capacity != InitialChunkCapacity || Chunk->Used)
			{
				return false;
			}
			const FCaches* Caches = Tree.Caches;
			return Caches == &static_cast<const FInitialChunk*>(Chunk)->Caches && !Caches->QueryCount &&
				std::all_of(Caches->Insert, Caches->Insert + InsertCacheCapacity,
					[](const FLeaf* Cached) { return Cached == nullptr; });
		}
		if (!Tree.Chunk || !Tree.Caches || !Tree.FirstLeaf)
		{
			return false;
		}
		const FLeaf* Prev = nullptr;
		size_t Count = 0;
		uint32_t LeafDepth = 0;
		if (!ValidateNode(Tree.Root, nullptr, 1, LeafDepth, Prev, Count) || !Prev || Prev->Next ||
			Count != Tree.NumIntervals || Tree.BoundsStart != Tree.FirstLeaf->Starts[0] || Tree.BoundsEnd != Prev->Ends[Prev->Count() - 1])
		{
			return false;
		}
		for (const FLeaf* Cached : Tree.Caches->Insert)
		{
			if (Cached && Cached != FindLeaf(Cached->Starts[0]))
			{
				return false;
			}
		}
		if (Tree.Caches->QueryCount > QueryCacheCapacity)
		{
			return false;
		}
		for (uint32_t I = 0; I < Tree.Caches->QueryCount; ++I)
		{
			const FInterval Cached = Tree.Caches->Query[I];
			const FLeaf* Leaf = FindLeaf(Cached.Start);
			const uint32_t Pos = UpperBound(Leaf->Starts, 0, Leaf->Count(), Cached.Start);
			if (!Pos || Cached.Start >= Cached.End || Leaf->Ends[Pos - 1] < Cached.End)
			{
				return false;
			}
		}
		return true;
	}

private:
	FTree Tree;
	// Keep sizeof(FMemoryTracker) at 72 bytes so hot field offsets after it in FTransaction do not shift.
	[[maybe_unused]] std::byte LayoutPadding[TargetFootprint - sizeof(FTree)];

	static constexpr size_t ChunkHeaderSize(uint32_t Capacity)
	{
		return AlignUp(Capacity == InitialChunkCapacity ? sizeof(FInitialChunk) : sizeof(FChunk), NodeAlignment);
	}

	void FreeChunks()
	{
		while (FChunk* Chunk = Tree.Chunk)
		{
			Tree.Chunk = Chunk->Prev;
			FAllocator::Free(Chunk, ChunkHeaderSize(Chunk->Capacity) + Chunk->Capacity * NodeSize);
		}
	}

	UE_AUTORTFM_FORCENOINLINE void Grow()
	{
		if (!Tree.Chunk)
		{
			auto* Initial = new (FAllocator::Allocate(ChunkHeaderSize(InitialChunkCapacity) + InitialChunkCapacity * NodeSize, NodeAlignment))
				FInitialChunk{{nullptr, InitialChunkCapacity}, {}};
			Tree.Chunk = Initial;
			Tree.Caches = &Initial->Caches;
		}
		else
		{
			const uint32_t Capacity = std::min(Tree.Chunk->Capacity * 2, MaxChunkCapacity);
			Tree.Chunk = new (FAllocator::Allocate(ChunkHeaderSize(Capacity) + Capacity * NodeSize, NodeAlignment)) FChunk{Tree.Chunk, Capacity};
		}
	}

	template <typename T>
	T* MakeNode()
	{
		static_assert(alignof(T) <= NodeAlignment && NodeSize % NodeAlignment == 0);
		if (AUTORTFM_UNLIKELY(!Tree.Chunk || Tree.Chunk->Used == Tree.Chunk->Capacity))
		{
			Grow();
		}
		FChunk* Chunk = Tree.Chunk;
		return new (reinterpret_cast<std::byte*>(Chunk) + ChunkHeaderSize(Chunk->Capacity) + NodeSize * Chunk->Used++) T;
	}

	static UE_AUTORTFM_FORCEINLINE uint32_t UpperBound(const uintptr_t* Starts, uint32_t Lo, uint32_t Hi, uintptr_t Start)
	{
		while (Lo < Hi)
		{
			const uint32_t Mid = (Lo + Hi) / 2;
			if (Start < Starts[Mid])
			{
				Hi = Mid;
			}
			else
			{
				Lo = Mid + 1;
			}
		}
		return Lo;
	}

	FLeaf* FindLeaf(uintptr_t Start) const
	{
		FNode* Node = Tree.Root;
		while (!Node->IsLeaf())
		{
			const FInner* Inner = static_cast<const FInner*>(Node);
			Node = Inner->Children[UpperBound(Inner->Keys, 1, Inner->Count(), Start) - 1];
		}
		return static_cast<FLeaf*>(Node);
	}

	UE_AUTORTFM_FORCEINLINE bool IsLeafFor(const FLeaf* Leaf, uintptr_t Start) const
	{
		return (Leaf == Tree.FirstLeaf || Leaf->Starts[0] <= Start) && (!Leaf->Next || Start < Leaf->Next->Starts[0]);
	}

	void PushInsertCache(FLeaf* Leaf)
	{
		for (FLeaf*& Entry : Tree.Caches->Insert)
		{
			if (Entry == Leaf)
			{
				break;
			}
			std::swap(Entry, Leaf);
			if (!Leaf)
			{
				break;
			}
		}
	}

	void PushQueryCache(FInterval Interval, uint32_t Index = QueryCacheCapacity - 1) const
	{
		FCaches& Caches = *Tree.Caches;
		Index = std::min(Index, Caches.QueryCount);
		for (uint32_t I = Index; I > 0; --I)
		{
			Caches.Query[I] = Caches.Query[I - 1];
		}
		Caches.Query[0] = Interval;
		Caches.QueryCount = std::max(Caches.QueryCount, Index + 1);
	}

	static bool Overlap(FInterval A, FInterval B)
	{
		return A.Start < B.End && B.Start < A.End;
	}

	bool InBounds(FInterval Interval) const
	{
		return Interval.Start < Tree.BoundsEnd && Tree.BoundsStart < Interval.End;
	}

	bool FindOverlap(FInterval Interval, FInterval& Stored) const
	{
		// Descent selects the leaf containing the predecessor, if there is one.
		// The successor may be in the next leaf.
		const FLeaf* Leaf = FindLeaf(Interval.Start);
		const uint32_t LeafCount = Leaf->Count();
		const uint32_t Pos = UpperBound(Leaf->Starts, 0, LeafCount, Interval.Start);
		if (Pos && Interval.Start < Leaf->Ends[Pos - 1])
		{
			Stored = Leaf->Get(Pos - 1);
			return true;
		}
		if (Pos == LeafCount)
		{
			Leaf = Leaf->Next;
			if (!Leaf)
			{
				return false;
			}
			if (Leaf->Starts[0] < Interval.End)
			{
				Stored = Leaf->Get(0);
				return true;
			}
		}
		else if (Leaf->Starts[Pos] < Interval.End)
		{
			Stored = Leaf->Get(Pos);
			return true;
		}
		return false;
	}

	UE_AUTORTFM_FORCENOINLINE bool Query(const void* Address, size_t Size) const
	{
		const FInterval Interval{Address, Size};
		if (AUTORTFM_UNLIKELY(Interval.Start >= Interval.End) || !InBounds(Interval))
		{
			return false;
		}
		const FCaches& Caches = *Tree.Caches;
		for (uint32_t I = 0; I < Caches.QueryCount; ++I)
		{
			const FInterval Cached = Caches.Query[I];
			if (Overlap(Interval, Cached))
			{
				if (I)
				{
					PushQueryCache(Cached, I);
				}
				return true;
			}
		}
		FInterval Stored;
		if (FindOverlap(Interval, Stored))
		{
			PushQueryCache(Stored);
			return true;
		}
		return false;
	}

	bool Overlaps(const FMemoryTracker& Other) const
	{
		if (Other.InBounds({Tree.BoundsStart, Tree.BoundsEnd}))
		{
			for (FInterval Interval : *this)
			{
				FInterval Stored;
				if (Other.InBounds(Interval) && Other.FindOverlap(Interval, Stored))
				{
					return true;
				}
			}
		}
		return false;
	}

	static void Append(FLeaf* Leaf, FInterval Interval)
	{
		const uint32_t Pos = Leaf->GetAndIncrementCount();
		Leaf->Starts[Pos] = Interval.Start;
		Leaf->Ends[Pos] = Interval.End;
	}

	void InitLeaf(FInterval Interval)
	{
		FLeaf* Leaf = MakeNode<FLeaf>();
		Append(Leaf, Interval);
		Tree.Root = Tree.FirstLeaf = Leaf;
		Tree.BoundsStart = Interval.Start;
		Tree.BoundsEnd = Interval.End;
		Tree.NumIntervals = 1;
	}

	UE_AUTORTFM_FORCENOINLINE bool Insert(FInterval Interval)
	{
		if (AUTORTFM_UNLIKELY(Interval.Start >= Interval.End))
		{
			return Interval.Start == Interval.End;
		}
		if (AUTORTFM_UNLIKELY(IsEmpty()))
		{
			InitLeaf(Interval);
			PushInsertCache(Tree.FirstLeaf);
			PushQueryCache(Interval);
			return true;
		}

		FLeaf* Leaf = nullptr;
		for (FLeaf* Cached : Tree.Caches->Insert)
		{
			if (!Cached || IsLeafFor(Cached, Interval.Start))
			{
				Leaf = Cached;
				break;
			}
		}
		if (!Leaf)
		{
			Leaf = FindLeaf(Interval.Start);
		}

		FInterval Stored;
		if (FLeaf* Holder = InsertIntoLeaf(Leaf, Interval, Stored))
		{
			Tree.BoundsStart = std::min(Tree.BoundsStart, Interval.Start);
			Tree.BoundsEnd = std::max(Tree.BoundsEnd, Interval.End);
			PushInsertCache(Holder);
			PushQueryCache(Stored);
			return true;
		}
		return false;
	}

	FLeaf* InsertIntoLeaf(FLeaf* Leaf, FInterval Interval, FInterval& Stored)
	{
		const uint32_t Count = Leaf->Count();
		uint32_t Pos = Interval.Start >= Leaf->Starts[Count - 1] ? Count : UpperBound(Leaf->Starts, 0, Count - 1, Interval.Start);
		const bool bHasSuccessor = Pos < Count || Leaf->Next;
		if ((Pos && Interval.Start < Leaf->Ends[Pos - 1]) ||
			(bHasSuccessor && (Pos < Count ? Leaf->Starts[Pos] : Leaf->Next->Starts[0]) < Interval.End))
		{
			return nullptr;
		}
		if (Pos && Leaf->Ends[Pos - 1] == Interval.Start)
		{
			Leaf->Ends[Pos - 1] = Interval.End;
			Stored = Leaf->Get(Pos - 1);
			return Leaf;
		}
		// Only FirstLeaf may lower Starts[0]. Insert a range touching the next leaf's
		// first interval here (splitting if needed) rather than changing its ancestor key.
		if (Pos < Count && Interval.End == Leaf->Starts[Pos])
		{
			Leaf->Starts[Pos] = Interval.Start;
			Stored = Leaf->Get(Pos);
			return Leaf;
		}

		if (Count == LeafCapacity)
		{
			Leaf = SplitLeaf(Leaf, Pos, Interval);
		}
		else
		{
			InsertAt(Leaf, Pos, Interval);
		}
		++Tree.NumIntervals;
		Stored = Interval;
		return Leaf;
	}

	static void InsertAt(FLeaf* Leaf, uint32_t Pos, FInterval Interval)
	{
		const uint32_t Count = Leaf->Count();
		for (uint32_t I = Count; I > Pos; --I)
		{
			Leaf->Starts[I] = Leaf->Starts[I - 1];
			Leaf->Ends[I] = Leaf->Ends[I - 1];
		}
		Leaf->Starts[Pos] = Interval.Start;
		Leaf->Ends[Pos] = Interval.End;
		Leaf->SetCount(Count + 1);
	}

	UE_AUTORTFM_FORCENOINLINE FLeaf* SplitLeaf(FLeaf* Leaf, uint32_t Pos, FInterval Interval)
	{
		FLeaf* Right = MakeNode<FLeaf>();
		Right->Next = Leaf->Next;
		Leaf->Next = Right;

		FLeaf* Holder = Leaf;
		if (Pos == LeafCapacity)
		{
			Append(Right, Interval);
			Holder = Right;
		}
		else
		{
			constexpr uint32_t Mid = LeafCapacity / 2;
			for (uint32_t I = Mid; I < LeafCapacity; ++I)
			{
				Append(Right, Leaf->Get(I));
			}
			Leaf->SetCount(Mid);
			if (Pos > Mid)
			{
				Holder = Right;
				Pos -= Mid;
			}
			InsertAt(Holder, Pos, Interval);
		}
		InsertSibling(Leaf, Right, Right->Starts[0]);
		return Holder;
	}

	static void SetChild(FInner* Parent, uint32_t Pos, FNode* Child, uintptr_t Key)
	{
		Parent->Children[Pos] = Child;
		Parent->Keys[Pos] = Key;
		Child->SetParent(Parent);
	}

	void InsertSibling(FNode* Left, FNode* Right, uintptr_t Key)
	{
		for (;;)
		{
			FInner* Parent = Left->Parent();
			if (!Parent)
			{
				Parent = MakeNode<FInner>();
				SetChild(Parent, 0, Left, 0);
				SetChild(Parent, 1, Right, Key);
				Parent->SetCount(2);
				Tree.Root = Parent;
				return;
			}

			const uint32_t ParentCount = Parent->Count();
			uint32_t Pos = UpperBound(Parent->Keys, 1, ParentCount, Key);
			AUTORTFM_ASSERT(Parent->Children[Pos - 1] == Left);
			FInner* Split = nullptr;
			FInner* Holder = Parent;
			if (ParentCount == InnerCapacity)
			{
				constexpr uint32_t Mid = InnerCapacity / 2;
				Split = MakeNode<FInner>();
				for (uint32_t I = Mid; I < InnerCapacity; ++I)
				{
					SetChild(Split, Split->GetAndIncrementCount(), Parent->Children[I], Parent->Keys[I]);
				}
				Parent->SetCount(Mid);
				if (Pos > Mid)
				{
					Holder = Split;
					Pos -= Mid;
				}
			}
			const uint32_t HolderCount = Holder->Count();
			for (uint32_t I = HolderCount; I > Pos; --I)
			{
				Holder->Children[I] = Holder->Children[I - 1];
				Holder->Keys[I] = Holder->Keys[I - 1];
			}
			SetChild(Holder, Pos, Right, Key);
			Holder->SetCount(HolderCount + 1);
			if (!Split)
			{
				return;
			}
			Left = Parent;
			Right = Split;
			Key = Split->Keys[0];
		}
	}

	// Builds one level at a time. At unfinished inner levels, the parent link
	// temporarily points to the next node on the same level.
	void BuildInnerLevels()
	{
		FNode* Level = Tree.FirstLeaf;
		while (Level->IsLeaf() ? static_cast<FLeaf*>(Level)->Next != nullptr : Level->Parent() != nullptr)
		{
			FInner* First = nullptr;
			FInner* Tail = nullptr;
			for (FNode* Node = Level; Node;)
			{
				if (!Tail || Tail->Count() == InnerCapacity)
				{
					FInner* Next = MakeNode<FInner>();
					if (Tail)
					{
						Tail->SetParent(Next);
					}
					else
					{
						First = Next;
					}
					Tail = Next;
				}
				FNode* Next;
				uintptr_t Key;
				if (Node->IsLeaf())
				{
					FLeaf* Leaf = static_cast<FLeaf*>(Node);
					Next = Leaf->Next;
					Key = Leaf->Starts[0];
				}
				else
				{
					Next = Node->Parent();
					Key = static_cast<FInner*>(Node)->Keys[0];
				}
				SetChild(Tail, Tail->GetAndIncrementCount(), Node, Key);
				Node = Next;
			}
			Level = First;
		}
		Tree.Root = Level;
	}

	bool MergeByRebuild(const FMemoryTracker& Other)
	{
		FMemoryTracker Merged;
		FLeaf* Tail = nullptr;
		FIterator A = begin();
		FIterator B = Other.begin();
		while (A != end() || B != Other.end())
		{
			FIterator& Next = B == Other.end() || (A != end() && (*A).Start <= (*B).Start) ? A : B;
			const FInterval Interval = *Next;
			++Next;
			if (Tail)
			{
				uintptr_t& LastEnd = Tail->Ends[Tail->Count() - 1];
				if (LastEnd > Interval.Start)
				{
					return false;
				}
				if (LastEnd == Interval.Start)
				{
					LastEnd = Interval.End;
					continue;
				}
			}
			if (!Tail || Tail->Count() == LeafCapacity)
			{
				FLeaf* Leaf = Merged.MakeNode<FLeaf>();
				if (Tail)
				{
					Tail->Next = Leaf;
				}
				else
				{
					Merged.Tree.FirstLeaf = Leaf;
				}
				Tail = Leaf;
			}
			Append(Tail, Interval);
			++Merged.Tree.NumIntervals;
		}
		Merged.BuildInnerLevels();
		Merged.Tree.BoundsStart = Merged.Tree.FirstLeaf->Starts[0];
		Merged.Tree.BoundsEnd = Tail->Ends[Tail->Count() - 1];
		Merged.PushInsertCache(Tail);
		std::swap(Tree, Merged.Tree);
		return true;
	}

	bool ValidateNode(const FNode* Node, const FInner* Parent, uint32_t Depth, uint32_t& LeafDepth,
		const FLeaf*& Prev, size_t& Count) const
	{
		if (!Node || Node->Parent() != Parent || !Node->Count() || Depth > sizeof(size_t) * 8)
		{
			return false;
		}
		if (Node->IsLeaf())
		{
			const FLeaf* Leaf = static_cast<const FLeaf*>(Node);
			const uint32_t LeafCount = Leaf->Count();
			if (LeafCount > LeafCapacity || (LeafDepth && LeafDepth != Depth) ||
				(Prev ? Prev->Next != Leaf || Prev->Ends[Prev->Count() - 1] > Leaf->Starts[0] : Leaf != Tree.FirstLeaf))
			{
				return false;
			}
			for (uint32_t I = 0; I < LeafCount; ++I)
			{
				if (Leaf->Starts[I] >= Leaf->Ends[I] || (I && Leaf->Ends[I - 1] > Leaf->Starts[I]))
				{
					return false;
				}
			}
			LeafDepth = Depth;
			Count += LeafCount;
			Prev = Leaf;
			return true;
		}
		const FInner* Inner = static_cast<const FInner*>(Node);
		const uint32_t InnerCount = Inner->Count();
		if (InnerCount > InnerCapacity || (!Parent && InnerCount < 2))
		{
			return false;
		}
		for (uint32_t I = 0; I < InnerCount; ++I)
		{
			const FLeaf* Before = Prev;
			if (!ValidateNode(Inner->Children[I], Inner, Depth + 1, LeafDepth, Prev, Count) ||
				(I && Inner->Keys[I] != Before->Next->Starts[0]))
			{
				return false;
			}
		}
		return true;
	}
};

}  // namespace AutoRTFM

#endif  // UE_AUTORTFM

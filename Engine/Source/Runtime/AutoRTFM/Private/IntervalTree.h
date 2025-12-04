// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "ExternAPI.h"
#include "ContainerValidation.h"
#include "Stack.h"
#include "Utils.h"
#include <cstring>

namespace AutoRTFM
{

struct AUTORTFM_DISABLE_NO_SANITIZE FIntervalTree final
{
private:
	using NodeIndex = uint32_t;
	static constexpr NodeIndex InvalidNode = UINT32_MAX;

public:
	struct FRange final
	{
		FRange(const void* const Address, const size_t Size) :
			Start(reinterpret_cast<uintptr_t>(Address)), End(reinterpret_cast<uintptr_t>(Address) + Size) {}

		uintptr_t Start;
		uintptr_t End;
	};

	FIntervalTree() = default;

	FIntervalTree(const FIntervalTree&) = delete;
	FIntervalTree& operator=(const FIntervalTree&) = delete;

	UE_AUTORTFM_FORCENOINLINE bool Insert(const void* const Address, const size_t Size)
	{        
		FRange NewRange(Address, Size);
		return Insert(std::move(NewRange));
	}

	UE_AUTORTFM_FORCENOINLINE bool Contains(const void* const Address, const size_t Size) const
	{
		const FRange NewRange(Address, Size);

		if (AUTORTFM_UNLIKELY(InvalidNode == Root))
		{
			return false;
		}

		NodeIndex Current = Root;

		do
		{
			const FRange Range = Nodes.Ranges[Current];

			// This check does not need to prove that NewRange is entirely
			// enclosed within Range, because if any byte of NewRange was in the
			// original Range then it **must** already have been new memory.
			if ((NewRange.Start < Range.End) && (Range.Start < NewRange.End))
			{
				return true;
			}

			const NodeIndex* Next = (NewRange.Start < Range.End) ? Nodes.Lefts : Nodes.Rights;
			Current = Next[Current];
		} while (InvalidNode != Current);

		return false;
	}

	bool IsEmpty() const
	{
		return InvalidNode == Root;
	}

	void Reset()
	{
		Root = InvalidNode;
		Nodes.Reset();
	}

	void Merge(const FIntervalTree& Other)
	{
		if (Other.IsEmpty())
		{
			return;
		}

		TStack<NodeIndex, 32, EContainerValidation::Disabled> ToProcess;

		ToProcess.Push(Other.Root);

		do
		{
			const NodeIndex Current = ToProcess.Back();
			ToProcess.Pop();

			FRange Range = Other.Nodes.Ranges[Current];

			Insert(std::move(Range));

			const NodeIndex Left = Other.Nodes.Lefts[Current];
			const NodeIndex Right = Other.Nodes.Rights[Current];

			if (InvalidNode != Left)
			{
				ToProcess.Push(Left);
			}

			if (InvalidNode != Right)
			{
				ToProcess.Push(Right);
			}
		} while (!ToProcess.IsEmpty());
	}

	// A forward iterator of the FIntervalTree
	struct FIterator
	{
		FIterator(const FIterator&) = default;
		FIterator& operator=(const FIterator&) = default;
 
		FRange operator*() const
		{
			return Tree->Nodes.Ranges[Node];
		}

		FIterator& operator++()
		{
			Node = Tree->Next(Node);
			return *this;
		}

		bool operator == (const FIterator& Other) const = default;
		bool operator != (const FIterator& Other) const = default;

	private:
		friend struct FIntervalTree;
		FIterator(FIntervalTree const* Tree, NodeIndex Node) : Tree{Tree}, Node{Node} {}
		FIntervalTree const* Tree = nullptr;
		NodeIndex Node = InvalidNode;
	};

	// Returns an iterator to the first interval in the tree
	FIterator begin() const
	{
		return FIterator(this, Root == InvalidNode ? InvalidNode : LeftMostDescendant(Root));
	}

	// Returns an end iterator for the tree
	FIterator end() const
	{
		return FIterator(this, InvalidNode);
	}

private:
	friend struct FIterator;

	enum EColor : bool
	{
		Red = false,
		Black = true
	};

	struct FNode final
	{
		FRange Range;
		NodeIndex Left = InvalidNode;
		NodeIndex Right = InvalidNode;
		NodeIndex Parent = InvalidNode;
		EColor Color;
	};

	// A list of FNodes, stored as a structure-of-arrays.
	struct FNodes final
	{
		using ColorWord = uint64_t;
		using RangeType = decltype(FNode::Range);
		using LeftType = decltype(FNode::Left);
		using RightType = decltype(FNode::Right);
		using ParentType = decltype(FNode::Parent);
		static constexpr size_t NumColorWordBits = sizeof(ColorWord) * 8;
		static constexpr NodeIndex InitialCapacity = 32;

		RangeType* Ranges = nullptr;
		LeftType* Lefts = nullptr;
		RightType* Rights = nullptr;
		ParentType* Parents = nullptr;
		ColorWord* ColorWords = nullptr;
		NodeIndex Size = 0;
		NodeIndex Capacity = 0;

		FNodes() = default;
		
		~FNodes()
		{
			Reset();
		}

		// Clears the node list to an empty state.
		void Reset()
		{
			AutoRTFM::Free(Memory);
			Ranges = nullptr;
			Lefts = nullptr;
			Rights = nullptr;
			Parents = nullptr;
			ColorWords = nullptr;
			Size = 0;
			Capacity = 0;
			Memory = nullptr;
		}

		// Pushes a new node to the end of the list.
		// Returns the node index.
		NodeIndex Push(FNode Node)
		{
			if (Size >= Capacity)
			{
				Resize(std::max(Capacity * 2, InitialCapacity));
			}

			Ranges[Size] = Node.Range;
			Lefts[Size] = Node.Left;
			Rights[Size] = Node.Right;
			Parents[Size] = Node.Parent;
			SetColor(Size, Node.Color);

			return static_cast<NodeIndex>(Size++);
		}

		void SetColor(NodeIndex Index, EColor Color)
		{
			ColorWord const Bit = static_cast<ColorWord>(1) << (Index & (NumColorWordBits - 1));
			ColorWord& Word = ColorWords[Index / NumColorWordBits];
			if (Color == EColor::Black)
			{
				Word |= Bit;
			}
			else
			{
				Word &= ~Bit;
			}
		}

		EColor Color(size_t Index) const
		{
			ColorWord const Bit = static_cast<ColorWord>(1) << (Index & (NumColorWordBits - 1));
			ColorWord& Word = ColorWords[Index / NumColorWordBits];
			return (Word & Bit) ? EColor::Black : EColor::Red;
		}

	private:
		std::byte* Memory = nullptr;

		FNodes(const FNodes&) = delete;
		FNodes& operator=(const FNodes&) = delete;
	
		void Resize(NodeIndex NewCapacity)
		{
			size_t TotalSize = 0;
			size_t const RangesOffset = SubAllocate<RangeType>(TotalSize, NewCapacity);
			size_t const LeftsOffset = SubAllocate<LeftType>(TotalSize, NewCapacity);
			size_t const RightsOffset = SubAllocate<RightType>(TotalSize, NewCapacity);
			size_t const ParentsOffset = SubAllocate<ParentType>(TotalSize, NewCapacity);
			size_t const ColorWordsOffset = SubAllocate<ColorWord>(TotalSize, NumColorWords(NewCapacity));
			auto* const NewMemory = reinterpret_cast<std::byte*>(AutoRTFM::Allocate(TotalSize, alignof(FNode)));
			auto* const NewRanges = std::launder(reinterpret_cast<RangeType*>(NewMemory + RangesOffset));
			auto* const NewLefts = std::launder(reinterpret_cast<LeftType*>(NewMemory + LeftsOffset));
			auto* const NewRights = std::launder(reinterpret_cast<RightType*>(NewMemory + RightsOffset));
			auto* const NewParents = std::launder(reinterpret_cast<ParentType*>(NewMemory + ParentsOffset));
			auto* const NewColorWords = std::launder(reinterpret_cast<ColorWord*>(NewMemory + ColorWordsOffset));
			if (size_t const NumToCopy = std::min(Size, NewCapacity))
			{
				memcpy(NewRanges, Ranges, sizeof(RangeType) * NumToCopy);
				memcpy(NewLefts, Lefts, sizeof(LeftType) * NumToCopy);
				memcpy(NewRights, Rights, sizeof(RightType) * NumToCopy);
				memcpy(NewParents, Parents, sizeof(ParentType) * NumToCopy);
				memcpy(NewColorWords, ColorWords, sizeof(ColorWord) * NumColorWords(NumToCopy));
			}

			AutoRTFM::Free(Memory);

			Ranges = NewRanges;
			Lefts = NewLefts;
			Rights = NewRights;
			Parents = NewParents;
			ColorWords = NewColorWords;
			Capacity = NewCapacity;
			Memory = NewMemory;
		}

		template<typename T>
		static size_t SubAllocate(size_t& Offset, size_t Count)
		{
			size_t Base = AlignUp(Offset, alignof(T));
			Offset = Base + sizeof(T) * Count;
			return Base;
		}

		static constexpr size_t NumColorWords(size_t Count)
		{
			return (Count + NumColorWordBits - 1) / NumColorWordBits;
		}
	};

	NodeIndex Root = InvalidNode;
	FNodes Nodes;

	static constexpr bool bExtraDebugging = false;

	// Returns the index of the next sequential node after Node.
	NodeIndex Next(NodeIndex Node) const
	{
		// If Node has a right child, then the next node is the left-most
		// descendant of that node (or that node, if it has no descendants).
		if (NodeIndex Right = Nodes.Rights[Node]; Right != InvalidNode)
		{
			return LeftMostDescendant(Right);
		}

		// Otherwise the next node is the first ancestor where Node is under its left branch.
		for (NodeIndex Parent = Nodes.Parents[Node]; Parent != InvalidNode; Parent = Nodes.Parents[Node])
		{
			if (Nodes.Lefts[Parent] == Node)
			{
				return Parent;
			}
			Node = Parent;
		}

		return InvalidNode;
	}

	// Returns the left-most leaf descendant of Node.
	NodeIndex LeftMostDescendant(NodeIndex Node) const
	{
		for (NodeIndex Left = Nodes.Lefts[Node]; Left != InvalidNode; Left = Nodes.Lefts[Node])
		{
			Node = Left;
		}
		return Node;
	}

	UE_AUTORTFM_FORCEINLINE NodeIndex AddNode(FRange&& NewRange)
	{
		return Nodes.Push(FNode{.Range = NewRange, .Color = EColor::Black});
	}

	UE_AUTORTFM_FORCEINLINE NodeIndex AddNode(FRange&& NewRange, NodeIndex Parent)
	{
		return Nodes.Push(FNode{.Range = NewRange, .Parent = Parent, .Color = EColor::Red});
	}

	UE_AUTORTFM_FORCENOINLINE bool Insert(FRange&& NewRange)
	{
		if (AUTORTFM_UNLIKELY(InvalidNode == Root))
		{
			AUTORTFM_ASSERT(Nodes.Size == 0);
			Root = AddNode(std::move(NewRange));
			return true;
		}

		NodeIndex Current = Root;

		for(;;)
		{
			const FRange Range = Nodes.Ranges[Current];

			if (AUTORTFM_UNLIKELY((NewRange.Start < Range.End) && (Range.Start < NewRange.End)))
			{
				return false;
			}

			if (NewRange.Start < Range.Start)
			{
				if (AUTORTFM_UNLIKELY(NewRange.End == Range.Start))
				{
					AUTORTFM_ASSERT(NewRange.Start < Range.Start);

					// We can just modify the existing node in place.
					Nodes.Ranges[Current].Start = NewRange.Start;
					return true;
				}
				else if (InvalidNode == Nodes.Lefts[Current])
				{
					const NodeIndex Index = AddNode(std::move(NewRange), Current);
					Nodes.Lefts[Current] = Index;
					Current = Index;
					break;
				}

				Current = Nodes.Lefts[Current];
			}
			else
			{
				if (AUTORTFM_UNLIKELY(NewRange.Start == Range.End))
				{
					AUTORTFM_ASSERT(NewRange.End > Range.End);

					// We can just modify the existing node in place.
					Nodes.Ranges[Current].End = NewRange.End;
					return true;
				}
				else if (InvalidNode == Nodes.Rights[Current])
				{
					const NodeIndex Index = AddNode(std::move(NewRange), Current);
					Nodes.Rights[Current] = Index;
					Current = Index;
					break;
				}

				Current = Nodes.Rights[Current];
			}

			AUTORTFM_ASSERT(Root != Current);
		}

		auto IsBlack = [this](NodeIndex Index)
		{
			return (InvalidNode == Index) || (EColor::Black == Nodes.Color(Index));
		};

		for(;;)
		{
			NodeIndex Parent = Nodes.Parents[Current];

			UE_AUTORTFM_ASSUME(Current != Parent);

			// The root will always have a black parent, so this check covers both.
			if (Parent == Root)
			{
				Nodes.SetColor(Parent, EColor::Black);
				break;
			}
			else if (IsBlack(Parent))
			{
				break;
			}

			const NodeIndex GrandParent = Nodes.Parents[Parent];

			UE_AUTORTFM_ASSUME((Parent != GrandParent) && (Current != GrandParent));

			const bool bParentIsLeft = Nodes.Lefts[GrandParent] == Parent;

			// The uncle is the other node of our parent.
			const NodeIndex Uncle = bParentIsLeft ? Nodes.Rights[GrandParent] : Nodes.Lefts[GrandParent];

			UE_AUTORTFM_ASSUME((GrandParent != Uncle) && (Parent != Uncle) && (Current != Uncle));

			if (!IsBlack(Uncle))
			{
				AUTORTFM_ASSERT(IsBlack(GrandParent));
				Nodes.SetColor(Parent, EColor::Black);
				Nodes.SetColor(Uncle, EColor::Black);

				if (GrandParent == Root)
				{
					break;
				}
				else
				{
					Nodes.SetColor(GrandParent, EColor::Red);
				}

				Current = GrandParent;
				continue;
			}

			// Our uncle is black, so we need to swizzle around.
			const bool bCurrentIsLeft = Nodes.Lefts[Parent] == Current;

			if (bParentIsLeft)
			{
				if (!bCurrentIsLeft)
				{
					Nodes.Rights[Parent] = Nodes.Lefts[Current];

					if (InvalidNode != Nodes.Rights[Parent])
					{
						Nodes.Parents[Nodes.Rights[Parent]] = Parent;
					}

					Nodes.Parents[Parent] = Current;
					Nodes.Parents[Current] = GrandParent;
					Nodes.Lefts[Current] = Parent;
					Nodes.Lefts[GrandParent] = Current;
					std::swap(Parent, Current);
				}

				Nodes.Parents[Parent] = Nodes.Parents[GrandParent];
				Nodes.Lefts[GrandParent] = Nodes.Rights[Parent];

				if (InvalidNode != Nodes.Lefts[GrandParent])
				{
					Nodes.Parents[Nodes.Lefts[GrandParent]] = GrandParent;
				}

				Nodes.Rights[Parent] = GrandParent;
				Nodes.Parents[GrandParent] = Parent;

				const EColor bGrandParentColor = Nodes.Color(GrandParent);
				Nodes.SetColor(GrandParent, Nodes.Color(Parent));
				Nodes.SetColor(Parent, bGrandParentColor);
			}
			else
			{
				if (bCurrentIsLeft)
				{
					Nodes.Lefts[Parent] = Nodes.Rights[Current];
					
					if (InvalidNode != Nodes.Lefts[Parent])
					{
						Nodes.Parents[Nodes.Lefts[Parent]] = Parent;
					}

					Nodes.Parents[Parent] = Current;
					Nodes.Parents[Current] = GrandParent;
					Nodes.Rights[Current] = Parent;
					Nodes.Rights[GrandParent] = Current;
					std::swap(Parent, Current);
				}

				Nodes.Parents[Parent] = Nodes.Parents[GrandParent];
				Nodes.Rights[GrandParent] = Nodes.Lefts[Parent];

				if (InvalidNode != Nodes.Rights[GrandParent])
				{
					Nodes.Parents[Nodes.Rights[GrandParent]] = GrandParent;
				}

				Nodes.Lefts[Parent] = GrandParent;
				Nodes.Parents[GrandParent] = Parent;

				const EColor bGrandParentColor = Nodes.Color(GrandParent);
				Nodes.SetColor(GrandParent, Nodes.Color(Parent));
				Nodes.SetColor(Parent, bGrandParentColor);
			}

			if (InvalidNode == Nodes.Parents[Parent])
			{
				Root = Parent;
			}
			else
			{
				const NodeIndex GreatGrandParent = Nodes.Parents[Parent];

				if (GrandParent == Nodes.Lefts[GreatGrandParent])
				{
					Nodes.Lefts[GreatGrandParent] = Parent;
				}
				else
				{
					Nodes.Rights[GreatGrandParent] = Parent;
				}
			}

			break;
		}

		AssertStructureIsOk();

		return true;
	}

	UE_AUTORTFM_FORCEINLINE void AssertStructureIsOk() const
	{
		if constexpr (bExtraDebugging)
		{
			if (InvalidNode != Root)
			{
				AssertNodeIsOk(Root);
			}
		}
	}

	UE_AUTORTFM_FORCENOINLINE void AssertNodeIsOk(NodeIndex Index) const
	{
		// We need to use recursion to check because we cannot have any
		// allocations within the checker itself!
		if constexpr (bExtraDebugging)
		{
			AUTORTFM_ASSERT(InvalidNode != Index);
			AUTORTFM_ASSERT(Index < Nodes.Size);

			const NodeIndex Parent = Nodes.Parents[Index];
			const NodeIndex Left = Nodes.Lefts[Index];
			const NodeIndex Right = Nodes.Rights[Index];

			if (InvalidNode == Parent)
			{
				AUTORTFM_ASSERT(Root == Index);
			}
			else
			{
				AUTORTFM_ASSERT(Nodes.Color(Parent) == EColor::Black || Nodes.Color(Index) == EColor::Black);
				AUTORTFM_ASSERT((Nodes.Lefts[Parent] == Index) ^ (Nodes.Rights[Parent] == Index));
			}

			AUTORTFM_ASSERT(Left != Index);
			AUTORTFM_ASSERT(Right != Index);

			if (InvalidNode != Left)
			{
				AssertNodeIsOk(Left);
			}

			if (InvalidNode != Right)
			{
				AssertNodeIsOk(Right);
			}
		}
	}
};

} // namespace AutoRTFM

#endif // (defined(__AUTORTFM) && __AUTORTFM)

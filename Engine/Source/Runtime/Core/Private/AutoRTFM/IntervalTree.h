// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/BitArray.h"
#include "Utils.h"

namespace AutoRTFM
{

template<typename T> struct TIntervalTreeArray final
{
	FORCEINLINE void Empty()
	{
		Payload.Empty();
	}

	FORCEINLINE uint32 Num() const
	{
		return Payload.Num();
	}

	FORCEINLINE bool IsEmpty() const
	{
		return Payload.IsEmpty();
	}

	FORCEINLINE void Push(T Thing)
	{
		Payload.Push(Thing);
	}

	FORCEINLINE uint32 Add(T Thing)
	{
		return Payload.Add(Thing);
	}

	FORCEINLINE T Pop()
	{
		return Payload.Pop();
	}

	FORCEINLINE void Reset()
	{
		Payload.Reset();
	}

	FORCEINLINE T& operator[](uint32 Index)
	{
		// A bit nasty - but since we know we are in bounds, skip the check.
		// This change alone accounted for a 13% uplift in performance in a
		// tight loop of critical performance importance!
		return Payload.GetData()[Index];
	}

	FORCEINLINE const T& operator[](uint32 Index) const
	{
		// Same as non-const version.
		return Payload.GetData()[Index];
	}

private:
	TArray<T> Payload;
};

struct FIntervalTree final
{
    FIntervalTree() = default;

    FIntervalTree(const FIntervalTree&) = delete;
    FIntervalTree& operator=(const FIntervalTree&) = delete;

	FORCENOINLINE bool Insert(const void* const Address, const size_t Size)
    {        
        FRange NewRange(Address, Size);
        return Insert(MoveTemp(NewRange));
    }

    FORCENOINLINE bool Contains(const void* const Address, const size_t Size) const
    {
        const FRange NewRange(Address, Size);

        if (UNLIKELY(IntervalTreeNodeIndexNone == Root))
        {
            return false;
        }

        FIntervalTreeNodeIndex Current = Root;

        do
        {
            const FRange Range = NodeRanges[Current];

            // This check does not need to prove that NewRange is entirely
            // enclosed within Range, because if any byte of NewRange was in the
            // original Range then it **must** already have been new memory.
            if ((NewRange.Start < Range.End) && (Range.Start < NewRange.End))
            {
                return true;
            }

			const ArrayType<FIntervalTreeNodeIndex>& Next = (NewRange.Start < Range.End) ? NodeLefts : NodeRights;
			Current = Next[Current];
        } while (IntervalTreeNodeIndexNone != Current);

        return false;
    }

    bool IsEmpty() const
    {
        return IntervalTreeNodeIndexNone == Root;
    }

    void Reset()
    {
        Root = IntervalTreeNodeIndexNone;
		NodeRanges.Reset();
		NodeLefts.Reset();
		NodeRights.Reset();
		NodeParents.Reset();
		NodeColors.Reset();
    }

    void Merge(const FIntervalTree& Other)
    {
        if (Other.IsEmpty())
        {
            return;
        }

		ArrayType<FIntervalTreeNodeIndex> ToProcess;

        ToProcess.Push(Other.Root);

        do
        {
            const FIntervalTreeNodeIndex Current = ToProcess.Pop();

            FRange Range = Other.NodeRanges[Current];

            Insert(MoveTemp(Range));

            const FIntervalTreeNodeIndex Left = Other.NodeLefts[Current];
            const FIntervalTreeNodeIndex Right = Other.NodeRights[Current];

            if (IntervalTreeNodeIndexNone != Left)
            {
                ToProcess.Push(Left);
            }

            if (IntervalTreeNodeIndexNone != Right)
            {
                ToProcess.Push(Right);
            }
        } while (!ToProcess.IsEmpty());
    }

private:
	template<typename T> using ArrayType = TIntervalTreeArray<T>;

    struct FRange final
    {
        FRange(const void* const Address, const size_t Size) :
            Start(reinterpret_cast<uintptr_t>(Address)), End(reinterpret_cast<uintptr_t>(Address) + Size) {}

        uintptr_t Start;
        uintptr_t End;
    };

    using FIntervalTreeNodeIndex = uint32_t;

    static constexpr FIntervalTreeNodeIndex IntervalTreeNodeIndexNone = UINT32_MAX;

	enum EColor : bool
	{
		Red = false,
		Black = true
	};

    FIntervalTreeNodeIndex Root = IntervalTreeNodeIndexNone;
	ArrayType<FRange> NodeRanges;
	ArrayType<FIntervalTreeNodeIndex> NodeLefts;
	ArrayType<FIntervalTreeNodeIndex> NodeRights;
	ArrayType<FIntervalTreeNodeIndex> NodeParents;
	TBitArray<> NodeColors;

	static constexpr bool bExtraDebugging = false;

	FORCEINLINE FIntervalTreeNodeIndex AddNode(FRange&& NewRange)
	{
		const FIntervalTreeNodeIndex Index = NodeRanges.Add(NewRange);
		NodeLefts.Add(IntervalTreeNodeIndexNone);
		NodeRights.Add(IntervalTreeNodeIndexNone);
		NodeParents.Add(IntervalTreeNodeIndexNone);
		NodeColors.Add(EColor::Black);
		return Index;
	}

	FORCEINLINE FIntervalTreeNodeIndex AddNode(FRange&& NewRange, FIntervalTreeNodeIndex Parent)
	{
		const FIntervalTreeNodeIndex Index = NodeRanges.Add(NewRange);
		NodeLefts.Add(IntervalTreeNodeIndexNone);
		NodeRights.Add(IntervalTreeNodeIndexNone);
		NodeParents.Add(Parent);
		NodeColors.Add(EColor::Red);
		return Index;
	}

    FORCENOINLINE bool Insert(FRange&& NewRange)
    {
        if (UNLIKELY(IntervalTreeNodeIndexNone == Root))
        {
            ASSERT(NodeRanges.IsEmpty());
			Root = AddNode(MoveTemp(NewRange));
            return true;
        }

        FIntervalTreeNodeIndex Current = Root;

        for(;;)
        {
            const FRange Range = NodeRanges[Current];

            if (UNLIKELY((NewRange.Start < Range.End) && (Range.Start < NewRange.End)))
            {
                return false;
            }

            if (NewRange.Start < Range.Start)
            {
                if (UNLIKELY(NewRange.End == Range.Start))
                {
                    ASSERT(NewRange.Start < Range.Start);

					// We can just modify the existing node in place.
					NodeRanges[Current].Start = NewRange.Start;
                    return true;
                }
                else if (IntervalTreeNodeIndexNone == NodeLefts[Current])
                {
					const FIntervalTreeNodeIndex Index = AddNode(MoveTemp(NewRange), Current);
					NodeLefts[Current] = Index;
                    Current = Index;
                    break;
                }

                Current = NodeLefts[Current];
            }
            else
            {
                if (UNLIKELY(NewRange.Start == Range.End))
                {
                    ASSERT(NewRange.End > Range.End);

					// We can just modify the existing node in place.
					NodeRanges[Current].End = NewRange.End;
                    return true;
                }
                else if (IntervalTreeNodeIndexNone == NodeRights[Current])
                {
                    const FIntervalTreeNodeIndex Index = AddNode(MoveTemp(NewRange), Current);
					NodeRights[Current] = Index;
                    Current = Index;
                    break;
                }

                Current = NodeRights[Current];
            }

            ASSERT(Root != Current);
        }

        auto IsBlack = [this](FIntervalTreeNodeIndex Index)
        {
			return (IntervalTreeNodeIndexNone == Index) || (EColor::Black == NodeColors[Index]);
        };

        for(;;)
        {
            FIntervalTreeNodeIndex Parent = NodeParents[Current];

            UE_ASSUME(Current != Parent);

            // The root will always have a black parent, so this check covers both.
            if (Parent == Root)
            {
                NodeColors[Parent] = EColor::Black;
                break;
            }
            else if (IsBlack(Parent))
            {
                break;
            }

            const FIntervalTreeNodeIndex GrandParent = NodeParents[Parent];

            UE_ASSUME((Parent != GrandParent) && (Current != GrandParent));

            const bool bParentIsLeft = NodeLefts[GrandParent] == Parent;

            // The uncle is the other node of our parent.
            const FIntervalTreeNodeIndex Uncle = bParentIsLeft ? NodeRights[GrandParent] : NodeLefts[GrandParent];

            UE_ASSUME((GrandParent != Uncle) && (Parent != Uncle) && (Current != Uncle));

            if (!IsBlack(Uncle))
            {
                ASSERT(IsBlack(GrandParent));
                NodeColors[Parent] = EColor::Black;
                NodeColors[Uncle] = EColor::Black;

                if (GrandParent == Root)
                {
                    break;
                }
                else
                {
					NodeColors[GrandParent] = EColor::Red;
                }

                Current = GrandParent;
                continue;
            }

            // Our uncle is black, so we need to swizzle around.
            const bool bCurrentIsLeft = NodeLefts[Parent] == Current;

            if (bParentIsLeft)
            {
                if (!bCurrentIsLeft)
                {
                    NodeRights[Parent] = NodeLefts[Current];

                    if (IntervalTreeNodeIndexNone != NodeRights[Parent])
                    {
                        NodeParents[NodeRights[Parent]] = Parent;
                    }

                    NodeParents[Parent] = Current;
                    NodeParents[Current] = GrandParent;
                    NodeLefts[Current] = Parent;
                    NodeLefts[GrandParent] = Current;
                    std::swap(Parent, Current);
                }

                NodeParents[Parent] = NodeParents[GrandParent];
                NodeLefts[GrandParent] = NodeRights[Parent];

                if (IntervalTreeNodeIndexNone != NodeLefts[GrandParent])
                {
                    NodeParents[NodeLefts[GrandParent]] = GrandParent;
                }

                NodeRights[Parent] = GrandParent;
                NodeParents[GrandParent] = Parent;

				const bool bGrandParentIsBlack = NodeColors[GrandParent];
				NodeColors[GrandParent] = NodeColors[Parent];
				NodeColors[Parent] = bGrandParentIsBlack;
            }
            else
            {
                if (bCurrentIsLeft)
                {
                    NodeLefts[Parent] = NodeRights[Current];
                    
                    if (IntervalTreeNodeIndexNone != NodeLefts[Parent])
                    {
                        NodeParents[NodeLefts[Parent]] = Parent;
                    }

                    NodeParents[Parent] = Current;
                    NodeParents[Current] = GrandParent;
                    NodeRights[Current] = Parent;
                    NodeRights[GrandParent] = Current;
                    std::swap(Parent, Current);
                }

                NodeParents[Parent] = NodeParents[GrandParent];
                NodeRights[GrandParent] = NodeLefts[Parent];

                if (IntervalTreeNodeIndexNone != NodeRights[GrandParent])
                {
                    NodeParents[NodeRights[GrandParent]] = GrandParent;
                }

                NodeLefts[Parent] = GrandParent;
                NodeParents[GrandParent] = Parent;

				const bool bGrandParentIsBlack = NodeColors[GrandParent];
				NodeColors[GrandParent] = NodeColors[Parent];
				NodeColors[Parent] = bGrandParentIsBlack;
            }

            if (IntervalTreeNodeIndexNone == NodeParents[Parent])
            {
                Root = Parent;
            }
            else
            {
				const FIntervalTreeNodeIndex GreatGrandParent = NodeParents[Parent];

                if (GrandParent == NodeLefts[GreatGrandParent])
                {
					NodeLefts[GreatGrandParent] = Parent;
                }
                else
                {
					NodeRights[GreatGrandParent] = Parent;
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
			if (IntervalTreeNodeIndexNone != Root)
			{
				AssertNodeIsOk(Root);
			}
		}
	}

	FORCENOINLINE void AssertNodeIsOk(FIntervalTreeNodeIndex Index) const
	{
		// We need to use recursion to check because we cannot have any
		// allocations within the checker itself!
		if constexpr (bExtraDebugging)
		{
			ASSERT(IntervalTreeNodeIndexNone != Index);
			ASSERT(Index < NodeRanges.Num());

			const FIntervalTreeNodeIndex Parent = NodeParents[Index];
			const FIntervalTreeNodeIndex Left = NodeLefts[Index];
			const FIntervalTreeNodeIndex Right = NodeRights[Index];

			if (IntervalTreeNodeIndexNone == Parent)
			{
				ASSERT(Root == Index);
			}
			else
			{
				ASSERT(NodeColors[Parent] || NodeColors[Index]);
				ASSERT((NodeLefts[Parent] == Index) ^ (NodeRights[Parent] == Index));
			}

			ASSERT(Left != Index);
			ASSERT(Right != Index);

			if (IntervalTreeNodeIndexNone != Left)
			{
				AssertNodeIsOk(Left);
			}

			if (IntervalTreeNodeIndexNone != Right)
			{
				AssertNodeIsOk(Right);
			}
		}
	}
};

} // namespace AutoRTFM

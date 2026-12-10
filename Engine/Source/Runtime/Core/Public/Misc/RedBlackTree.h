// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Misc/AssertionMacros.h"


namespace UE
{
namespace Private
{
enum class ERBColor
{
	Red = 0,
	Black
};

template <class T>
struct TRedBlackTreeIntrusiveNode
{
	T* Child[2] = { nullptr, nullptr };
	T* Neighbor[2] = { nullptr, nullptr };	// Prev\Next nodes

	uint64 Parent : 63 = 0;
	uint64 Color : 1 = (int)ERBColor::Red;	// New nodes should always be red as it's easier to fix red violations

	void Reset()
	{
		Child[0] = nullptr;
		Child[1] = nullptr;
		Neighbor[0] = nullptr;
		Neighbor[1] = nullptr;
		Parent = 0;
		Color = (int)ERBColor::Red;
	}

	// Left most node of the subtree rooted at Node
	T* MinNode()
	{
		T* Node = static_cast<T*>(this);
		while (Node->Child[Left])
		{
			Node = Node->Child[Left];
		}
		return Node;
	}

	T* Next()
	{
		return Neighbor[Right];
	}

	T* Prev()
	{
		return Neighbor[Left];
	}

private:
	enum EDirection
	{
		Left = 0,
		Right
	};
};

template <class T, class ComparatorType>
struct TRedBlackTree
{
private:
	enum EDirection
	{
		Left = 0,
		Right
	};

	T* Root = nullptr;
	T* Ends[2] = { nullptr, nullptr };	// Head\Tail nodes for tree in-order iteration
	uint32 NumItems = 0;

public:
	TRedBlackTree() = default;
	~TRedBlackTree()
	{
		//TODO: cleanup everything
	}

	uint32 GetNumItems() const
	{
		return NumItems;
	}

	// Bottom-up insertion - a BST descent attaches the node at a leaf, then a fixup climbs only while a red-red violation persists
	// Expected O(1) recolors and at most one single or double rotation per insert. NewNode must be Reset (null links, red).
	void Insert(T* NewNode)
	{
		checkSlow(!NewNode->Child[Left] && !NewNode->Child[Right] && NewNode->Color == (int)ERBColor::Red);

		if (!Root)
		{
			Root = NewNode;
			NewNode->Parent = 0;
			NewNode->Neighbor[Left] = nullptr;
			NewNode->Neighbor[Right] = nullptr;
			Ends[Left] = NewNode;
			Ends[Right] = NewNode;
		}
		else
		{
			T* Parent = Root;
			int Direction;
			while (true)
			{
				Direction = ComparatorType::Less(Parent, NewNode);
				T* Next = Parent->Child[Direction];
				if (!Next)
				{
					break;
				}
				Parent = Next;
			}

			SetChild(Parent, Direction, NewNode);
			// The new leaf is the attach parent's immediate in-order neighbour on the descent side
			Link(Parent, NewNode, Direction);

			T* Node = NewNode;
			while (Parent && Parent->Color == (int)ERBColor::Red)
			{
				// A red parent is never the root (the root is always black), so the grandparent exists
				T* GrandParent = (T*)Parent->Parent;
				checkSlow(GrandParent);
				const int Dir = GrandParent->Child[Right] == Parent;
				T* Uncle = GrandParent->Child[!Dir];

				if (IsRedIfNonNull(Uncle))
				{
					// Red uncle: push the red two levels up and re-check from the grandparent
					Parent->Color = (int)ERBColor::Black;
					Uncle->Color = (int)ERBColor::Black;
					GrandParent->Color = (int)ERBColor::Red;
					Node = GrandParent;
					Parent = (T*)Node->Parent;
					continue;
				}

				// Black uncle: one rotation at the grandparent (double when Node is the inner child) removes the violation - the subtree root comes out black.
				T* GrandGrandParent = (T*)GrandParent->Parent;
				const int GrandDir = GrandGrandParent ? (GrandGrandParent->Child[Right] == GrandParent) : Left;
				T* SubTree = (Node == Parent->Child[Dir]) ? Rotate(GrandParent, !Dir) : DoubleRotate(GrandParent, !Dir);
				if (GrandGrandParent)
				{
					SetChild(GrandGrandParent, GrandDir, SubTree);
				}
				else
				{
					Root = SubTree;
					SubTree->Parent = 0;
				}
				break;
			}
		}

		Root->Color = (int)ERBColor::Black;

		++NumItems;
	}

	void RemoveNode(T* Node)
	{
		if (!Root)
		{
			return;
		}
		checkSlow(HasNode(Node));
		// Static analysis infers Node == nullptr from the (FixParent == Node) test below on the path where FixParent is null, which cannot happen
		CA_ASSUME(Node != nullptr);

		// Bottom-up removal. Splice out Node itself when it has at most one child, otherwise its in-order successor - one load from the threaded list;
		// it lives in the right subtree and never has a left child - and move that successor into Node's structural position afterwards.
		T* Target = Node;
		if (Node->Child[Left] && Node->Child[Right])
		{
			Target = Node->Next();
			checkSlow(Target == Node->Child[Right]->MinNode());
			checkSlow(Target->Child[Left] == nullptr);
		}

		// Height violation if we remove Black node
		const bool bRemovedBlack = (Target->Color == (int)ERBColor::Black);

		// Unlink Target, attaching its only child (possibly null) in its place
		T* TargetChild = Target->Child[Target->Child[Left] == nullptr];
		T* FixParent = (T*)Target->Parent;
		int FixDir = Left;
		if (FixParent)
		{
			FixDir = FixParent->Child[Right] == Target;
			SetChild(FixParent, FixDir, TargetChild);
		}
		else
		{
			Root = TargetChild;
			if (TargetChild)
			{
				TargetChild->Parent = 0;
			}
		}

		if (Target != Node)
		{
			// The deficit tracks the successor's old slot; when its parent was Node, that slot belongs to Target once it takes Node's place below.
			if (FixParent == Node)
			{
				FixParent = Target;
			}

			// Move Target into Node's structural position: parent slot, children and color
			T* NodeParent = (T*)Node->Parent;
			if (NodeParent)
			{
				SetChild(NodeParent, NodeParent->Child[Right] == Node, Target);
			}
			else
			{
				Root = Target;
				Target->Parent = 0;
			}
			SetChild(Target, Left, Node->Child[Left]);
			SetChild(Target, Right, Node->Child[Right]);
			Target->Color = Node->Color;
		}

		if (bRemovedBlack)
		{
			FixupHeightAfterRemove(FixParent, FixDir);
		}

		// Target keeps its own list position (its key is unchanged), only Node leaves the tree
		Unlink(Node);

		Node->Reset();

		--NumItems;
	}

	// Update Node, it's links and links to it in O(1) when Node had to change it's address
	void RelocateNode(T* Old, T* New)
	{
		checkSlow(HasNode(Old));

		*New = *Old;

		if (T* ParentNode = (T*)Old->Parent)
		{
			ParentNode->Child[ParentNode->Child[Right] == Old] = New;
		}
		else
		{
			Root = New;
		}

		if (New->Child[Left])
		{
			New->Child[Left]->Parent = uint64(New);
		}
		if (New->Child[Right])
		{
			New->Child[Right]->Parent = uint64(New);
		}

		if (New->Neighbor[Left])
		{
			New->Neighbor[Left]->Neighbor[Right] = New;
		}
		else
		{
			Ends[Left] = New;
		}

		if (New->Neighbor[Right])
		{
			New->Neighbor[Right]->Neighbor[Left] = New;
		}
		else
		{
			Ends[Right] = New;
		}
	}

	template <class F>
	T* FindNode(const F& Data) const
	{
		T* Current = Root;

		while (Current)
		{
			if (ComparatorType::Equal(Current, Data))
			{
				return Current;
			}

			const int Direction = ComparatorType::Less(Current, Data);
			Current = Current->Child[Direction];
		}

		return nullptr;
	}

	template <class F, class C>
	T* LowerBound(const F& Data, const C& Comp) const
	{
		T* Current = Root;
		T* BestMatch = nullptr;

		while (Current)
		{
			//if (Comp.Equal(Current, Data))
			//{
			//	return Current;
			//}

			const int Direction = Comp.Less(Current, Data);
			if (Direction == EDirection::Left)
			{
				BestMatch = Current;
			}
			Current = Current->Child[Direction];
		}

		return BestMatch;
	}

	template <class F>
	T* LowerBound(const F& Data) const
	{
		return LowerBound(Data, ComparatorType());
	}

	template <class F, class Pred>
	void Traverse(const F& Data, Pred& Predicate) const
	{
		T* Current = Root;
		while (Current)
		{
			const int Direction = Predicate.Less(Current, Data);
			Current = Current->Child[Direction];
		}
	}

	T* First() const
	{
		return Ends[Left];
	}

	T* Last() const
	{
		return Ends[Right];
	}

	bool HasNode(const T* Node) const
	{
		T* Current = Root;

		while (Current)
		{
			if (Current == Node)
			{
				return true;
			}

			const int Direction = ComparatorType::Less(Current, Node);
			Current = Current->Child[Direction];
		}

		return false;
	}

#if !UE_BUILD_SHIPPING
	// Validate links and RB tree properties, O(n)
	void Validate() const
	{
		check(!Root || (Root->Parent == 0 && Root->Color == (int)ERBColor::Black));

		const T* InOrderCursor = Ends[Left];
		ValidateSubtree(Root, InOrderCursor);
		check(InOrderCursor == nullptr);

		uint32 Count = 0;
		const T* Prev = nullptr;
		for (T* Node = Ends[Left]; Node; Node = Node->Neighbor[Right])
		{
			check(Node->Neighbor[Left] == Prev);
			check(!Prev || ComparatorType::Less(Prev, Node));
			Prev = Node;
			++Count;
			check(Count <= NumItems);
		}
		check(Prev == Ends[Right]);
		check(Count == NumItems);
	}

private:
	// Returns the black height of the subtree. InOrderCursor walks the Neighbor list in step with the in-order traversal.
	static uint32 ValidateSubtree(const T* Node, const T*& InOrderCursor)
	{
		if (!Node)
		{
			return 1;
		}

		for (int Direction = Left; Direction <= Right; ++Direction)
		{
			if (const T* Child = Node->Child[Direction])
			{
				check((const T*)Child->Parent == Node);
				check(Node->Color == (int)ERBColor::Black || Child->Color == (int)ERBColor::Black);
			}
		}

		const uint32 LeftHeight = ValidateSubtree(Node->Child[Left], InOrderCursor);
		check(Node == InOrderCursor);
		InOrderCursor = Node->Neighbor[Right];
		const uint32 RightHeight = ValidateSubtree(Node->Child[Right], InOrderCursor);
		check(LeftHeight == RightHeight);

		return LeftHeight + (Node->Color == (int)ERBColor::Black ? 1 : 0);
	}
#endif	//!UE_BUILD_SHIPPING

private:
	// Attach Child under Parent at Direction, maintaining Child's parent pointer. Child may be null.
	static FORCEINLINE void SetChild(T* Parent, int Direction, T* Child)
	{
		Parent->Child[Direction] = Child;
		if (Child)
		{
			Child->Parent = uint64(Parent);
		}
	}

	// Insert NewNode into the in-order list as Node's immediate neighbour on the Direction side
	void Link(T* Node, T* NewNode, int Direction)
	{
		T* Outer = Node->Neighbor[Direction];
		NewNode->Neighbor[!Direction] = Node;
		NewNode->Neighbor[Direction] = Outer;
		if (Outer)
		{
			Outer->Neighbor[!Direction] = NewNode;
		}
		else
		{
			Ends[Direction] = NewNode;
		}
		Node->Neighbor[Direction] = NewNode;
	}

	// Remove Node from the in-order list. Node's own links are left as-is, re-insertion always rewrites them.
	void Unlink(T* Node)
	{
		T* PrevNode = Node->Neighbor[Left];
		T* NextNode = Node->Neighbor[Right];
		if (PrevNode)
		{
			PrevNode->Neighbor[Right] = NextNode;
		}
		else
		{
			Ends[Left] = NextNode;
		}
		if (NextNode)
		{
			NextNode->Neighbor[Left] = PrevNode;
		}
		else
		{
			Ends[Right] = PrevNode;
		}
	}

	// Restores the black-height after a black node was removed from Parent->Child[Dir] (a null Parent means the removed position was the root).
	// Classic bottom-up fixup: it climbs only while the violation persists (early exit on any red absorption) and performs at most three rotations total.
	void FixupHeightAfterRemove(T* Parent, int Dir)
	{
		// A red node at the violation position (or a red new root) - recolor and we are done
		T* Violation = Parent ? Parent->Child[Dir] : Root;
		if (Violation && Violation->Color == (int)ERBColor::Red)
		{
			Violation->Color = (int)ERBColor::Black;
			return;
		}

		while (Parent)
		{
			T* Sibling = Parent->Child[!Dir];
			checkSlow(Sibling);   // the violation side lost a black node, so the sibling side cannot be empty

			if (Sibling->Color == (int)ERBColor::Red)
			{
				// Red sibling: rotate it above Parent so the violation gets a black sibling to work with below.
				T* GrandParent = (T*)Parent->Parent;
				const int GrandDir = GrandParent ? (GrandParent->Child[Right] == Parent) : Left;
				T* SubTree = Rotate(Parent, Dir);
				if (GrandParent)
				{
					SetChild(GrandParent, GrandDir, SubTree);
				}
				else
				{
					Root = SubTree;
					SubTree->Parent = 0;
				}
				Sibling = Parent->Child[!Dir];
			}

			if (!IsRedIfNonNull(Sibling->Child[Left]) && !IsRedIfNonNull(Sibling->Child[Right]))
			{
				// Black sibling with black children: recolor it red, which balances the two sides one black short. 
				// A red Parent absorbs the violation; a black one pushes it up a level.
				Sibling->Color = (int)ERBColor::Red;
				if (Parent->Color == (int)ERBColor::Red)
				{
					Parent->Color = (int)ERBColor::Black;
					return;
				}
				T* GrandParent = (T*)Parent->Parent;
				if (GrandParent)
				{
					Dir = GrandParent->Child[Right] == Parent;
				}
				Parent = GrandParent;
				continue;
			}

			if (!IsRedIfNonNull(Sibling->Child[!Dir]))
			{
				// Near child red, far child black: rotate the sibling so its far child turns red.
				SetChild(Parent, !Dir, Rotate(Sibling, !Dir));
				Sibling = Parent->Child[!Dir];
			}

			// Far child red: one rotation at Parent finishes. Recolor, so the new subtree root keeps Parent's old color, both its children go black.
			const ERBColor ParentColor = ERBColor(Parent->Color);
			T* GrandParent = (T*)Parent->Parent;
			const int GrandDir = GrandParent ? (GrandParent->Child[Right] == Parent) : Left;
			T* SubTree = Rotate(Parent, Dir);
			SubTree->Color = (int)ParentColor;
			Parent->Color = (int)ERBColor::Black;
			SubTree->Child[!Dir]->Color = (int)ERBColor::Black;
			if (GrandParent)
			{
				SetChild(GrandParent, GrandDir, SubTree);
			}
			else
			{
				Root = SubTree;
				SubTree->Parent = 0;
			}
			return;
		}
	}

	// Left and right rotations are symmetric, so they are coded by the Direction variable
	T* Rotate(T* Parent, int Direction)
	{
		/*
		 * if we do a right rotation, we take a child on the left (Temp) and re-attach it's child on the right to current Parent on the left
		 *
		 *		   P					L
		 *		  / \				   / \
		 *		 L	 R		->		  LL  P
		 *	    / \						 / \
		 *	   LL  LR					LR  R
		 */

		T* Temp = Parent->Child[!Direction];
		SetChild(Parent, !Direction, Temp->Child[Direction]);
		SetChild(Temp, Direction, Parent);

		Parent->Color = (int)ERBColor::Red;
		Temp->Color = (int)ERBColor::Black;

		// The caller re-attaches Temp (fixing its parent pointer) via SetChild
		return Temp;
	}

	T* DoubleRotate(T* Parent, int Direction)
	{
		SetChild(Parent, !Direction, Rotate(Parent->Child[!Direction], !Direction));
		return Rotate(Parent, Direction);
	}

	bool IsRedIfNonNull(T* Node) const
	{
		return Node && Node->Color == (int)ERBColor::Red;
	}
};
}	//namespace Private
}	//namespace UE
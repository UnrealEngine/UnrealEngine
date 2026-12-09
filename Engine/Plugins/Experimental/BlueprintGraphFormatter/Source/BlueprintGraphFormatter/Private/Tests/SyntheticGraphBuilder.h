// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Layout/GraphGeometryProvider.h"
#include "Layout/GraphSnapshot.h"

/** Builds snapshots by hand so the layout core can be tested without an editor graph. */
struct FSyntheticGraphBuilder
{
	FGraphSnapshot Snapshot;

	int32 AddNode(EFormatNodeKind Kind, const FVector2f& Pos, const FVector2f& Size, const TCHAR* Title = TEXT("Node"))
	{
		FFormatNode Node;
		Node.Guid = FGuid::NewGuid();
		Node.Kind = Kind;
		Node.Pos = Pos;
		Node.Size = Size;
		Node.DebugTitle = Title;
		const int32 Index = Snapshot.Nodes.Add(MoveTemp(Node));
		Snapshot.NodeByGuid.Add(Snapshot.Nodes[Index].Guid, Index);
		return Index;
	}

	/** A titled node with one exec in, N exec outs, and the given data pin counts. Pins use heuristic offsets. */
	int32 AddExecNode(const FVector2f& Pos, int32 ExecOuts = 1, int32 DataIns = 0, int32 DataOuts = 0, const TCHAR* Title = TEXT("Exec"), EFormatNodeKind Kind = EFormatNodeKind::Exec)
	{
		const int32 Inputs = (Kind == EFormatNodeKind::Entry ? 0 : 1) + DataIns;
		const int32 Outputs = ExecOuts + DataOuts;
		const FVector2f Size = FHeuristicGeometry::NodeSize(true, Inputs, Outputs, 10);
		const int32 Node = AddNode(Kind, Pos, Size, Title);
		int32 InOrder = 0;
		int32 OutOrder = 0;
		if (Kind != EFormatNodeKind::Entry)
		{
			AddPin(Node, false, true, InOrder++);
		}
		for (int32 i = 0; i < ExecOuts; ++i)
		{
			AddPin(Node, true, true, OutOrder++);
		}
		for (int32 i = 0; i < DataIns; ++i)
		{
			AddPin(Node, false, false, InOrder++);
		}
		for (int32 i = 0; i < DataOuts; ++i)
		{
			AddPin(Node, true, false, OutOrder++);
		}
		return Node;
	}

	/** A compact pure node with N data inputs and one data output. */
	int32 AddPureNode(const FVector2f& Pos, int32 DataIns = 0, const TCHAR* Title = TEXT("Pure"))
	{
		const FVector2f Size = FHeuristicGeometry::NodeSize(DataIns > 0, DataIns, 1, 8);
		const int32 Node = AddNode(EFormatNodeKind::Pure, Pos, Size, Title);
		for (int32 i = 0; i < DataIns; ++i)
		{
			AddPin(Node, false, false, i, DataIns > 0);
		}
		AddPin(Node, true, false, 0, DataIns > 0);
		return Node;
	}

	/** A single variable Get: no input pins, one data output, marked as duplicable the way the snapshot builder will mark it. */
	int32 AddGetter(const FVector2f& Pos, const TCHAR* Title = TEXT("Get"))
	{
		const int32 Node = AddPureNode(Pos, 0, Title);
		Snapshot.Nodes[Node].bDuplicableGetter = true;
		Snapshot.Nodes[Node].GetterVariable = FName(Title);
		return Node;
	}

	int32 AddKnot(const FVector2f& Pos)
	{
		const int32 Node = AddNode(EFormatNodeKind::Knot, Pos, FHeuristicGeometry::KnotSize, TEXT("Knot"));
		FFormatPin In;
		In.OwnerNode = Node;
		In.Offset = FHeuristicGeometry::KnotPinOffset(false);
		Snapshot.Nodes[Node].Pins.Add(Snapshot.Pins.Add(In));
		FFormatPin Out;
		Out.OwnerNode = Node;
		Out.bOutput = true;
		Out.Offset = FHeuristicGeometry::KnotPinOffset(true);
		Snapshot.Nodes[Node].Pins.Add(Snapshot.Pins.Add(Out));
		return Node;
	}

	int32 AddComment(const FVector2f& Pos, const FVector2f& Size, std::initializer_list<int32> Contained)
	{
		const int32 Node = AddNode(EFormatNodeKind::Comment, Pos, Size, TEXT("Comment"));
		Snapshot.Nodes[Node].TitleBarHeight = FHeuristicGeometry::CommentTitleBarHeight;
		Snapshot.Nodes[Node].ContainedNodes = Contained;
		return Node;
	}

	int32 AddComment(const FVector2f& Pos, const FVector2f& Size, const TArray<int32>& Contained)
	{
		const int32 Node = AddNode(EFormatNodeKind::Comment, Pos, Size, TEXT("Comment"));
		Snapshot.Nodes[Node].TitleBarHeight = FHeuristicGeometry::CommentTitleBarHeight;
		Snapshot.Nodes[Node].ContainedNodes = Contained;
		return Node;
	}

	int32 AddPin(int32 Node, bool bOutput, bool bExec, int32 OrderInDirection, bool bHasTitle = true)
	{
		FFormatPin Pin;
		Pin.OwnerNode = Node;
		Pin.bOutput = bOutput;
		Pin.bExec = bExec;
		Pin.OrderInDirection = OrderInDirection;
		Pin.Offset = FHeuristicGeometry::PinOffset(bHasTitle, bOutput, OrderInDirection, Snapshot.Nodes[Node].Size);
		const int32 Index = Snapshot.Pins.Add(Pin);
		Snapshot.Nodes[Node].Pins.Add(Index);
		return Index;
	}

	int32 FindPin(int32 Node, bool bOutput, bool bExec, int32 OrderInDirection) const
	{
		for (int32 PinIndex : Snapshot.Nodes[Node].Pins)
		{
			const FFormatPin& Pin = Snapshot.Pins[PinIndex];
			if (Pin.bOutput == bOutput && Pin.bExec == bExec && Pin.OrderInDirection == OrderInDirection)
			{
				return PinIndex;
			}
		}
		return INDEX_NONE;
	}

	/** The Index-th data input or output pin of a node, in pin order. */
	int32 FindDataPin(int32 Node, bool bOutput, int32 Index) const
	{
		int32 Seen = 0;
		for (int32 PinIndex : Snapshot.Nodes[Node].Pins)
		{
			const FFormatPin& Pin = Snapshot.Pins[PinIndex];
			if (Pin.bOutput == bOutput && !Pin.bExec && Seen++ == Index)
			{
				return PinIndex;
			}
		}
		return INDEX_NONE;
	}

	/** Where a pin sits on the canvas, from the node's position in the snapshot. */
	FVector2f PinPos(int32 PinIndex) const
	{
		const FFormatPin& Pin = Snapshot.Pins[PinIndex];
		return Snapshot.Nodes[Pin.OwnerNode].Pos + Pin.Offset;
	}

	FSlateRect RectOf(int32 Node) const
	{
		const FFormatNode& N = Snapshot.Nodes[Node];
		return FSlateRect(N.Pos.X, N.Pos.Y, N.Pos.X + N.Size.X, N.Pos.Y + N.Size.Y);
	}

	void Link(int32 FromPin, int32 ToPin)
	{
		Snapshot.Pins[FromPin].LinkedTo.Add(ToPin);
		Snapshot.Pins[ToPin].LinkedTo.Add(FromPin);
	}

	/** Exec output OutIndex of From into the exec input of To. */
	void LinkExec(int32 From, int32 OutIndex, int32 To)
	{
		const int32 FromPin = FindPin(From, true, true, OutIndex);
		const int32 ToPin = FindPin(To, false, true, 0);
		check(FromPin != INDEX_NONE && ToPin != INDEX_NONE);
		Link(FromPin, ToPin);
	}

	/** Data output of a pure Source into data input InIndex of Consumer. */
	void LinkData(int32 Source, int32 Consumer, int32 InIndex)
	{
		int32 SourceOut = INDEX_NONE;
		for (int32 PinIndex : Snapshot.Nodes[Source].Pins)
		{
			if (Snapshot.Pins[PinIndex].bOutput && !Snapshot.Pins[PinIndex].bExec)
			{
				SourceOut = PinIndex;
				break;
			}
		}
		int32 ConsumerIn = INDEX_NONE;
		int32 Seen = 0;
		for (int32 PinIndex : Snapshot.Nodes[Consumer].Pins)
		{
			const FFormatPin& Pin = Snapshot.Pins[PinIndex];
			if (!Pin.bOutput && !Pin.bExec)
			{
				if (Seen++ == InIndex)
				{
					ConsumerIn = PinIndex;
					break;
				}
			}
		}
		check(SourceOut != INDEX_NONE && ConsumerIn != INDEX_NONE);
		Link(SourceOut, ConsumerIn);
	}

	void Select(std::initializer_list<int32> Nodes)
	{
		Snapshot.bSelectionScope = true;
		for (int32 Node : Nodes)
		{
			Snapshot.Nodes[Node].bSelected = true;
		}
	}

	FVector2f PinCenter(int32 PinIndex, const TMap<int32, FVector2f>& NewPositions) const
	{
		const FFormatPin& Pin = Snapshot.Pins[PinIndex];
		const FVector2f* Moved = NewPositions.Find(Pin.OwnerNode);
		const FVector2f NodePos = Moved ? *Moved : Snapshot.Nodes[Pin.OwnerNode].Pos;
		return NodePos + Pin.Offset;
	}

	FVector2f PositionOf(int32 Node, const FLayoutResult& Result) const
	{
		const FVector2f* Moved = Result.NewPositions.Find(Node);
		return Moved ? *Moved : Snapshot.Nodes[Node].Pos;
	}
};

/** Default parameters in graph units for a 16 unit grid. */
inline FFormatParams TestParams()
{
	FFormatParams P;
	P.GridSize = 16.f;
	P.ExecGapX = 32.f;
	P.InputGapX = 32.f;
	P.StackGapY = 16.f;
	P.BranchGapY = 80.f;
	P.CommentPaddingX = 32.f;
	P.CommentPaddingTop = 32.f;
	P.CommentPaddingBottom = 32.f;
	P.CommentStackGapY = 64.f;
	P.EventColumnGapY = 64.f;
	return P;
}

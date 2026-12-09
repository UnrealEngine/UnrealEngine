// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateTreeUXGraphLayout.h"

#include "Containers/Set.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "StateTreeState.h"
#include "Styling/CoreStyle.h"
#include "Templates/Function.h"

namespace UE::UAF::StateTreeUX::GraphLayout
{
namespace Private
{
	double MeasureNameWidth(const UStateTreeState& State)
	{
		const FString Name = State.Name.ToString();
		if (!FSlateApplication::IsInitialized())
		{
			// No renderer to ask (commandlets, tests): a rough average glyph width keeps the card plausible
			return Name.Len() * 7.0;
		}
		const TSharedRef<FSlateFontMeasure> FontMeasure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
		return FontMeasure->Measure(Name, FCoreStyle::GetDefaultFontStyle("Bold", 11)).X;
	}

	/** One card while the layout is worked out; Position is relative to its parent until the absolute pass. */
	struct FNode
	{
		const UStateTreeState* State = nullptr;
		int32 Parent = INDEX_NONE;
		int32 Depth = 0;
		TArray<int32> Children;
		FVector2D Position = FVector2D::ZeroVector;
		FVector2D Size = FVector2D::ZeroVector;
		int32 Column = 0;
		int32 Row = 0;
	};

	class FLayout
	{
	public:
		FLayout(TConstArrayView<UStateTreeState*> Roots, const TMap<FGuid, FPlacement>* InPrevious)
			: Previous(InPrevious)
		{
			for (const UStateTreeState* Root : Roots)
			{
				if (Root)
				{
					TopLevel.Add(AddNode(*Root, INDEX_NONE, 0));
				}
			}
			if (Previous)
			{
				for (const TPair<FGuid, FPlacement>& Pair : *Previous)
				{
					PreviousParents.Add(Pair.Value.ParentID);
				}
			}
			CollectSiblingEdges();
		}

		TMap<const UStateTreeState*, FCard> Run()
		{
			Arrange(INDEX_NONE);
			TMap<const UStateTreeState*, FCard> Cards;
			for (const int32 Top : TopLevel)
			{
				MakeAbsolute(Top, FVector2D::ZeroVector, Cards);
			}
			return Cards;
		}

	private:
		int32 AddNode(const UStateTreeState& State, int32 Parent, int32 Depth)
		{
			const int32 Index = Nodes.AddDefaulted();
			Nodes[Index].State = &State;
			Nodes[Index].Parent = Parent;
			Nodes[Index].Depth = Depth;
			IndexByID.Add(State.ID, Index);
			for (const UStateTreeState* Child : State.Children)
			{
				if (Child)
				{
					const int32 ChildIndex = AddNode(*Child, Index, Depth + 1);
					Nodes[Index].Children.Add(ChildIndex);
				}
			}
			if (Nodes[Index].Children.IsEmpty())
			{
				// ELK is given a leaf as header + 32 tall, which is LeafHeight
				Nodes[Index].Size = FVector2D(GetLeafWidth(State), LeafHeight);
			}
			return Index;
		}

		/**
		 * Every transition between two subtrees of one sibling set, as an edge between those siblings. A transition
		 * only orders the siblings directly under the lowest state holding both ends, so each one is counted there
		 * and nowhere else; one into or out of an ancestor orders nothing.
		 */
		void CollectSiblingEdges()
		{
			for (int32 SourceIndex = 0; SourceIndex < Nodes.Num(); ++SourceIndex)
			{
				for (const FStateTreeTransition& Transition : Nodes[SourceIndex].State->Transitions)
				{
					if (Transition.State.LinkType != EStateTreeTransitionType::GotoState)
					{
						continue;
					}
					const int32* TargetIndex = IndexByID.Find(Transition.State.ID);
					if (TargetIndex == nullptr || *TargetIndex == SourceIndex)
					{
						continue;
					}

					// Walk both ends up to the same depth, then together, remembering the last step below the meeting
					int32 A = SourceIndex;
					int32 B = *TargetIndex;
					while (Nodes[A].Depth > Nodes[B].Depth)
					{
						A = Nodes[A].Parent;
					}
					while (Nodes[B].Depth > Nodes[A].Depth)
					{
						B = Nodes[B].Parent;
					}
					if (A == B)
					{
						continue;
					}
					while (Nodes[A].Parent != Nodes[B].Parent)
					{
						A = Nodes[A].Parent;
						B = Nodes[B].Parent;
					}
					SiblingEdges.FindOrAdd(Nodes[A].Parent).AddUnique(TPair<int32, int32>(A, B));
				}
			}
		}

		/**
		 * Columns for a sibling set with no history: the stand-in for ELK's layered placement. Back edges (found by a
		 * depth-first walk in tree order) are reversed so the flow is acyclic, each sibling's column is the longest path
		 * to it from a sibling nothing leads into, and a column is ordered by the mean row of what leads into each
		 * card, ties in tree order, so wires run straight across rather than criss-crossing.
		 */
		TArray<TArray<int32>> MakeLayeredColumns(int32 Parent, const TArray<int32>& Children) const
		{
			const int32 Count = Children.Num();
			TMap<int32, int32> LocalByNode;
			for (int32 Local = 0; Local < Count; ++Local)
			{
				LocalByNode.Add(Children[Local], Local);
			}

			TArray<TArray<int32>> Successors;
			Successors.SetNum(Count);
			if (const TArray<TPair<int32, int32>>* Edges = SiblingEdges.Find(Parent))
			{
				for (const TPair<int32, int32>& Edge : *Edges)
				{
					const int32* From = LocalByNode.Find(Edge.Key);
					const int32* To = LocalByNode.Find(Edge.Value);
					if (From && To)
					{
						Successors[*From].AddUnique(*To);
					}
				}
			}

			// 0 unvisited, 1 on the walk, 2 done: an edge back onto the walk closes a cycle and is turned round
			TArray<uint8> Mark;
			Mark.Init(0, Count);
			TArray<TPair<int32, int32>> Flow;
			TFunction<void(int32)> Visit = [&Visit, &Mark, &Flow, &Successors](int32 Node)
			{
				Mark[Node] = 1;
				for (const int32 Next : Successors[Node])
				{
					if (Mark[Next] == 1)
					{
						Flow.AddUnique(TPair<int32, int32>(Next, Node));
						continue;
					}
					Flow.AddUnique(TPair<int32, int32>(Node, Next));
					if (Mark[Next] == 0)
					{
						Visit(Next);
					}
				}
				Mark[Node] = 2;
			};
			for (int32 Local = 0; Local < Count; ++Local)
			{
				if (Mark[Local] == 0)
				{
					Visit(Local);
				}
			}

			TArray<TArray<int32>> Predecessors;
			Predecessors.SetNum(Count);
			for (const TPair<int32, int32>& Edge : Flow)
			{
				Predecessors[Edge.Value].AddUnique(Edge.Key);
			}

			TArray<int32> Layer;
			Layer.Init(INDEX_NONE, Count);
			TFunction<int32(int32)> GetLayer = [&GetLayer, &Layer, &Predecessors](int32 Node) -> int32
			{
				if (Layer[Node] == INDEX_NONE)
				{
					int32 Deepest = 0;
					for (const int32 Before : Predecessors[Node])
					{
						Deepest = FMath::Max(Deepest, GetLayer(Before) + 1);
					}
					Layer[Node] = Deepest;
				}
				return Layer[Node];
			};
			int32 LayerCount = 0;
			for (int32 Local = 0; Local < Count; ++Local)
			{
				LayerCount = FMath::Max(LayerCount, GetLayer(Local) + 1);
			}

			TArray<TArray<int32>> LocalColumns;
			LocalColumns.SetNum(LayerCount);
			for (int32 Local = 0; Local < Count; ++Local)
			{
				LocalColumns[Layer[Local]].Add(Local);
			}

			TArray<int32> RowOf;
			RowOf.Init(0, Count);
			for (TArray<int32>& Column : LocalColumns)
			{
				TArray<double> Barycentre;
				Barycentre.Init(0.0, Count);
				for (int32 Place = 0; Place < Column.Num(); ++Place)
				{
					const int32 Local = Column[Place];
					if (Predecessors[Local].IsEmpty())
					{
						// Nothing leads in: keep its place in tree order among the column
						Barycentre[Local] = Place;
						continue;
					}
					double Sum = 0.0;
					for (const int32 Before : Predecessors[Local])
					{
						Sum += RowOf[Before];
					}
					Barycentre[Local] = Sum / Predecessors[Local].Num();
				}
				Column.StableSort([&Barycentre](int32 A, int32 B)
				{
					return Barycentre[A] != Barycentre[B] ? Barycentre[A] < Barycentre[B] : A < B;
				});
				for (int32 Place = 0; Place < Column.Num(); ++Place)
				{
					RowOf[Column[Place]] = Place;
				}
			}

			TArray<TArray<int32>> Columns;
			for (const TArray<int32>& LocalColumn : LocalColumns)
			{
				TArray<int32>& Column = Columns.AddDefaulted_GetRef();
				for (const int32 Local : LocalColumn)
				{
					Column.Add(Children[Local]);
				}
			}
			return Columns;
		}

		/**
		 * sgAlignLayout's arrange(): pick the columns (held from the last layout, or layered), lay the children out
		 * first so their sizes are known, then align row baselines and column positions and grow the parent.
		 */
		void Arrange(int32 Parent)
		{
			const TArray<int32>& Children = Parent == INDEX_NONE ? TopLevel : Nodes[Parent].Children;
			if (Children.IsEmpty())
			{
				return;
			}

			const FGuid ParentID = Parent == INDEX_NONE ? FGuid() : Nodes[Parent].State->ID;
			TArray<TArray<int32>> Columns;
			const bool bHasHistory = Previous && (Parent == INDEX_NONE || Previous->Contains(ParentID) || PreviousParents.Contains(ParentID));
			if (bHasHistory)
			{
				// Surviving siblings keep their columns even when the child list changes; each added or reparented
				// child gets a column of its own on the right rather than being packed in among the others
				TMap<int32, TArray<int32>> ByColumn;
				TArray<int32> Additions;
				for (const int32 Child : Children)
				{
					const FPlacement* Old = Previous->Find(Nodes[Child].State->ID);
					if (Old == nullptr || Old->ParentID != ParentID)
					{
						Additions.Add(Child);
						continue;
					}
					ByColumn.FindOrAdd(Old->Column).Add(Child);
				}
				ByColumn.KeySort([](int32 A, int32 B) { return A < B; });
				for (TPair<int32, TArray<int32>>& Pair : ByColumn)
				{
					Pair.Value.StableSort([this](int32 A, int32 B)
					{
						return Previous->FindChecked(Nodes[A].State->ID).Row < Previous->FindChecked(Nodes[B].State->ID).Row;
					});
					Columns.Add(Pair.Value);
				}
				for (const int32 Addition : Additions)
				{
					Columns.AddDefaulted_GetRef().Add(Addition);
				}
			}
			else
			{
				Columns = MakeLayeredColumns(Parent, Children);
			}

			for (const int32 Child : Children)
			{
				Arrange(Child);
			}

			const double Top = Snap((Parent == INDEX_NONE ? 0.0 : ContainerHeaderHeight) + LayoutPad);
			TArray<double> RowHeights;
			for (const TArray<int32>& Column : Columns)
			{
				for (int32 Row = 0; Row < Column.Num(); ++Row)
				{
					if (RowHeights.Num() <= Row)
					{
						RowHeights.Add(0.0);
					}
					RowHeights[Row] = FMath::Max(RowHeights[Row], Nodes[Column[Row]].Size.Y);
				}
			}

			TArray<double> RowY;
			double Y = Top;
			for (const double Height : RowHeights)
			{
				RowY.Add(Y);
				Y += Snap(Height) + RowGap;
			}

			double X = LayoutPad;
			double Bottom = Top;
			for (int32 ColumnIndex = 0; ColumnIndex < Columns.Num(); ++ColumnIndex)
			{
				double ColumnWidth = 0.0;
				for (int32 Row = 0; Row < Columns[ColumnIndex].Num(); ++Row)
				{
					FNode& Child = Nodes[Columns[ColumnIndex][Row]];
					Child.Position = FVector2D(X, RowY[Row]);
					Child.Row = Row;
					Child.Column = ColumnIndex;
					Bottom = FMath::Max(Bottom, Child.Position.Y + Child.Size.Y);
					ColumnWidth = FMath::Max(ColumnWidth, Child.Size.X);
				}
				X += Snap(ColumnWidth) + ColumnGap;
			}

			// A container is sized by its children, so its own name does not widen it
			if (Parent != INDEX_NONE)
			{
				Nodes[Parent].Size = FVector2D(Snap(FMath::Max(GroupMinWidth, X - ColumnGap + LayoutPad)), Snap(FMath::Max(GroupMinHeight, Bottom + LayoutPad)));
			}
		}

		void MakeAbsolute(int32 Index, const FVector2D& ParentOrigin, TMap<const UStateTreeState*, FCard>& OutCards) const
		{
			const FNode& Node = Nodes[Index];
			FCard& Card = OutCards.Add(Node.State);
			Card.Position = ParentOrigin + Node.Position;
			Card.Size = Node.Size;
			Card.bContainer = !Node.Children.IsEmpty();
			Card.Depth = Node.Depth;
			Card.Column = Node.Column;
			Card.Row = Node.Row;
			const FVector2D Origin = Card.Position;
			for (const int32 Child : Node.Children)
			{
				MakeAbsolute(Child, Origin, OutCards);
			}
		}

		TArray<FNode> Nodes;
		TArray<int32> TopLevel;
		TMap<FGuid, int32> IndexByID;

		/** Keyed by the parent node index, INDEX_NONE for the top level. */
		TMap<int32, TArray<TPair<int32, int32>>> SiblingEdges;

		const TMap<FGuid, FPlacement>* Previous = nullptr;
		TSet<FGuid> PreviousParents;
	};
}

double Snap(double Value)
{
	return FMath::CeilToDouble(Value / Grid) * Grid;
}

double GetHeaderHeight(bool bContainer)
{
	return bContainer ? ContainerHeaderHeight : LeafHeaderHeight;
}

double GetLeafWidth(const UStateTreeState& State)
{
	// The name plus the card's 12-unit margins (24), as layout.js sizes it; the name sits under the asset tile
	return FMath::Max(LeafMinWidth, Snap(Private::MeasureNameWidth(State) + 24.0));
}

bool HasChildren(const UStateTreeState& State)
{
	for (const UStateTreeState* Child : State.Children)
	{
		if (Child)
		{
			return true;
		}
	}
	return false;
}

TMap<const UStateTreeState*, FCard> Compute(TConstArrayView<UStateTreeState*> Roots)
{
	return Compute(Roots, nullptr);
}

TMap<const UStateTreeState*, FCard> Compute(TConstArrayView<UStateTreeState*> Roots, const TMap<FGuid, FPlacement>* Previous)
{
	Private::FLayout Layout(Roots, Previous);
	return Layout.Run();
}
}

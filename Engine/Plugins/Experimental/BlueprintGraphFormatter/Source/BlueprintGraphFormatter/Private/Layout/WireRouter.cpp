// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "FormatterLayoutState.h"
#include "GraphGeometryProvider.h"

namespace BlueprintGraphFormatter
{
namespace Private
{
	/** How far below the nodes an under-route row sits, measured to the knot center. */
	constexpr float UnderRouteDrop = 4.f;
	/** A clear bus row this many rows above a target's row yields to that row, so the target gets a straight entry. */
	constexpr int32 StraightEntryWindowRows = 3;
	/** Rows scanned below the source before a bus is given up. */
	constexpr int32 MaxBusRows = 64;

	/** Every wire leaving one output pin, resolved through reroutes to the pins it really feeds. */
	struct FNet
	{
		int32 SourcePin = INDEX_NONE;
		TArray<int32> TargetPins;
		/** Existing reroutes on these wires. */
		TArray<int32> Knots;
		bool bExec = false;
		/** A wire into a merge reroute: the existing one the wire ends at, or INDEX_NONE. Its input pin is then the only target. */
		int32 TerminalKnot = INDEX_NONE;
		/** A wire into a merge reroute that is planned but does not exist yet. The only target is the pin the merge feeds. */
		bool bMergeVirtual = false;
		/** Where the merge reroute's input pin sits, set with TerminalKnot or bMergeVirtual. */
		FVector2f MergeInPos = FVector2f::ZeroVector;
	};

	/** One planned reroute: where its pin sits, what feeds it, and the pins it feeds directly. */
	struct FPlannedKnot
	{
		FVector2f Center = FVector2f::ZeroVector;
		int32 Parent = INDEX_NONE;
		TArray<int32> TargetPins;
	};

	struct FTarget
	{
		int32 Pin = INDEX_NONE;
		int32 Node = INDEX_NONE;
		FVector2f To = FVector2f::ZeroVector;
		/** Grid column where this target's reroute would sit, just left of the node. */
		float Column = 0.f;
	};

	bool SegmentIntersectsRect(const FVector2f& A, const FVector2f& B, const FSlateRect& R)
	{
		// Liang-Barsky clipping against the rectangle.
		float T0 = 0.f;
		float T1 = 1.f;
		const float Dx = B.X - A.X;
		const float Dy = B.Y - A.Y;
		const float P[4] = { -Dx, Dx, -Dy, Dy };
		const float Q[4] = { A.X - R.Left, R.Right - A.X, A.Y - R.Top, R.Bottom - A.Y };
		for (int32 i = 0; i < 4; ++i)
		{
			if (FMath::IsNearlyZero(P[i]))
			{
				if (Q[i] < 0.f)
				{
					return false;
				}
				continue;
			}
			const float T = Q[i] / P[i];
			if (P[i] < 0.f)
			{
				T0 = FMath::Max(T0, T);
			}
			else
			{
				T1 = FMath::Min(T1, T);
			}
			if (T0 > T1)
			{
				return false;
			}
		}
		return true;
	}

	/** A spline leaves and enters pins horizontally; three straight segments approximate it well enough for clearance tests. */
	void SplinePolyline(const FVector2f& From, const FVector2f& To, TArray<FVector2f>& Out)
	{
		Out.Reset();
		Out.Add(From);
		// Two knots stacked in one column make a vertical hop with no horizontal lead.
		if (To.X - From.X > 1.f)
		{
			const float Lead = FMath::Clamp((To.X - From.X) * 0.5f, 8.f, 48.f);
			Out.Add(From + FVector2f(Lead, 0.f));
			Out.Add(To - FVector2f(Lead, 0.f));
		}
		Out.Add(To);
	}

	struct FObstacleSet
	{
		TArray<FSlateRect> Rects;
		TArray<int32> Nodes;
		/** Nodes are hard: a wire through one is a defect. Reroutes and claimed rows are soft: avoided when possible. */
		TArray<bool> Hard;
		/** Footprints of the reroutes already planned. They are soft obstacles, but no new reroute may overlap one. */
		TArray<FSlateRect> Knots;

		void Add(const FSlateRect& Rect, int32 Node, bool bHard)
		{
			Rects.Add(Rect);
			Nodes.Add(Node);
			Hard.Add(bHard);
		}

		void AddKnot(const FSlateRect& Rect)
		{
			Add(Rect, INDEX_NONE, false);
			Knots.Add(Rect);
		}

		bool OverlapsKnot(const FSlateRect& R) const
		{
			return Knots.ContainsByPredicate([&R](const FSlateRect& Other)
			{
				return FSlateRect::DoRectanglesIntersect(Other, R);
			});
		}

		/** Distinct real nodes whose box (without wire clearance) meets R, not counting those in Ignore. */
		int32 CountNodesIn(const FSlateRect& R, const TSet<int32>& Ignore) const
		{
			TSet<int32> Seen;
			for (int32 i = 0; i < Rects.Num(); ++i)
			{
				if (Hard[i] && Nodes[i] != INDEX_NONE && !Ignore.Contains(Nodes[i]) && FSlateRect::DoRectanglesIntersect(Rects[i].ExtendBy(FMargin(-WireClearance)), R))
				{
					Seen.Add(Nodes[i]);
				}
			}
			return Seen.Num();
		}

		/** Returns the index into Rects of the first obstacle the path crosses, INDEX_NONE when clear. */
		int32 FirstBlocker(const TArray<FVector2f>& Path, const TSet<int32>& Ignore, bool bHardOnly) const
		{
			for (int32 i = 0; i < Rects.Num(); ++i)
			{
				if (Ignore.Contains(Nodes[i]) || (bHardOnly && !Hard[i]))
				{
					continue;
				}
				for (int32 s = 0; s + 1 < Path.Num(); ++s)
				{
					if (SegmentIntersectsRect(Path[s], Path[s + 1], Rects[i]))
					{
						return i;
					}
				}
			}
			return INDEX_NONE;
		}

		bool Overlaps(const FSlateRect& R, const TSet<int32>& Ignore, bool bHardOnly) const
		{
			for (int32 i = 0; i < Rects.Num(); ++i)
			{
				const FSlateRect& Other = Rects[i];
				if (Ignore.Contains(Nodes[i]) || (bHardOnly && !Hard[i]))
				{
					continue;
				}
				if (R.Left < Other.Right && Other.Left < R.Right && R.Top < Other.Bottom && Other.Top < R.Bottom)
				{
					return true;
				}
			}
			return false;
		}
	};

	/** The room a reroute whose pins sit at Center takes, with clearance, by the measured reroute geometry. */
	FSlateRect KnotRectAt(const FLayoutState& S, const FVector2f& Center)
	{
		const FVector2f TopLeft = S.KnotTopLeftFor(Center);
		const FVector2f BottomRight = TopLeft + S.Snapshot.KnotSize;
		return FSlateRect(TopLeft.X - WireClearance, TopLeft.Y - WireClearance, BottomRight.X + WireClearance, BottomRight.Y + WireClearance);
	}

	/** One hop of wire, left to right or straight up or down, against the obstacles. */
	bool HopClear(const FVector2f& From, const FVector2f& To, const FObstacleSet& Obstacles, const TSet<int32>& Ignore, bool bHardOnly, int32& OutBlocker)
	{
		OutBlocker = INDEX_NONE;
		if (To.X < From.X - 0.5f)
		{
			return false;
		}
		TArray<FVector2f> Poly;
		SplinePolyline(From, To, Poly);
		OutBlocker = Obstacles.FirstBlocker(Poly, Ignore, bHardOnly);
		return OutBlocker == INDEX_NONE;
	}

	/** True when the cubic the editor draws between the pins stays clear of the obstacles, using its own tangents. */
	bool DrawnCurveClear(const FLayoutState& S, const FVector2f& From, const FVector2f& To, const FObstacleSet& Obstacles, const TSet<int32>& Ignore)
	{
		const FVector2f Tangent = S.P.Spline.Tangent(From, To);
		constexpr int32 Steps = 48;
		TArray<FVector2f> Curve;
		for (int32 Step = 0; Step <= Steps; ++Step)
		{
			const float T = static_cast<float>(Step) / Steps;
			const float T2 = T * T;
			const float T3 = T2 * T;
			const float StartWeight = 2.f * T3 - 3.f * T2 + 1.f;
			const float EndWeight = 3.f * T2 - 2.f * T3;
			const float TangentWeight = T3 - 2.f * T2 + T + T3 - T2;
			Curve.Add(StartWeight * From + EndWeight * To + TangentWeight * Tangent);
		}
		return Obstacles.FirstBlocker(Curve, Ignore, false) == INDEX_NONE;
	}

	int32 KnotPin(const FLayoutState& S, int32 Knot, bool bOutput)
	{
		for (int32 PinIndex : S.Node(Knot).Pins)
		{
			if (S.Pin(PinIndex).bOutput == bOutput)
			{
				return PinIndex;
			}
		}
		return INDEX_NONE;
	}

	/** Exec nets first, then by source pin position, so the result never depends on node array order. */
	void CollectNets(const FLayoutState& S, TArray<FNet>& Out)
	{
		for (int32 NodeIndex = 0; NodeIndex < S.Snapshot.Nodes.Num(); ++NodeIndex)
		{
			const FFormatNode& Node = S.Node(NodeIndex);
			if (Node.Kind == EFormatNodeKind::Comment || Node.Kind == EFormatNodeKind::Knot || Node.Kind == EFormatNodeKind::Other)
			{
				continue;
			}
			for (int32 PinIndex : Node.Pins)
			{
				const FFormatPin& Pin = S.Pin(PinIndex);
				if (!Pin.bOutput || Pin.bHidden || Pin.LinkedTo.IsEmpty())
				{
					continue;
				}
				FNet Net;
				Net.SourcePin = PinIndex;
				Net.bExec = Pin.bExec;
				TArray<int32> Pending = Pin.LinkedTo;
				TSet<int32> Visited;
				while (!Pending.IsEmpty())
				{
					const int32 Linked = Pending.Pop();
					const int32 Owner = S.Pin(Linked).OwnerNode;
					if (S.Node(Owner).Kind != EFormatNodeKind::Knot)
					{
						Net.TargetPins.AddUnique(Linked);
						continue;
					}
					if (Visited.Contains(Owner))
					{
						continue;
					}
					Visited.Add(Owner);
					Net.Knots.Add(Owner);
					const int32 KnotOut = KnotPin(S, Owner, true);
					if (KnotOut != INDEX_NONE)
					{
						Pending.Append(S.Pin(KnotOut).LinkedTo);
					}
				}
				Out.Add(MoveTemp(Net));
			}
		}
		Out.Sort([&S](const FNet& A, const FNet& B)
		{
			if (A.bExec != B.bExec)
			{
				return A.bExec;
			}
			const FVector2f PA(S.PinX(A.SourcePin), S.PinY(A.SourcePin));
			const FVector2f PB(S.PinX(B.SourcePin), S.PinY(B.SourcePin));
			if (PA.X != PB.X)
			{
				return PA.X < PB.X;
			}
			if (PA.Y != PB.Y)
			{
				return PA.Y < PB.Y;
			}
			return S.Node(S.Pin(A.SourcePin).OwnerNode).Guid < S.Node(S.Pin(B.SourcePin).OwnerNode).Guid;
		});
	}

	bool TouchesFrozen(const FLayoutState& S, const FNet& Net)
	{
		bool bFrozen = S.Frozen[S.Pin(Net.SourcePin).OwnerNode];
		for (int32 Target : Net.TargetPins)
		{
			bFrozen |= S.Frozen[S.Pin(Target).OwnerNode];
		}
		for (int32 Knot : Net.Knots)
		{
			bFrozen |= S.Frozen[Knot];
		}
		return bFrozen;
	}

	/**
	 * An exec wire into a pin that other exec wires also reach, or one that runs through a merge reroute. The merge pass
	 * owns those wires: it gives them one shared reroute in front of the pin, so the router leaves them alone.
	 * An exec output pin carries one wire (the K2 schema allows one link), so an exec net has exactly one target and
	 * the net and the wire are the same thing.
	 */
	bool JoinsMerge(const FLayoutState& S, const FNet& Net)
	{
		for (int32 Knot : Net.Knots)
		{
			if (S.IsMergeKnot(Knot))
			{
				return true;
			}
		}
		if (!Net.bExec)
		{
			return false;
		}
		// Counted per pin, as the merge pass groups its sources: a node with several exec inputs fed once each is no merge.
		for (int32 Target : Net.TargetPins)
		{
			if (S.IncomingExecCountForPin(Target) >= 2)
			{
				return true;
			}
		}
		return false;
	}

	/**
	 * True when the reroute sits on an exec wire that runs back to an ancestor; the router only plans left to right.
	 * An exec reroute's output carries one wire, so a reroute on a loop wire serves no other target.
	 */
	bool OnLoopEdge(const FLayoutState& S, int32 Knot)
	{
		for (const FExecEdge& Edge : S.ExecEdges)
		{
			if (Edge.bLoop && Edge.Knots.Contains(Knot))
			{
				return true;
			}
		}
		return false;
	}

	/** True when a wire through this reroute goes on to a merge reroute or to an exec pin that other exec wires also reach. */
	bool LeadsToMerge(const FLayoutState& S, int32 FirstKnot)
	{
		TArray<int32> Pending;
		Pending.Add(FirstKnot);
		TSet<int32> Visited;
		while (!Pending.IsEmpty())
		{
			const int32 Knot = Pending.Pop();
			if (Visited.Contains(Knot))
			{
				continue;
			}
			Visited.Add(Knot);
			if (Knot != FirstKnot && S.IsMergeKnot(Knot))
			{
				return true;
			}
			const int32 Out = KnotPin(S, Knot, true);
			if (Out == INDEX_NONE)
			{
				continue;
			}
			for (int32 Linked : S.Pin(Out).LinkedTo)
			{
				const int32 Owner = S.Pin(Linked).OwnerNode;
				if (S.Node(Owner).Kind == EFormatNodeKind::Knot)
				{
					Pending.Add(Owner);
				}
				else if (S.Pin(Linked).bExec && S.IncomingExecCountForPin(Linked) >= 2)
				{
					return true;
				}
			}
		}
		return false;
	}

	/**
	 * An exec wire that ends at a merge reroute, whether it exists or the merge pass plans it this press. The merge reroute
	 * sits just left of the pin the wires join, so the wire into it is routed like any other: bent over about one node by
	 * reroutes. Out is the net up to the merge reroute. Returns false when the wire joins no merge reroute of this block.
	 */
	bool BuildMergeFeedNet(const FLayoutState& S, const FNet& Net, FNet& Out)
	{
		if (!Net.bExec || S.Pin(Net.SourcePin).LinkedTo.IsEmpty())
		{
			return false;
		}
		Out = FNet();
		Out.SourcePin = Net.SourcePin;
		Out.bExec = true;
		int32 Current = S.Pin(Net.SourcePin).LinkedTo[0];
		for (int32 Depth = 0; Depth <= S.Snapshot.Nodes.Num(); ++Depth)
		{
			const int32 Owner = S.Pin(Current).OwnerNode;
			if (S.Node(Owner).Kind != EFormatNodeKind::Knot)
			{
				if (S.IncomingExecCountForPin(Current) < 2)
				{
					return false;
				}
				for (const FNewMergeKnot& Merge : S.NewMergeKnots)
				{
					if (Merge.TargetPin == Current && Merge.SourcePins.Contains(Net.SourcePin))
					{
						Out.TargetPins = { Current };
						Out.bMergeVirtual = true;
						Out.MergeInPos = S.KnotCenterOf(Merge.Pos);
						return true;
					}
				}
				return false;
			}
			if (S.IsMergeKnot(Owner))
			{
				// A merge reroute travels with one block, so a feed from another block is a cross-block wire the merge pass owns.
				if (S.BlockOf[Owner] != S.BlockOf[S.Pin(Net.SourcePin).OwnerNode])
				{
					return false;
				}
				Out.TargetPins = { Current };
				Out.TerminalKnot = Owner;
				Out.MergeInPos = FVector2f(S.PinX(Current), S.PinY(Current));
				return true;
			}
			// A reroute that is not a merge carries one wire in and out; the one wire goes on through it.
			const int32 KnotOut = KnotPin(S, Owner, true);
			if (KnotOut == INDEX_NONE || S.Pin(KnotOut).LinkedTo.Num() != 1)
			{
				return false;
			}
			Out.Knots.AddUnique(Owner);
			Current = S.Pin(KnotOut).LinkedTo[0];
		}
		return false;
	}

	/**
	 * Lays the net's routed targets along one bus row: a drop from the source onto the row, a reroute at each target
	 * column with a riser into the pin, and no reroute for a last target that sits on the row itself. Returns false
	 * when any segment crosses an obstacle.
	 */
	bool PlanBus(const FLayoutState& S, const FVector2f& From, int32 SourceNode, const TSet<int32>& NetNodes, const TArray<FTarget>& Targets, float Row, float FirstColumn,
		const FObstacleSet& Obstacles, bool bHardOnly, int32 MaxSpanNodes, TArray<FPlannedKnot>& OutPlan)
	{
		OutPlan.Reset();
		TSet<int32> IgnoreSource;
		IgnoreSource.Add(SourceNode);

		const bool bDrop = FMath::Abs(From.Y - Row) > 0.5f;
		int32 Unused = INDEX_NONE;
		FVector2f Cursor = From;
		TSet<int32> CursorIgnore = IgnoreSource;
		int32 PreviousKnot = INDEX_NONE;
		// Planned knots join Obstacles only when the plan is claimed, so each new knot is also checked against the earlier planned ones.
		auto OverlapsPlannedKnot = [&S, &OutPlan](const FVector2f& Center)
		{
			const FSlateRect Rect = KnotRectAt(S, Center);
			return OutPlan.ContainsByPredicate([&S, &Rect](const FPlannedKnot& Planned)
			{
				return FSlateRect::DoRectanglesIntersect(KnotRectAt(S, Planned.Center), Rect);
			});
		};
		// A run of reroutes spans the real nodes in its columns; the wire's own source and consumers do not count.
		// More than the allowed number leaves the wire for the caller to report, as does a reroute overlapping another.
		auto SpansFewEnoughNodes = [&From, &Targets, &Obstacles, &OutPlan, &NetNodes, MaxSpanNodes]()
		{
			float Left = TNumericLimits<float>::Max();
			float Right = -TNumericLimits<float>::Max();
			float Top = From.Y;
			float Bottom = From.Y;
			for (const FPlannedKnot& Planned : OutPlan)
			{
				Left = FMath::Min(Left, Planned.Center.X);
				Right = FMath::Max(Right, Planned.Center.X);
				Top = FMath::Min(Top, Planned.Center.Y);
				Bottom = FMath::Max(Bottom, Planned.Center.Y);
			}
			for (const FTarget& Target : Targets)
			{
				Top = FMath::Min(Top, Target.To.Y);
				Bottom = FMath::Max(Bottom, Target.To.Y);
			}
			// A single reroute has a zero-width run, and the nodes in its column between the rows still count:
			// the wire drops past them.
			return OutPlan.IsEmpty() || Obstacles.CountNodesIn(FSlateRect(Left, Top, Right, Bottom), NetNodes) <= MaxSpanNodes;
		};
		if (bDrop && Targets[0].Column > FirstColumn + 0.5f)
		{
			FPlannedKnot Drop;
			Drop.Center = FVector2f(FirstColumn, Row);
			if (!HopClear(Cursor, Drop.Center, Obstacles, CursorIgnore, bHardOnly, Unused) || Obstacles.Overlaps(KnotRectAt(S, Drop.Center), IgnoreSource, bHardOnly) || Obstacles.OverlapsKnot(KnotRectAt(S, Drop.Center)))
			{
				return false;
			}
			PreviousKnot = OutPlan.Add(Drop);
			Cursor = Drop.Center;
			CursorIgnore.Reset();
		}

		for (int32 i = 0; i < Targets.Num(); )
		{
			const float Column = Targets[i].Column;
			int32 End = i;
			while (End < Targets.Num() && FMath::IsNearlyEqual(Targets[End].Column, Column))
			{
				++End;
			}
			const bool bLastColumn = End == Targets.Num();
			const bool bSingleOnRow = End - i == 1 && FMath::Abs(Targets[i].To.Y - Row) < 0.5f;
			if (bLastColumn && bSingleOnRow && PreviousKnot != INDEX_NONE)
			{
				// Straight into the pin from the previous reroute.
				TSet<int32> Ignore = CursorIgnore;
				Ignore.Add(Targets[i].Node);
				if (!HopClear(Cursor, Targets[i].To, Obstacles, Ignore, bHardOnly, Unused))
				{
					return false;
				}
				OutPlan[PreviousKnot].TargetPins.Add(Targets[i].Pin);
				return SpansFewEnoughNodes();
			}

			FPlannedKnot Knot;
			Knot.Center = FVector2f(Column, Row);
			Knot.Parent = PreviousKnot;
			if (!HopClear(Cursor, Knot.Center, Obstacles, CursorIgnore, bHardOnly, Unused) || Obstacles.Overlaps(KnotRectAt(S, Knot.Center), IgnoreSource, bHardOnly)
				|| Obstacles.OverlapsKnot(KnotRectAt(S, Knot.Center)) || OverlapsPlannedKnot(Knot.Center))
			{
				return false;
			}
			for (int32 t = i; t < End; ++t)
			{
				TSet<int32> Ignore;
				Ignore.Add(Targets[t].Node);
				if (!HopClear(Knot.Center, Targets[t].To, Obstacles, Ignore, bHardOnly, Unused))
				{
					return false;
				}
				Knot.TargetPins.Add(Targets[t].Pin);
			}
			PreviousKnot = OutPlan.Add(Knot);
			Cursor = Knot.Center;
			CursorIgnore.Reset();
			i = End;
		}
		return !OutPlan.IsEmpty() && SpansFewEnoughNodes();
	}

	/** Candidate bus rows in the order they are tried. */
	void BusRowCandidates(const FLayoutState& S, const FVector2f& From, int32 SourceNode, const TArray<FTarget>& Targets, const FObstacleSet& Obstacles, TArray<float>& OutRows)
	{
		OutRows.Reset();
		auto AddRow = [&OutRows](float Row)
		{
			for (float Existing : OutRows)
			{
				if (FMath::IsNearlyEqual(Existing, Row))
				{
					return;
				}
			}
			OutRows.Add(Row);
		};
		if (Targets.Num() == 1)
		{
			// One target: bend right after the source onto its row (WIRE-001), else run on the source row and drop at the end.
			AddRow(Targets[0].To.Y);
			AddRow(From.Y);
		}
		// Then scan down from the source: the first clear row under the nodes in the way. A target row a little
		// further down is tried first so that target gets a straight entry.
		const float Start = S.SnapUp(From.Y);
		// The scan ends just below the nodes in the wire's own columns and rows, followed down through nodes
		// stacked under them, so a detour never runs under chains the wire has nothing to do with.
		float MaxX = From.X;
		float MinY = From.Y;
		float Lowest = From.Y;
		TSet<int32> OwnNodes;
		OwnNodes.Add(SourceNode);
		for (const FTarget& Target : Targets)
		{
			MaxX = FMath::Max(MaxX, Target.To.X);
			MinY = FMath::Min(MinY, Target.To.Y);
			Lowest = FMath::Max(Lowest, Target.To.Y);
			OwnNodes.Add(Target.Node);
		}
		for (bool bGrew = true; bGrew; )
		{
			bGrew = false;
			for (int32 i = 0; i < Obstacles.Rects.Num(); ++i)
			{
				const FSlateRect& Rect = Obstacles.Rects[i];
				if (Obstacles.Hard[i] && !OwnNodes.Contains(Obstacles.Nodes[i]) && Rect.Right > From.X && Rect.Left < MaxX
					&& Rect.Bottom > Lowest && Rect.Top < Lowest + 2.f * S.P.GridSize)
				{
					Lowest = Rect.Bottom;
					bGrew = true;
				}
			}
		}
		// The hard-only attempt ignores reroute footprints, so rows past the last node are enough for every net.
		const int32 LastStep = FMath::Clamp(FMath::CeilToInt((Lowest - Start) / S.P.GridSize) + 2, 0, MaxBusRows - 1);
		for (int32 Step = 0; Step <= LastStep; ++Step)
		{
			const float Row = Start + Step * S.P.GridSize;
			for (const FTarget& Target : Targets)
			{
				if (Target.To.Y > Row + 0.5f && Target.To.Y <= Row + StraightEntryWindowRows * S.P.GridSize + 0.5f)
				{
					AddRow(Target.To.Y);
				}
			}
			AddRow(Row);
		}
	}

	/** True when the existing reroutes already form the planned tree, within tolerance, so nothing need change. */
	bool MatchesExisting(const FLayoutState& S, const FNet& Net, const TArray<FPlannedKnot>& Plan, const TArray<int32>& DirectTargets)
	{
		// A merge reroute that does not exist yet has no existing tree to match; reroutes on the merged wire are replaced by it.
		if (Net.bMergeVirtual)
		{
			return false;
		}
		if (Net.Knots.Num() != Plan.Num())
		{
			return false;
		}
		// A wire into a merge reroute ends at that reroute's pin, which counts as a real pin of the net.
		const auto EndsNet = [&S, &Net](int32 PinIndex)
		{
			const int32 Owner = S.Pin(PinIndex).OwnerNode;
			return S.Node(Owner).Kind != EFormatNodeKind::Knot || Owner == Net.TerminalKnot;
		};
		TSet<int32> ExistingDirect;
		for (int32 Linked : S.Pin(Net.SourcePin).LinkedTo)
		{
			if (EndsNet(Linked))
			{
				ExistingDirect.Add(Linked);
			}
		}
		if (ExistingDirect.Num() != DirectTargets.Num())
		{
			return false;
		}
		for (int32 Target : DirectTargets)
		{
			if (!ExistingDirect.Contains(Target))
			{
				return false;
			}
		}
		TArray<int32> Match;
		Match.Init(INDEX_NONE, Plan.Num());
		TArray<bool> Used;
		Used.Init(false, Net.Knots.Num());
		for (int32 i = 0; i < Plan.Num(); ++i)
		{
			for (int32 j = 0; j < Net.Knots.Num(); ++j)
			{
				// Compared by top-left, the way the router creates a reroute, so the real widget size cannot shift the match.
				const FVector2f PlannedPos = S.KnotTopLeftFor(Plan[i].Center);
				if (!Used[j] && S.Pos[Net.Knots[j]].Equals(PlannedPos, KeepTolerance))
				{
					Match[i] = j;
					Used[j] = true;
					break;
				}
			}
			if (Match[i] == INDEX_NONE)
			{
				return false;
			}
		}
		for (int32 i = 0; i < Plan.Num(); ++i)
		{
			const int32 Knot = Net.Knots[Match[i]];
			const int32 In = KnotPin(S, Knot, false);
			const int32 Out = KnotPin(S, Knot, true);
			if (In == INDEX_NONE || Out == INDEX_NONE || S.Pin(In).LinkedTo.Num() != 1)
			{
				return false;
			}
			const int32 Upstream = S.Pin(In).LinkedTo[0];
			if (Plan[i].Parent == INDEX_NONE ? Upstream != Net.SourcePin : S.Pin(Upstream).OwnerNode != Net.Knots[Match[Plan[i].Parent]])
			{
				return false;
			}
			TSet<int32> ExistingTargets;
			for (int32 Linked : S.Pin(Out).LinkedTo)
			{
				if (EndsNet(Linked))
				{
					ExistingTargets.Add(Linked);
				}
			}
			if (ExistingTargets.Num() != Plan[i].TargetPins.Num())
			{
				return false;
			}
			for (int32 Target : Plan[i].TargetPins)
			{
				if (!ExistingTargets.Contains(Target))
				{
					return false;
				}
			}
		}
		return true;
	}

	/** Claims the plan's reroutes and bus runs as soft obstacles, so later nets step onto other rows. */
	void ClaimPlan(const FLayoutState& S, const TArray<FPlannedKnot>& Plan, FObstacleSet& Obstacles)
	{
		const float RowHalf = FMath::Max(0.f, S.P.GridSize * 0.5f - WireClearance);
		for (const FPlannedKnot& Knot : Plan)
		{
			Obstacles.AddKnot(KnotRectAt(S, Knot.Center));
			if (Knot.Parent != INDEX_NONE)
			{
				const FVector2f& A = Plan[Knot.Parent].Center;
				const FVector2f& B = Knot.Center;
				Obstacles.Add(FSlateRect(FMath::Min(A.X, B.X), FMath::Min(A.Y, B.Y) - RowHalf, FMath::Max(A.X, B.X), FMath::Max(A.Y, B.Y) + RowHalf), INDEX_NONE, false);
			}
		}
	}

	/**
	 * How many real nodes meet the box from the Get's output pin to one consumer pin, over the rows the wire covers.
	 * Other consumers of the Get count too, since a wire behind them is as hard to follow as one behind any node.
	 */
	int32 NodesBetween(const FLayoutState& S, const FObstacleSet& Obstacles, const FVector2f& From, const FTarget& Target, int32 SourceNode)
	{
		// A consumer left of the Get is a wire the block layout owns, so it has no span to count.
		if (Target.To.X <= From.X)
		{
			return 0;
		}
		TSet<int32> Ignore;
		Ignore.Add(SourceNode);
		Ignore.Add(Target.Node);
		// A wire on one row still passes behind what that row crosses, so the box is never flat.
		const float Top = FMath::Min(From.Y, Target.To.Y) - 1.f;
		const float Bottom = FMath::Max(From.Y, Target.To.Y) + 1.f;
		return Obstacles.CountNodesIn(FSlateRect(From.X, Top, Target.To.X, Bottom), Ignore);
	}

	void RouteNet(FLayoutState& S, const FNet& Net, bool bCrossesBlocks, FObstacleSet& Obstacles, int32& Rerouted, int32& Unroutable)
	{
		const int32 SourceNode = S.Pin(Net.SourcePin).OwnerNode;
		const FVector2f From(S.PinX(Net.SourcePin), S.PinY(Net.SourcePin));
		// Reroute columns sit far enough from the end nodes that a knot never touches them.
		const float ColumnMargin = KnotColumnMargin(S);
		float FirstColumn = S.SnapUp(From.X + ColumnMargin);
		// Exec outputs of a Sequence or Branch drop in nested columns: the lowest pin nearest the node,
		// each pin above it one step right. The first output runs level and takes none.
		if (Net.bExec && S.P.bLayoutExecChains)
		{
			const TArray<int32>& ChildEdges = S.ExecChildEdges[SourceNode];
			for (int32 i = 1; i < ChildEdges.Num(); ++i)
			{
				if (S.ExecEdges[ChildEdges[i]].SourcePin == Net.SourcePin)
				{
					FirstColumn += (ChildEdges.Num() - 1 - i) * KnotColumnStep(S);
				}
			}
		}

		// A wire into a merge reroute drops onto the merge row, so it swings right of its first column by the editor's drop swing.
		// The merge pass keeps that room between the sources and the merge reroute.
		if (Net.bExec && (Net.TerminalKnot != INDEX_NONE || Net.bMergeVirtual))
		{
			constexpr float SwingPerUnit = ExecDropSwing / 1000.f;
			const float Rise = FMath::Min(FMath::Abs(Net.MergeInPos.Y - From.Y), 1000.f);
			FirstColumn = FMath::Max(FirstColumn, S.SnapUp(From.X + ColumnMargin + SwingPerUnit * Rise));
		}

		// A target too close for a reroute column keeps its direct wire: no column fits between the pins, so there is
		// no path to plan, and the exec layout holds elbow room wherever a bend is wanted. An exec wire on the source
		// row stays direct too; the chain layout owns that row. A data wire on the source row is routed when a node
		// sits on it. A wire between blocks whose target ended up left of its source is close by this test and stays
		// direct as well: blocks are not reshaped for each other's wires. With the chain layout switched off, exec
		// rows are the user's own, and a level exec wire is left on its row whatever sits there.
		TArray<FTarget> Routed;
		TArray<int32> Direct;
		for (int32 TargetPin : Net.TargetPins)
		{
			FTarget Target;
			Target.Pin = TargetPin;
			Target.Node = S.Pin(TargetPin).OwnerNode;
			Target.To = Net.bMergeVirtual ? Net.MergeInPos : FVector2f(S.PinX(TargetPin), S.PinY(TargetPin));
			Target.Column = S.SnapDown(Target.To.X - ColumnMargin);
			TSet<int32> Ignore;
			Ignore.Add(SourceNode);
			Ignore.Add(Target.Node);
			const bool bLevel = FMath::Abs(Target.To.Y - From.Y) < 0.5f;
			const bool bClose = Target.Column < FirstColumn - 0.5f;
			// A data wire with no node or reroute in front of it runs direct; a reroute is added only where one is in the way
			// (WIRE-002, WIRE-004).
			const bool bDataClear = !Net.bExec && Target.To.X >= From.X - 0.5f && DrawnCurveClear(S, From, Target.To, Obstacles, Ignore);
			// Every level exec wire stays direct, inside a block and between blocks alike: an exec row is never bent
			// around a node, whichever pass placed that node.
			if (bClose || (bLevel && Net.bExec) || bDataClear)
			{
				Direct.Add(TargetPin);
			}
			else
			{
				Routed.Add(Target);
			}
		}
		Routed.Sort([](const FTarget& A, const FTarget& B)
		{
			return A.Column != B.Column ? A.Column < B.Column : A.To.Y < B.To.Y;
		});

		// WIRE-005: the original keeps the consumers within the span, and at least one so it is never unread.
		// The rest become splits, and the core reruns with a copy of the Get in front of each.
		const bool bMaySplit = !Net.bExec && S.P.bDuplicateSingleNodeGetters && S.Node(SourceNode).bDuplicableGetter && Net.TargetPins.Num() > 1;
		// The input edges skip a hidden pin, the applier leaves an orphaned one alone, and a pin with several wires keeps their call order.
		auto CanSplit = [&S](int32 TargetPin) { return !S.Pin(TargetPin).bHidden && !S.Pin(TargetPin).bOrphaned && S.Pin(TargetPin).LinkedTo.Num() == 1; };
		auto Split = [&S, &Routed, &Direct, SourceNode](int32 TargetPin)
		{
			Routed.RemoveAll([TargetPin](const FTarget& Target) { return Target.Pin == TargetPin; });
			Direct.Remove(TargetPin);
			FGetterSplit Entry;
			Entry.SourceNode = SourceNode;
			Entry.TargetPin = TargetPin;
			S.GetterSplits.Add(Entry);
			S.Infos.Add(FString::Printf(TEXT("Read '%s' again beside a consumer too far from it (pin of '%s')."), *S.Node(SourceNode).DebugTitle, *S.Node(S.Pin(TargetPin).OwnerNode).DebugTitle));
		};
		if (bMaySplit)
		{
			struct FDistance
			{
				int32 Pin = INDEX_NONE;
				int32 Nodes = 0;
				FVector2f To = FVector2f::ZeroVector;
			};
			TArray<FDistance> Distances;
			for (int32 TargetPin : Net.TargetPins)
			{
				if (!CanSplit(TargetPin))
				{
					continue;
				}
				FTarget Target;
				Target.Pin = TargetPin;
				Target.Node = S.Pin(TargetPin).OwnerNode;
				Target.To = Net.bMergeVirtual ? Net.MergeInPos : FVector2f(S.PinX(TargetPin), S.PinY(TargetPin));
				Distances.Add({ TargetPin, NodesBetween(S, Obstacles, From, Target, SourceNode), Target.To });
			}
			// Nearest first, by the position and not by the pin order, so the same graph always keeps the same consumers.
			Distances.Sort([](const FDistance& A, const FDistance& B)
			{
				if (A.Nodes != B.Nodes)
				{
					return A.Nodes < B.Nodes;
				}
				return A.To.X != B.To.X ? A.To.X < B.To.X : A.To.Y < B.To.Y;
			});
			// A hidden or orphaned target keeps the original read, so every eligible one may take a copy.
			for (int32 i = Distances.Num() < Net.TargetPins.Num() ? 0 : 1; i < Distances.Num(); ++i)
			{
				if (Distances[i].Nodes > S.P.MaxRerouteSpanNodes)
				{
					Split(Distances[i].Pin);
				}
			}
		}

		TArray<FPlannedKnot> Plan;
		if (!Routed.IsEmpty())
		{
			bool bPlanned = false;
			while (true)
			{
				TSet<int32> NetNodes;
				NetNodes.Add(SourceNode);
				for (int32 TargetPin : Direct)
				{
					NetNodes.Add(S.Pin(TargetPin).OwnerNode);
				}
				for (const FTarget& Target : Routed)
				{
					NetNodes.Add(Target.Node);
				}
				TArray<float> Rows;
				BusRowCandidates(S, From, SourceNode, Routed, Obstacles, Rows);
				// Rows and reroutes claimed by earlier nets are avoided when possible, never a reason to give up.
				// The span limit is tried first; a wire that fits no row within it still gets reroutes, since a wire drawn behind nodes is worse.
				for (int32 Attempt = 0; Attempt < 2 && !bPlanned; ++Attempt)
				{
					for (float Row : Rows)
					{
						if (PlanBus(S, From, SourceNode, NetNodes, Routed, Row, FirstColumn, Obstacles, Attempt == 1, S.P.MaxRerouteSpanNodes, Plan))
						{
							bPlanned = true;
							break;
						}
					}
				}
				// No path for the whole bus: the farthest consumer is read again and the rest are planned without it.
				int32 SplitPin = INDEX_NONE;
				for (int32 RoutedIndex = Routed.Num() - 1; RoutedIndex >= 0 && SplitPin == INDEX_NONE; --RoutedIndex)
				{
					SplitPin = CanSplit(Routed[RoutedIndex].Pin) ? Routed[RoutedIndex].Pin : INDEX_NONE;
				}
				const bool bCanSplitMore = bMaySplit && Routed.Num() + Direct.Num() >= 2 && SplitPin != INDEX_NONE;
				// Nothing to read again and no row within the span limit: the farthest reach that still avoids every node.
				for (int32 Attempt = 0; Attempt < 2 && !bPlanned && !bCanSplitMore; ++Attempt)
				{
					for (float Row : Rows)
					{
						if (PlanBus(S, From, SourceNode, NetNodes, Routed, Row, FirstColumn, Obstacles, Attempt == 1, TNumericLimits<int32>::Max(), Plan))
						{
							bPlanned = true;
							break;
						}
					}
				}
				if (bPlanned || !bMaySplit || Routed.Num() + Direct.Num() < 2 || SplitPin == INDEX_NONE)
				{
					break;
				}
				Split(SplitPin);
				if (Routed.IsEmpty())
				{
					Plan.Reset();
					bPlanned = true;
					break;
				}
			}
			if (!bPlanned)
			{
				Plan.Reset();
				// The net's disposable reroutes are removed with the plan, so the wires run direct and the note says so.
				S.Notes.Add(FString::Printf(TEXT("No clear reroute path from '%s'; %d wire(s) run direct and the net's existing reroutes are removed."), *S.Node(SourceNode).DebugTitle, Routed.Num()));
				++Unroutable;
				for (const FTarget& Target : Routed)
				{
					Direct.Add(Target.Pin);
				}
			}
		}

		ClaimPlan(S, Plan, Obstacles);
		if (Plan.IsEmpty())
		{
			return;
		}

		FNewReroute Reroute;
		Reroute.SourcePin = Net.SourcePin;
		for (const FPlannedKnot& Knot : Plan)
		{
			FNewRerouteKnot New;
			New.Pos = S.KnotTopLeftFor(Knot.Center);
			New.Parent = Knot.Parent;
			New.TargetPins = Knot.TargetPins;
			// The merge reroute this knot feeds is created in the same press, so the knot names its pin and not the reroute.
			if (Net.bMergeVirtual && !Knot.TargetPins.IsEmpty())
			{
				New.MergeTargetPin = Knot.TargetPins[0];
				New.TargetPins.Reset();
			}
			Reroute.Knots.Add(MoveTemp(New));
		}
		// The plan counts the same whether the reroutes exist yet or not. Existing reroutes are only matched against it.
		const bool bKept = MatchesExisting(S, Net, Plan, Direct);
		if (bKept)
		{
			for (int32 Knot : Net.Knots)
			{
				S.KeptKnots[Knot] = true;
			}
		}
		else
		{
			S.Infos.Add(FString::Printf(TEXT("Rerouted %d wire(s) from '%s' with %d reroute(s)%s."),
				Routed.Num(), *S.Node(SourceNode).DebugTitle, Plan.Num(), Net.Knots.IsEmpty() ? TEXT("") : TEXT(", replacing the old ones")));
			++Rerouted;
		}
		S.NewReroutes.Add(MoveTemp(Reroute));
		S.NewRerouteKept.Add(bKept);
		// Knots on a wire between blocks are placed after stacking and never move again.
		S.NewRerouteBlock.Add(bCrossesBlocks ? INDEX_NONE : S.BlockOf[SourceNode]);
	}
}

void MarkDisposableReroutes(FLayoutState& S)
{
	using namespace Private;
	const int32 Num = S.Snapshot.Nodes.Num();
	S.DisposableKnots.Init(false, Num);
	S.KeptKnots.Init(false, Num);
	if (!S.P.bRouteWires)
	{
		return;
	}
	TArray<FNet> Nets;
	CollectNets(S, Nets);
	for (const FNet& Net : Nets)
	{
		if (TouchesFrozen(S, Net))
		{
			continue;
		}
		const bool bJoinsMerge = JoinsMerge(S, Net);
		for (int32 Knot : Net.Knots)
		{
			// A merge reroute carries several wires at once; removing it would drop every path but one. It stays.
			// A reroute on a loop wire stays too: that wire runs right to left, which the router never plans.
			if (S.IsMergeKnot(Knot) || OnLoopEdge(S, Knot))
			{
				continue;
			}
			// On a net that joins a merge only the reroutes on the merged wire go, replaced by the merge pass's one reroute
			// in front of the pin. The router never plans such a net, so its other reroutes stay and are spread on their wires.
			if (bJoinsMerge && !LeadsToMerge(S, Knot))
			{
				continue;
			}
			S.DisposableKnots[Knot] = true;
		}
	}
	// A reroute with nothing wired into it carries no wire; it goes too.
	for (int32 NodeIndex = 0; NodeIndex < Num; ++NodeIndex)
	{
		if (S.Node(NodeIndex).Kind != EFormatNodeKind::Knot || S.Frozen[NodeIndex])
		{
			continue;
		}
		const int32 In = KnotPin(S, NodeIndex, false);
		if (In == INDEX_NONE || S.Pin(In).LinkedTo.IsEmpty())
		{
			S.DisposableKnots[NodeIndex] = true;
		}
	}
}

void RouteWiresAroundNodes(FLayoutState& S, EWireRouteScope Scope)
{
	using namespace Private;
	if (!S.P.bRouteWires)
	{
		return;
	}

	// Blocks stack after the within-block pass, so another block's nodes sit at spots they will leave. A wire
	// inside a block is planned against that block alone; the plan then cannot depend on where the others start.
	const bool bPerBlock = Scope == EWireRouteScope::WithinBlocks && S.P.bStackEventBlocks && !S.Snapshot.bSelectionScope;
	auto FillObstacles = [&S, bPerBlock](FObstacleSet& Set, int32 Block)
	{
		for (int32 NodeIndex = 0; NodeIndex < S.Snapshot.Nodes.Num(); ++NodeIndex)
		{
			const EFormatNodeKind Kind = S.Node(NodeIndex).Kind;
			// A node that belongs to no block stays where it is when blocks stack, so it obstructs every block's wires.
			if (Kind == EFormatNodeKind::Comment || (bPerBlock && S.BlockOf[NodeIndex] != Block && S.BlockOf[NodeIndex] != INDEX_NONE))
			{
				continue;
			}
			if (Kind == EFormatNodeKind::Knot)
			{
				if (S.Snapshot.DeadKnots.Contains(NodeIndex))
				{
					continue;
				}
				// Only reroutes outside the router's reach are in the way (frozen content). The router's own are
				// invisible to planning: they are rebuilt or matched against the plan, never routed around.
				if (!S.IsDisposable(NodeIndex))
				{
					const FSlateRect KnotRect = S.Rect(NodeIndex).ExtendBy(FMargin(WireClearance));
					Set.Add(KnotRect, NodeIndex, false);
					Set.Knots.Add(KnotRect);
				}
				continue;
			}
			Set.Add(S.Rect(NodeIndex).ExtendBy(FMargin(WireClearance)), NodeIndex, true);
		}
		// Plans from the earlier pass, matched or not, claim their spots. A per-block set only holds its own claims.
		if (bPerBlock)
		{
			return;
		}
		for (const FNewReroute& Reroute : S.NewReroutes)
		{
			for (const FNewRerouteKnot& Knot : Reroute.Knots)
			{
				Set.AddKnot(KnotRectAt(S, S.KnotCenterOf(Knot.Pos)));
			}
		}
		for (const FNewMergeKnot& Merge : S.NewMergeKnots)
		{
			Set.AddKnot(KnotRectAt(S, S.KnotCenterOf(Merge.Pos)));
		}
	};
	FObstacleSet SharedObstacles;
	if (!bPerBlock)
	{
		FillObstacles(SharedObstacles, INDEX_NONE);
	}
	TMap<int32, FObstacleSet> BlockObstacles;

	TArray<FNet> Nets;
	CollectNets(S, Nets);
	int32 Rerouted = 0;
	int32 Unroutable = 0;
	for (const FNet& Net : Nets)
	{
		// A net kept whole by the disposal pass (a frozen end, a merge, or a reroute on a loop wire) is never planned,
		// so no planned reroute can ever sit beside a kept one on the same wire.
		bool bOnLoop = false;
		for (int32 Knot : Net.Knots)
		{
			bOnLoop |= OnLoopEdge(S, Knot);
		}
		if (TouchesFrozen(S, Net) || bOnLoop)
		{
			continue;
		}
		// A wire into a merge reroute is planned up to that reroute, which sits in front of the pin the wires join. Any other wire that
		// joins a merge stays as the merge pass left it.
		FNet FeedNet;
		const bool bFeedsMerge = JoinsMerge(S, Net) && BuildMergeFeedNet(S, Net, FeedNet);
		if (JoinsMerge(S, Net) && !bFeedsMerge)
		{
			continue;
		}
		const FNet& Planned = bFeedsMerge ? FeedNet : Net;
		// A net between two blocks waits for the pass after block stacking, when both ends are final. The merge pass joins
		// only wires of one block.
		const int32 SourceBlock = S.BlockOf[S.Pin(Net.SourcePin).OwnerNode];
		bool bCrossesBlocks = false;
		for (int32 Target : Net.TargetPins)
		{
			bCrossesBlocks |= !bFeedsMerge && S.BlockOf[S.Pin(Target).OwnerNode] != SourceBlock;
		}
		if (bCrossesBlocks != (Scope == EWireRouteScope::AcrossBlocks))
		{
			continue;
		}
		FObstacleSet* Obstacles = &SharedObstacles;
		if (bPerBlock)
		{
			Obstacles = BlockObstacles.Find(SourceBlock);
			if (!Obstacles)
			{
				Obstacles = &BlockObstacles.Add(SourceBlock);
				FillObstacles(*Obstacles, SourceBlock);
			}
		}
		RouteNet(S, Planned, bCrossesBlocks, *Obstacles, Rerouted, Unroutable);
	}
	if (Unroutable > 0)
	{
		S.Notes.Add(FString::Printf(TEXT("Wire routing: %d pin(s) have wires that still cross a node; no clear reroute path was found for them."), Unroutable));
	}
}

void FinishRerouteRemoval(FLayoutState& S)
{
	for (int32 NodeIndex = 0; NodeIndex < S.Snapshot.Nodes.Num(); ++NodeIndex)
	{
		if (S.IsDisposable(NodeIndex) && !S.KeptKnots[NodeIndex])
		{
			S.KnotsToRemove.AddUnique(NodeIndex);
		}
	}
}

} // namespace BlueprintGraphFormatter

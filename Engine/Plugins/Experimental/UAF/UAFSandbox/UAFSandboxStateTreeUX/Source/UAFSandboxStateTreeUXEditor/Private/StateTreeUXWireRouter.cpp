// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateTreeUXWireRouter.h"

#include "Algo/BinarySearch.h"
#include "Algo/Reverse.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace UE::UAF::StateTreeUX::WireRouter
{
namespace Private
{
	constexpr double Epsilon = 0.001;
	constexpr double Unreachable = 1.0e300;

	/** sgLaneHalf's two widths: half a lane gap for a bare wire, a pip radius and 4 for one carrying pips. */
	constexpr double BareLaneHalf = LaneGap / 2.0;
	constexpr double PipLaneHalf = 6.0 + 4.0;

	/** route.js keeps the 48 cheapest ports per end, and gives sgUntwist 24 attempts. */
	constexpr int32 MaxPortCandidates = 48;
	constexpr int32 MaxUntwistAttempts = 24;

	/**
	 * route.js has no clock. These keep a big tree inside an editor frame: once one order has routed, further orders
	 * and untwist attempts stop when their budget is spent. A wire is never dropped to save time.
	 */
	constexpr double OrderBudgetSeconds = 0.045;
	constexpr double FailedOrderBudgetSeconds = 0.2;
	constexpr double UntwistBudgetSeconds = 0.02;

	/** route.js's round(): every coordinate lives on a thousandth, so equal positions compare equal. */
	double Round3(double Value)
	{
		return FMath::FloorToDouble(Value * 1000.0 + 0.5) / 1000.0;
	}

	/** JavaScript's Math.round, which rounds halves up (towards +infinity) on both sides of zero. */
	double RoundHalfUp(double Value)
	{
		return FMath::FloorToDouble(Value + 0.5);
	}

	struct FRect
	{
		double Left = 0.0;
		double Top = 0.0;
		double Right = 0.0;
		double Bottom = 0.0;
		int32 Id = INDEX_NONE;
	};

	/** A leg of a wire already laid: Coord is its y if horizontal, its x if vertical; Lo..Hi is its extent along it. */
	struct FSegment
	{
		double Coord = 0.0;
		double Lo = 0.0;
		double Hi = 0.0;
		double Lane = 0.0;
	};

	enum class ESide : uint8
	{
		Right,
		Left,
		Bottom,
		Top,
	};

	/** A place on a card a wire may attach: the point on the face, the end of its stub, and what choosing it costs. */
	struct FCandidate
	{
		FVector2D Point = FVector2D::ZeroVector;
		FVector2D StubEnd = FVector2D::ZeroVector;

		/** 0 when the stub runs horizontally (left or right face), 1 when vertically. */
		int32 Axis = 0;
		double Cost = 0.0;
		ESide Side = ESide::Right;
	};

	/** Holds one end of a wire to a given point (sgUntwist's swapped ports). */
	struct FPin
	{
		bool bSource = true;
		FVector2D Point = FVector2D::ZeroVector;
	};

	struct FInterval
	{
		double Lo = 0.0;
		double Hi = 0.0;
	};

	struct FOpen
	{
		double Score = 0.0;
		double G = 0.0;
		int32 State = 0;

		// Among equal estimates the deeper state first: on the plateaus a grid of equal-length paths makes, that walks
		// one path through instead of widening the whole front, and any of them is as cheap as the others
		bool operator<(const FOpen& Other) const
		{
			return Score != Other.Score ? Score < Other.Score : G > Other.G;
		}
	};

	bool IsInside(const FVector2D& Point, const FRect& Rect)
	{
		return Point.X > Rect.Left + Epsilon && Point.X < Rect.Right - Epsilon && Point.Y > Rect.Top + Epsilon && Point.Y < Rect.Bottom - Epsilon;
	}

	bool Intersects(const FVector2D& A, const FVector2D& B, const FRect& Rect)
	{
		if (FMath::Abs(A.X - B.X) < Epsilon)
		{
			return A.X > Rect.Left + Epsilon && A.X < Rect.Right - Epsilon && FMath::Max(A.Y, B.Y) > Rect.Top + Epsilon && FMath::Min(A.Y, B.Y) < Rect.Bottom - Epsilon;
		}
		return A.Y > Rect.Top + Epsilon && A.Y < Rect.Bottom - Epsilon && FMath::Max(A.X, B.X) > Rect.Left + Epsilon && FMath::Min(A.X, B.X) < Rect.Right - Epsilon;
	}

	bool Overlaps(const FRect& A, const FRect& B)
	{
		return A.Left <= B.Right && A.Right >= B.Left && A.Top <= B.Bottom && A.Bottom >= B.Top;
	}

	/** Drops repeated points and collapses collinear runs: a zero-length leg draws an arrowhead pointing nowhere. */
	TArray<FVector2D> Tidy(TConstArrayView<FVector2D> Points)
	{
		TArray<FVector2D> Out;
		for (const FVector2D& Point : Points)
		{
			if (!Out.IsEmpty() && FMath::Abs(Out.Last().X - Point.X) < Epsilon && FMath::Abs(Out.Last().Y - Point.Y) < Epsilon)
			{
				continue;
			}
			Out.Add(FVector2D(Round3(Point.X), Round3(Point.Y)));
		}
		for (int32 Index = Out.Num() - 2; Index > 0; --Index)
		{
			const FVector2D& A = Out[Index - 1];
			const FVector2D& B = Out[Index];
			const FVector2D& C = Out[Index + 1];
			const bool bCollinear = (FMath::Abs(A.X - B.X) < Epsilon && FMath::Abs(B.X - C.X) < Epsilon) || (FMath::Abs(A.Y - B.Y) < Epsilon && FMath::Abs(B.Y - C.Y) < Epsilon);
			if (bCollinear)
			{
				Out.RemoveAt(Index);
			}
		}
		return Out;
	}

	/**
	 * Every pair of wires whose legs cross, one entry per crossing (sgCrossingPairs). A horizontal and a vertical leg
	 * cross when each passes strictly through the other's span; the half-unit insets keep two wires meeting at a port
	 * from counting, since that is one junction rather than a crossing.
	 */
	TArray<TPair<int32, int32>> GetCrossingPairs(TConstArrayView<TArray<FVector2D>> Routes)
	{
		struct FLeg
		{
			int32 Wire;
			FVector2D A;
			FVector2D B;
			bool bHorizontal;
		};
		TArray<FLeg> Legs;
		for (int32 Wire = 0; Wire < Routes.Num(); ++Wire)
		{
			const TArray<FVector2D>& Points = Routes[Wire];
			for (int32 Index = 1; Index < Points.Num(); ++Index)
			{
				Legs.Add({ Wire, Points[Index - 1], Points[Index], FMath::Abs(Points[Index - 1].Y - Points[Index].Y) < Epsilon });
			}
		}

		TArray<TPair<int32, int32>> Pairs;
		for (int32 I = 0; I < Legs.Num(); ++I)
		{
			for (int32 J = I + 1; J < Legs.Num(); ++J)
			{
				const FLeg& S = Legs[I];
				const FLeg& T = Legs[J];
				if (S.Wire == T.Wire || S.bHorizontal == T.bHorizontal)
				{
					continue;
				}
				const FLeg& H = S.bHorizontal ? S : T;
				const FLeg& V = S.bHorizontal ? T : S;
				if (V.A.X > FMath::Min(H.A.X, H.B.X) + 0.5 && V.A.X < FMath::Max(H.A.X, H.B.X) - 0.5 && H.A.Y > FMath::Min(V.A.Y, V.B.Y) + 0.5 && H.A.Y < FMath::Max(V.A.Y, V.B.Y) - 0.5)
				{
					Pairs.Emplace(S.Wire, T.Wire);
				}
			}
		}
		return Pairs;
	}

	class FRouter
	{
	public:
		FRouter(TConstArrayView<FNode> InNodes, TConstArrayView<FEdge> InEdges)
			: Nodes(InNodes)
			, Edges(InEdges)
		{
			Ancestors.SetNum(Nodes.Num());
			for (int32 Index = 0; Index < Nodes.Num(); ++Index)
			{
				// Nearest first, as stateTree/model.js's ancestors() returns them
				for (int32 Parent = Nodes[Index].Parent; Nodes.IsValidIndex(Parent); Parent = Nodes[Parent].Parent)
				{
					Ancestors[Index].Add(Parent);
					if (Ancestors[Index].Num() > Nodes.Num())
					{
						break;
					}
				}
			}
			for (const FEdge& Edge : Edges)
			{
				EdgeKeys.Add(MakeKey(Edge.Source, Edge.Target));
			}

			// boundsOf(): the drawing's extent with room round the outside, for wires between top-level cards
			if (!Nodes.IsEmpty())
			{
				double Left = TNumericLimits<double>::Max();
				double Top = TNumericLimits<double>::Max();
				double Width = TNumericLimits<double>::Lowest();
				double Height = TNumericLimits<double>::Lowest();
				for (const FNode& Node : Nodes)
				{
					Left = FMath::Min(Left, Node.Position.X);
					Top = FMath::Min(Top, Node.Position.Y);
					Width = FMath::Max(Width, Node.Position.X + Node.Size.X);
					Height = FMath::Max(Height, Node.Position.Y + Node.Size.Y);
				}
				Canvas.Left = FMath::Min(0.0, Left - 80.0);
				Canvas.Top = FMath::Min(0.0, Top - 80.0);
				Canvas.Right = Width + 80.0;
				Canvas.Bottom = Height + 80.0;
			}
		}

		bool IsRoutable(int32 EdgeIndex) const
		{
			const FEdge& Edge = Edges[EdgeIndex];
			return Nodes.IsValidIndex(Edge.Source) && Nodes.IsValidIndex(Edge.Target) && Edge.Source != Edge.Target;
		}

		/**
		 * sgRouteStable: one wire around every card in the way and every wire already in Routes (indexed by edge; an
		 * empty entry is not laid). Widen steps the region out that many containers past the lowest common one, the
		 * last resort for a wire boxed in. Returns false when no port or no path is clear.
		 */
		bool RouteOne(int32 EdgeIndex, const TArray<TArray<FVector2D>>& Routes, const FPin* Pin, bool bFlip, int32 Widen, TArray<FVector2D>& OutPoints)
		{
			OutPoints.Reset();
			if (!IsRoutable(EdgeIndex))
			{
				return false;
			}
			const FEdge& Edge = Edges[EdgeIndex];
			CurrentEdge = &Edge;
			bCurrentFlip = bFlip;
			const TArray<int32>& SourceAncestors = Ancestors[Edge.Source];
			const TArray<int32>& TargetAncestors = Ancestors[Edge.Target];

			// The route is drawn in the interior of the container both ends live in, which keeps a wire between two
			// siblings out of the margins of the whole graph
			int32 Common = GetCommonAncestor(Edge);
			for (int32 Step = 0; Step < Widen && Common != INDEX_NONE; ++Step)
			{
				Common = Nodes[Common].Parent;
			}
			if (Nodes.IsValidIndex(Common))
			{
				const FNode& Parent = Nodes[Common];
				Region.Left = Parent.Position.X + 2.0;
				Region.Top = Parent.Position.Y + Parent.HeaderHeight + 4.0;
				Region.Right = Parent.Position.X + Parent.Size.X - 2.0;
				Region.Bottom = Parent.Position.Y + Parent.Size.Y - 2.0;
			}
			else
			{
				Region = Canvas;
			}

			// An ancestor of either end is in the way across its header only, because the wire lives inside it; every
			// other card is in the way box and all. Obstacles nowhere near the region cannot touch anything in it.
			Obstacles.Reset();
			Xs.Reset();
			Ys.Reset();
			Xs.Add(Region.Left);
			Xs.Add(Region.Right);
			Ys.Add(Region.Top);
			Ys.Add(Region.Bottom);
			FRect Near = Region;
			Near.Left -= Stub + Inflation + 2.0;
			Near.Top -= Stub + Inflation + 2.0;
			Near.Right += Stub + Inflation + 2.0;
			Near.Bottom += Stub + Inflation + 2.0;
			for (int32 Id = 0; Id < Nodes.Num(); ++Id)
			{
				const FNode& Node = Nodes[Id];
				FRect Box;
				Box.Id = Id;
				if (SourceAncestors.Contains(Id) || TargetAncestors.Contains(Id))
				{
					if (!Node.bCompound)
					{
						continue;
					}
					Box.Left = Node.Position.X - 4.0;
					Box.Right = Node.Position.X + Node.Size.X + 4.0;
					Box.Top = Node.Position.Y - 4.0;
					Box.Bottom = Node.Position.Y + Node.HeaderHeight + 4.0;
				}
				else
				{
					Box.Left = Node.Position.X - Inflation;
					Box.Right = Node.Position.X + Node.Size.X + Inflation;
					Box.Top = Node.Position.Y - Inflation;
					Box.Bottom = Node.Position.Y + Node.Size.Y + Inflation;
				}
				// Grid lines a further 6 out, so a wire passes 12 off a card
				Xs.Add(Box.Left - Inflation);
				Xs.Add(Box.Right + Inflation);
				Ys.Add(Box.Top - Inflation);
				Ys.Add(Box.Bottom + Inflation);
				if (Overlaps(Box, Near))
				{
					Obstacles.Add(Box);
				}
			}

			Lane = GetLaneHalf(Edge.Members);
			Horizontal.Reset();
			Vertical.Reset();
			Occupied.Reset();
			for (int32 Other = 0; Other < Routes.Num(); ++Other)
			{
				const TArray<FVector2D>& Points = Routes[Other];
				if (Other == EdgeIndex || Points.Num() < 2)
				{
					continue;
				}
				const double Theirs = GetLaneHalf(Edges[Other].Members);
				Occupied.Add(Points[0]);
				Occupied.Add(Points.Last());
				for (int32 Index = 1; Index < Points.Num(); ++Index)
				{
					const FVector2D& A = Points[Index - 1];
					const FVector2D& B = Points[Index];
					if (FMath::Abs(A.Y - B.Y) < Epsilon)
					{
						Horizontal.Add({ A.Y, FMath::Min(A.X, B.X), FMath::Max(A.X, B.X), Theirs });
					}
					else
					{
						Vertical.Add({ A.X, FMath::Min(A.Y, B.Y), FMath::Max(A.Y, B.Y), Theirs });
					}
				}
			}
			Horizontal.Sort([](const FSegment& A, const FSegment& B) { return A.Coord < B.Coord; });
			Vertical.Sort([](const FSegment& A, const FSegment& B) { return A.Coord < B.Coord; });

			GetPorts(Edge.Source, Edge.Target, true, Pin, Starts);
			GetPorts(Edge.Target, Edge.Source, false, Pin, Ends);
			if (Starts.IsEmpty() || Ends.IsEmpty())
			{
				return false;
			}

			for (const TArray<FCandidate>* Candidates : { &Starts, &Ends })
			{
				for (const FCandidate& Candidate : *Candidates)
				{
					Xs.Add(Candidate.StubEnd.X);
					Ys.Add(Candidate.StubEnd.Y);
				}
			}

			// Existing lanes, and the lanes beside them as far off as the two wires together need, let a new parallel
			// wire stay distinct without nudging either end. A row a plain lane gap from a pip run would be a row the
			// search may never travel along. The wire's own coordinate is offered too: where they do not overlap it is free.
			for (const FSegment& Segment : Horizontal)
			{
				const double Step = Lane + Segment.Lane;
				Ys.Add(Segment.Coord - Step);
				Ys.Add(Segment.Coord);
				Ys.Add(Segment.Coord + Step);
			}
			for (const FSegment& Segment : Vertical)
			{
				const double Step = Lane + Segment.Lane;
				Xs.Add(Segment.Coord - Step);
				Xs.Add(Segment.Coord);
				Xs.Add(Segment.Coord + Step);
			}
			FinishLines(Xs, Region.Left, Region.Right);
			FinishLines(Ys, Region.Top, Region.Bottom);
			Nx = Xs.Num();
			Ny = Ys.Num();
			if (Nx < 1 || Ny < 1)
			{
				return false;
			}
			const int32 CellCount = Nx * Ny;
			PrepareSearch(CellCount);

			// A search state is a grid point and the axis it was reached along, so a corner can be priced
			Heap.Reset();
			for (int32 Index = 0; Index < Starts.Num(); ++Index)
			{
				const FCandidate& Start = Starts[Index];
				const int32 Cell = FindCell(Start.StubEnd);
				if (Cell == INDEX_NONE || !IsClear(Cell))
				{
					continue;
				}
				const int32 State = Cell * 2 + Start.Axis;
				if (Start.Cost < GetDist(State))
				{
					SetState(State, Start.Cost, INDEX_NONE, Index);
					Heap.HeapPush({ Start.Cost + GetHeuristic(Cell), Start.Cost, State });
				}
			}

			Goals.Reset();
			for (int32 Index = 0; Index < Ends.Num(); ++Index)
			{
				const int32 Cell = FindCell(Ends[Index].StubEnd);
				if (Cell == INDEX_NONE)
				{
					continue;
				}
				const int32* Existing = Goals.Find(Cell);
				if (Existing == nullptr || Ends[Index].Cost < Ends[*Existing].Cost)
				{
					Goals.Add(Cell, Index);
				}
			}

			int32 Winner = INDEX_NONE;
			int32 EndIndex = INDEX_NONE;
			double Best = Unreachable;
			while (!Heap.IsEmpty())
			{
				FOpen Current;
				Heap.HeapPop(Current, EAllowShrinking::No);
				const int32 State = Current.State;
				if (Current.G != GetDist(State))
				{
					continue;
				}
				if (Current.Score >= Best)
				{
					break;
				}
				const int32 Cell = State >> 1;
				const int32 Axis = State & 1;
				if (const int32* Goal = Goals.Find(Cell))
				{
					const FCandidate& End = Ends[*Goal];
					const double Total = Current.G + End.Cost + (End.Axis == Axis ? 0.0 : Turn);
					if (Total < Best)
					{
						Best = Total;
						Winner = State;
						EndIndex = *Goal;
					}
				}

				const int32 X = Cell % Nx;
				const int32 Y = Cell / Nx;
				const int32 Neighbours[4] = { X > 0 ? Cell - 1 : INDEX_NONE, X + 1 < Nx ? Cell + 1 : INDEX_NONE, Y > 0 ? Cell - Nx : INDEX_NONE, Y + 1 < Ny ? Cell + Nx : INDEX_NONE };
				for (int32 Way = 0; Way < 4; ++Way)
				{
					const int32 Next = Neighbours[Way];
					if (Next == INDEX_NONE || !IsClear(Next))
					{
						continue;
					}
					const double Step = GetTravel(Cell, Next);
					if (Step >= Unreachable)
					{
						continue;
					}
					const int32 Direction = Way < 2 ? 0 : 1;
					const double G = Current.G + Step + (Direction == Axis ? 0.0 : Turn);
					const int32 NextState = Next * 2 + Direction;
					if (G < GetDist(NextState))
					{
						SetState(NextState, G, State, StateOrigin[State]);
						Heap.HeapPush({ G + GetHeuristic(Next), G, NextState });
					}
				}
			}
			if (Winner == INDEX_NONE)
			{
				return false;
			}

			TArray<FVector2D> Path;
			for (int32 State = Winner; State != INDEX_NONE; State = StatePrevious[State])
			{
				Path.Add(GetPoint(State >> 1));
			}
			Algo::Reverse(Path);
			Path.Insert(Starts[StateOrigin[Winner]].Point, 0);
			Path.Add(Ends[EndIndex].Point);
			OutPoints = Tidy(Path);
			return OutPoints.Num() >= 2;
		}

		/**
		 * sgRouteAll. Routing is greedy: the first wire through a corridor takes the lane it wants and every later one
		 * works around it, so the order decides the picture. Route the whole set in orders that nest it differently and
		 * keep the tidiest. Shortest first gives the inner lanes to short hops; longest first is the inverse; sorting by
		 * the height of one end then the other keeps wires that set off together travelling together. The two-way pair
		 * convention is a second axis, tried only when the first left something crossing. Then sgUntwist.
		 */
		TArray<TArray<FVector2D>> RouteAll(int32 PreferredEdge, int32& OutUnroutable)
		{
			const int32 Count = Edges.Num();
			TArray<TArray<FVector2D>> Result;
			Result.SetNum(Count);
			OutUnroutable = 0;

			TArray<int32> Natural;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				if (IsRoutable(Index))
				{
					Natural.Add(Index);
				}
			}
			if (Natural.IsEmpty())
			{
				return Result;
			}

			TArray<double> Span;
			TArray<double> SourceY;
			TArray<double> TargetY;
			TArray<double> PipFirst;
			TArray<double> Degree;
			TArray<double> Shallowest;
			Span.SetNumZeroed(Count);
			SourceY.SetNumZeroed(Count);
			TargetY.SetNumZeroed(Count);
			PipFirst.SetNumZeroed(Count);
			Degree.SetNumZeroed(Count);
			Shallowest.SetNumZeroed(Count);
			TArray<int32> NodeDegree;
			NodeDegree.SetNumZeroed(Nodes.Num());
			for (const int32 Index : Natural)
			{
				NodeDegree[Edges[Index].Source]++;
				NodeDegree[Edges[Index].Target]++;
			}
			for (const int32 Index : Natural)
			{
				const FEdge& Edge = Edges[Index];
				const FVector2D A = GetCentre(Edge.Source);
				const FVector2D B = GetCentre(Edge.Target);
				Span[Index] = FMath::Abs(A.X - B.X) + FMath::Abs(A.Y - B.Y);
				SourceY[Index] = A.Y;
				TargetY[Index] = B.Y;
				PipFirst[Index] = Edge.Members > 1 ? 0.0 : 1.0;
				Degree[Index] = -static_cast<double>(NodeDegree[Edge.Source] + NodeDegree[Edge.Target]);
				Shallowest[Index] = FMath::Min(Ancestors[Edge.Source].Num(), Ancestors[Edge.Target].Num());
			}
			TArray<double> Zero;
			Zero.SetNumZeroed(Count);
			TArray<double> NegativeSpan;
			NegativeSpan.SetNumZeroed(Count);
			for (int32 Index = 0; Index < Count; ++Index)
			{
				NegativeSpan[Index] = -Span[Index];
			}

			TArray<TArray<int32>> Orders;
			{
				// A wire an edit just added, when it came out stepping aside, goes first (sgStableLayout)
				TArray<int32>& First = Orders.AddDefaulted_GetRef();
				if (Natural.Contains(PreferredEdge))
				{
					First.Add(PreferredEdge);
				}
				for (const int32 Index : Natural)
				{
					if (Index != PreferredEdge)
					{
						First.Add(Index);
					}
				}
			}
			// Wires carrying numbers first, shortest of those first: a run of pips most needs a straight corridor
			Orders.Add(SortBy(Natural, PipFirst, Span));
			Orders.Add(SortBy(Natural, Span, Zero));
			Orders.Add(SortBy(Natural, NegativeSpan, Zero));
			Orders.Add(SortBy(Natural, SourceY, TargetY));
			Orders.Add(SortBy(Natural, TargetY, SourceY));
			Orders.Add(SortBy(Natural, Degree, Zero));
			{
				TArray<int32>& Reversed = Orders.Add_GetRef(Natural);
				Algo::Reverse(Reversed);
			}
			Orders.Add(SortBy(Natural, Shallowest, Zero));

			// A pass gets dear fast, so the orders compared are capped against the wire count; a failed one is free
			const int32 WireCount = Natural.Num();
			const int32 Passes = WireCount <= 32 ? Orders.Num() : WireCount <= 44 ? 4 : WireCount <= 64 ? 2 : 1;

			const double StartTime = FPlatformTime::Seconds();
			bool bHaveBest = false;
			FScore Best;
			bool bBestFlip = false;
			TArray<TArray<FVector2D>> BestRoutes;
			for (const bool bFlip : { false, true })
			{
				if (bFlip && bHaveBest && Best.Crossings == 0)
				{
					break;
				}
				int32 Compared = 0;
				for (const TArray<int32>& Order : Orders)
				{
					const double Elapsed = FPlatformTime::Seconds() - StartTime;
					if (bHaveBest && (Compared >= Passes || Elapsed > OrderBudgetSeconds))
					{
						break;
					}
					if (!bHaveBest && Elapsed > FailedOrderBudgetSeconds)
					{
						break;
					}
					TArray<TArray<FVector2D>> Routes;
					Routes.SetNum(Count);
					if (!RouteOrder(Order, bFlip, Routes))
					{
						continue;
					}
					++Compared;
					const FScore Candidate = Score(Routes, Edges);
					if (IsTidier(Candidate, bHaveBest ? &Best : nullptr))
					{
						Best = Candidate;
						BestRoutes = MoveTemp(Routes);
						bBestFlip = bFlip;
						bHaveBest = true;
					}
					// Straight lines, none of them crossing: there is nothing left to find
					if (Best.Crossings == 0 && Best.Weighted == 0.0)
					{
						break;
					}
				}
				if (bHaveBest && Best.Crossings == 0 && Best.Weighted == 0.0)
				{
					break;
				}
			}

			if (!bHaveBest)
			{
				// Every order boxed some wire in. route.js gives up here; the editor routes what it can, widening a
				// stuck wire's region one container at a time, and leaves a wire with no clear path undrawn
				BestRoutes = RouteTolerant(Orders[0]);
				Best = Score(BestRoutes, Edges);
				bBestFlip = false;
			}

			Untwist(BestRoutes, Best, bBestFlip, FPlatformTime::Seconds() + UntwistBudgetSeconds);
			for (const int32 Index : Natural)
			{
				if (BestRoutes[Index].Num() < 2)
				{
					++OutUnroutable;
				}
			}
			return BestRoutes;
		}

		/**
		 * sgStableLayout's edit branch: keep the untouched routes and route only the new ones, so drawing one new arrow
		 * moves nothing else on screen. When old lanes box a new wire in, reallocate wires (never cards) with it first.
		 * When a new wire comes out stepping aside, try the whole set again with it first, kept only if tidier: an edit
		 * that gains nothing from rearranging the picture must not rearrange it.
		 */
		TArray<TArray<FVector2D>> RouteStable(TConstArrayView<TArray<FVector2D>> Previous, int32& OutUnroutable)
		{
			const int32 Count = Edges.Num();
			TArray<TArray<FVector2D>> Routes;
			Routes.SetNum(Count);
			OutUnroutable = 0;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				if (IsRoutable(Index) && Previous.IsValidIndex(Index) && Previous[Index].Num() >= 2)
				{
					Routes[Index] = Previous[Index];
				}
			}

			TArray<int32> Fresh;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				if (!IsRoutable(Index) || Routes[Index].Num() >= 2)
				{
					continue;
				}
				TArray<FVector2D> Points;
				if (!RouteOne(Index, Routes, nullptr, false, 0, Points))
				{
					return RouteAll(Index, OutUnroutable);
				}
				Routes[Index] = MoveTemp(Points);
				Fresh.Add(Index);
			}

			const int32* Detour = Fresh.FindByPredicate([&Routes](int32 Index) { return IsDetour(Routes[Index]); });
			if (Detour)
			{
				int32 RetryUnroutable = 0;
				TArray<TArray<FVector2D>> Retry = RouteAll(*Detour, RetryUnroutable);
				const FScore Current = Score(Routes, Edges);
				if (RetryUnroutable == 0 && IsTidier(Score(Retry, Edges), &Current))
				{
					Routes = MoveTemp(Retry);
				}
			}
			return Routes;
		}

	private:
		static uint64 MakeKey(int32 A, int32 B)
		{
			return (static_cast<uint64>(static_cast<uint32>(A)) << 32) | static_cast<uint32>(B);
		}

		/** Bundle ids in route.js are random strings compared as a last word; tree order is as arbitrary and stable. */
		static bool IsBefore(int32 SourceA, int32 TargetA, int32 SourceB, int32 TargetB)
		{
			return SourceA != SourceB ? SourceA < SourceB : TargetA < TargetB;
		}

		FVector2D GetCentre(int32 NodeIndex) const
		{
			const FNode& Node = Nodes[NodeIndex];
			return Node.Position + Node.Size * 0.5;
		}

		/** commonAncestor(): the lowest card holding both ends, which may be one of the ends itself. */
		int32 GetCommonAncestor(const FEdge& Edge) const
		{
			const TArray<int32>& TargetAncestors = Ancestors[Edge.Target];
			if (TargetAncestors.Contains(Edge.Source))
			{
				return Edge.Source;
			}
			for (const int32 Ancestor : Ancestors[Edge.Source])
			{
				if (Ancestor == Edge.Target || TargetAncestors.Contains(Ancestor))
				{
					return Ancestor;
				}
			}
			return INDEX_NONE;
		}

		static TArray<int32> SortBy(const TArray<int32>& Base, const TArray<double>& First, const TArray<double>& Second)
		{
			TArray<int32> Sorted = Base;
			Sorted.StableSort([&First, &Second](int32 A, int32 B)
			{
				if (First[A] != First[B])
				{
					return First[A] < First[B];
				}
				return Second[A] < Second[B];
			});
			return Sorted;
		}

		bool RouteOrder(const TArray<int32>& Order, bool bFlip, TArray<TArray<FVector2D>>& Routes)
		{
			for (const int32 Index : Order)
			{
				TArray<FVector2D> Points;
				if (!RouteOne(Index, Routes, nullptr, bFlip, 0, Points))
				{
					return false;
				}
				Routes[Index] = MoveTemp(Points);
			}
			return true;
		}

		TArray<TArray<FVector2D>> RouteTolerant(const TArray<int32>& Order)
		{
			TArray<TArray<FVector2D>> Routes;
			Routes.SetNum(Edges.Num());
			for (const int32 Index : Order)
			{
				const int32 Common = GetCommonAncestor(Edges[Index]);
				const int32 MostWiden = Common == INDEX_NONE ? 0 : Ancestors[Common].Num() + 1;
				for (int32 Widen = 0; Widen <= MostWiden; ++Widen)
				{
					TArray<FVector2D> Points;
					if (RouteOne(Index, Routes, nullptr, false, Widen, Points))
					{
						Routes[Index] = MoveTemp(Points);
						break;
					}
				}
			}
			return Routes;
		}

		struct FSharedFace
		{
			bool bSourceA = true;
			bool bSourceB = true;
			FVector2D PointA = FVector2D::ZeroVector;
			FVector2D PointB = FVector2D::ZeroVector;
		};

		/** The ends of wires A and B that sit on one face of one card, if any. */
		bool FindSharedFace(const TArray<TArray<FVector2D>>& Routes, int32 A, int32 B, FSharedFace& OutFace) const
		{
			if (Routes[A].Num() < 2 || Routes[B].Num() < 2)
			{
				return false;
			}
			auto Near = [](double U, double V) { return FMath::Abs(U - V) < Epsilon; };
			for (const bool bSourceA : { true, false })
			{
				for (const bool bSourceB : { true, false })
				{
					const int32 NodeA = bSourceA ? Edges[A].Source : Edges[A].Target;
					const int32 NodeB = bSourceB ? Edges[B].Source : Edges[B].Target;
					if (NodeA != NodeB)
					{
						continue;
					}
					const FNode& Node = Nodes[NodeA];
					const FVector2D PointA = bSourceA ? Routes[A][0] : Routes[A].Last();
					const FVector2D PointB = bSourceB ? Routes[B][0] : Routes[B].Last();
					const bool bOnFace = (Near(PointA.X, PointB.X) && (Near(PointA.X, Node.Position.X) || Near(PointA.X, Node.Position.X + Node.Size.X)))
						|| (Near(PointA.Y, PointB.Y) && (Near(PointA.Y, Node.Position.Y) || Near(PointA.Y, Node.Position.Y + Node.HeaderHeight)));
					if (bOnFace)
					{
						OutFace.bSourceA = bSourceA;
						OutFace.bSourceB = bSourceB;
						OutFace.PointA = PointA;
						OutFace.PointB = PointB;
						return true;
					}
				}
			}
			return false;
		}

		/**
		 * sgUntwist: two wires crossing just before they land on one face of a card. Each picked its port for itself,
		 * aiming at where it came from, and which lane it then took up the corridor was decided afterwards, so no order
		 * helps. Swap their ports there, route those two again both ways round, and keep the swap only if the whole
		 * picture comes out tidier: a swap that trades this crossing for another is no swap at all.
		 */
		void Untwist(TArray<TArray<FVector2D>>& Routes, FScore& CurrentScore, bool bFlip, double Deadline)
		{
			TSet<uint64> Tried;
			for (int32 Attempts = 0; Attempts < MaxUntwistAttempts;)
			{
				bool bImproved = false;
				const TArray<TPair<int32, int32>> Pairs = GetCrossingPairs(Routes);
				for (const TPair<int32, int32>& Pair : Pairs)
				{
					if (FPlatformTime::Seconds() > Deadline)
					{
						return;
					}
					const int32 A = Pair.Key;
					const int32 B = Pair.Value;
					const uint64 Key = MakeKey(FMath::Min(A, B), FMath::Max(A, B));
					const bool bAlreadyTried = Tried.Contains(Key);
					Tried.Add(Key);
					FSharedFace Face;
					if (bAlreadyTried || !FindSharedFace(Routes, A, B, Face))
					{
						continue;
					}
					++Attempts;

					TArray<TArray<FVector2D>> Others = Routes;
					Others[A].Reset();
					Others[B].Reset();
					FPin PinA;
					PinA.bSource = Face.bSourceA;
					PinA.Point = Face.PointB;
					FPin PinB;
					PinB.bSource = Face.bSourceB;
					PinB.Point = Face.PointA;
					for (int32 Way = 0; Way < 2 && !bImproved; ++Way)
					{
						const int32 First = Way == 0 ? A : B;
						const int32 Second = Way == 0 ? B : A;
						TArray<TArray<FVector2D>> Trial = Others;
						TArray<FVector2D> Points;
						if (!RouteOne(First, Trial, First == A ? &PinA : &PinB, bFlip, 0, Points))
						{
							continue;
						}
						Trial[First] = MoveTemp(Points);
						if (!RouteOne(Second, Trial, Second == A ? &PinA : &PinB, bFlip, 0, Points))
						{
							continue;
						}
						Trial[Second] = MoveTemp(Points);
						const FScore TrialScore = Score(Trial, Edges);
						if (IsTidier(TrialScore, &CurrentScore))
						{
							Routes = MoveTemp(Trial);
							CurrentScore = TrialScore;
							bImproved = true;
						}
					}
					if (bImproved)
					{
						break;
					}
				}
				if (!bImproved)
				{
					break;
				}
				Tried.Reset();
			}
		}

		bool IsInRegion(const FVector2D& Point) const
		{
			return Point.X >= Region.Left && Point.X <= Region.Right && Point.Y >= Region.Top && Point.Y <= Region.Bottom;
		}

		/**
		 * laneBlocked: a lane is reserved along its whole length, not merely priced. How wide comes from what the two
		 * wires draw there (GetLaneHalf), except at the ports, which ask for the bare lane gap: no pip ever sits on a
		 * stub, so two pip wires may leave one face side by side and part afterwards, and a state's exits stay near
		 * the middle of its face instead of one being shoved out to the corner.
		 */
		bool IsLaneBlocked(const FVector2D& P, const FVector2D& Q, bool bBare) const
		{
			const bool bHorizontal = FMath::Abs(P.Y - Q.Y) < Epsilon;
			const TArray<FSegment>& Segments = bHorizontal ? Horizontal : Vertical;
			const double Coord = bHorizontal ? P.Y : P.X;
			const double Lo = bHorizontal ? FMath::Min(P.X, Q.X) : FMath::Min(P.Y, Q.Y);
			const double Hi = bHorizontal ? FMath::Max(P.X, Q.X) : FMath::Max(P.Y, Q.Y);
			const double Reach = bBare ? LaneGap : Lane + PipLaneHalf;
			for (int32 Index = Algo::LowerBoundBy(Segments, Coord - Reach, [](const FSegment& Segment) { return Segment.Coord; }); Index < Segments.Num() && Segments[Index].Coord <= Coord + Reach; ++Index)
			{
				const FSegment& Segment = Segments[Index];
				const double Separation = FMath::Abs(Coord - Segment.Coord);
				const double Overlap = FMath::Min(Hi, Segment.Hi) - FMath::Max(Lo, Segment.Lo);
				if (Separation < (bBare ? LaneGap : Lane + Segment.Lane) - 0.01 && Overlap > 0.01)
				{
					return true;
				}
			}
			return false;
		}

		/**
		 * ports(): every place on a card this wire could attach, cheapest first. The wrong face is priced, not
		 * forbidden: OffFace for a departure, a corner for an arrival. An arrival aims back at the other state. A
		 * departure starts from the middle of the face and steps outwards past the ports already taken, so a state's
		 * exits read as a set rather than one pinned in each corner. Two states wired both ways both aim at the middle
		 * and step half of their own lane apart, the one leaving the higher card (or the further left) first.
		 */
		void GetPorts(int32 NodeIndex, int32 OtherIndex, bool bIsSource, const FPin* Pin, TArray<FCandidate>& OutCandidates) const
		{
			OutCandidates.Reset();
			const FEdge& Edge = *CurrentEdge;
			const FNode& Node = Nodes[NodeIndex];
			const FNode& Other = Nodes[OtherIndex];
			const FNode& Source = Nodes[Edge.Source];
			const FNode& Target = Nodes[Edge.Target];
			const bool bInward = Ancestors[OtherIndex].Contains(NodeIndex);
			const double CentreX = Other.Position.X + Other.Size.X / 2.0;
			const double CentreY = Other.Position.Y + Other.HeaderHeight / 2.0;
			const ESide Preferred = CentreX >= Node.Position.X + Node.Size.X / 2.0 ? ESide::Right : ESide::Left;
			const bool bMutual = EdgeKeys.Contains(MakeKey(Edge.Target, Edge.Source));
			const bool bFirst = Source.Position.Y != Target.Position.Y
				? Source.Position.Y < Target.Position.Y
				: Source.Position.X != Target.Position.X ? Source.Position.X < Target.Position.X : IsBefore(Edge.Source, Edge.Target, Edge.Target, Edge.Source);
			const double Twist = bMutual ? (bFirst != bCurrentFlip ? -1.0 : 1.0) * Lane : 0.0;

			for (const ESide Side : { ESide::Right, ESide::Left, ESide::Bottom, ESide::Top })
			{
				// An ancestor connects into its contents through the bottom of its header, not its distant outer edge
				if (bInward ? Side != ESide::Bottom : Side == ESide::Bottom)
				{
					continue;
				}
				const bool bVertical = Side == ESide::Right || Side == ESide::Left;
				const double Low = 12.0;
				const double High = (bVertical ? Node.HeaderHeight : Node.Size.X) - 12.0;
				if (High < Low)
				{
					continue;
				}
				const double Wanted = bIsSource || bMutual ? (Low + High) / 2.0 + Twist : bVertical ? CentreY - Node.Position.Y : CentreX - Node.Position.X;
				const double Ideal = FMath::Max(Low, FMath::Min(High, Wanted));
				const double Mid = Low + RoundHalfUp((Ideal - Low) / LaneGap) * LaneGap;
				const FVector2D Normal(Side == ESide::Right ? 1.0 : Side == ESide::Left ? -1.0 : 0.0, Side == ESide::Bottom ? 1.0 : Side == ESide::Top ? -1.0 : 0.0);
				for (double Offset = 0.0; Offset <= High - Low + LaneGap; Offset += LaneGap)
				{
					for (int32 SignIndex = 0; SignIndex < (Offset > 0.0 ? 2 : 1); ++SignIndex)
					{
						const double Along = Mid + (SignIndex == 0 ? Offset : -Offset);
						if (Along < Low || Along > High)
						{
							continue;
						}
						const FVector2D Point(
							Round3(Node.Position.X + (Side == ESide::Left ? 0.0 : Side == ESide::Right ? Node.Size.X : Along)),
							Round3(Node.Position.Y + (Side == ESide::Top ? 0.0 : Side == ESide::Bottom ? Node.HeaderHeight : Along)));
						const FVector2D StubEnd(Round3(Point.X + Normal.X * Stub), Round3(Point.Y + Normal.Y * Stub));
						if (!IsInRegion(StubEnd))
						{
							continue;
						}
						bool bBlocked = false;
						for (const FRect& Obstacle : Obstacles)
						{
							if (IsInside(StubEnd, Obstacle) || (Obstacle.Id != NodeIndex && Intersects(Point, StubEnd, Obstacle)))
							{
								bBlocked = true;
								break;
							}
						}
						if (bBlocked || IsLaneBlocked(Point, StubEnd, true))
						{
							continue;
						}
						for (const FVector2D& Taken : Occupied)
						{
							if (FVector2D::Distance(Point, Taken) < LaneGap - 0.01)
							{
								bBlocked = true;
								break;
							}
						}
						if (bBlocked)
						{
							continue;
						}

						// An arrival that is half of a two-way pair pays a departure's fare for drifting: the lane it was
						// given is the whole point of it. Every other arrival stays cheap; charge those and they stop
						// being able to afford their own face at all, and come in through the top instead
						const double Drift = bIsSource || bMutual ? (Offset / LaneGap) * OffLane : Offset * 0.25;
						FCandidate& Candidate = OutCandidates.AddDefaulted_GetRef();
						Candidate.Point = Point;
						Candidate.StubEnd = StubEnd;
						Candidate.Axis = bVertical ? 0 : 1;
						Candidate.Cost = Drift + (Side == Preferred ? 0.0 : bIsSource ? OffFace : Turn);
						Candidate.Side = Side;
					}
				}
			}

			if (Pin && Pin->bSource == bIsSource)
			{
				const FVector2D Pinned = Pin->Point;
				OutCandidates.RemoveAll([Pinned](const FCandidate& Candidate)
				{
					return FMath::Abs(Candidate.Point.X - Pinned.X) >= Epsilon || FMath::Abs(Candidate.Point.Y - Pinned.Y) >= Epsilon;
				});
				return;
			}
			OutCandidates.StableSort([](const FCandidate& A, const FCandidate& B) { return A.Cost < B.Cost; });
			if (OutCandidates.Num() > MaxPortCandidates)
			{
				OutCandidates.SetNum(MaxPortCandidates);
			}
		}

		static void FinishLines(TArray<double>& Lines, double Low, double High)
		{
			for (double& Line : Lines)
			{
				Line = Round3(Line);
			}
			Lines.RemoveAll([Low, High](double Line) { return Line < Low || Line > High; });
			Lines.Sort();
			int32 Write = 0;
			for (int32 Read = 0; Read < Lines.Num(); ++Read)
			{
				if (Write == 0 || Lines[Read] != Lines[Write - 1])
				{
					Lines[Write++] = Lines[Read];
				}
			}
			Lines.SetNum(Write);
		}

		static int32 FindLine(const TArray<double>& Lines, double Value)
		{
			const int32 Index = Algo::LowerBound(Lines, Value - 1.0e-6);
			return Lines.IsValidIndex(Index) && FMath::Abs(Lines[Index] - Value) < 1.0e-6 ? Index : INDEX_NONE;
		}

		int32 FindCell(const FVector2D& Point) const
		{
			const int32 X = FindLine(Xs, Point.X);
			const int32 Y = FindLine(Ys, Point.Y);
			return X == INDEX_NONE || Y == INDEX_NONE ? INDEX_NONE : Y * Nx + X;
		}

		FVector2D GetPoint(int32 Cell) const
		{
			return FVector2D(Xs[Cell % Nx], Ys[Cell / Nx]);
		}

		/** Search buffers are kept between wires and invalidated by generation, so a search never clears a whole grid. */
		void PrepareSearch(int32 CellCount)
		{
			if (StateStamp.Num() < CellCount * 2)
			{
				StateStamp.SetNumZeroed(CellCount * 2);
				StateDist.SetNumUninitialized(CellCount * 2);
				StatePrevious.SetNumUninitialized(CellCount * 2);
				StateOrigin.SetNumUninitialized(CellCount * 2);
			}
			if (CellStamp.Num() < CellCount)
			{
				CellStamp.SetNumZeroed(CellCount);
				CellFlags.SetNumUninitialized(CellCount);
				RightCost.SetNumUninitialized(CellCount);
				DownCost.SetNumUninitialized(CellCount);
			}
			++Generation;
			if (Generation == 0)
			{
				FMemory::Memzero(StateStamp.GetData(), StateStamp.Num() * sizeof(uint32));
				FMemory::Memzero(CellStamp.GetData(), CellStamp.Num() * sizeof(uint32));
				Generation = 1;
			}
			RowBlocks.SetNum(Ny);
			ColumnBlocks.SetNum(Nx);
			RowKnown.Init(false, Ny);
			ColumnKnown.Init(false, Nx);

			// The heuristic is the distance to the nearest end stub; stubs on one face lie on one line, so the box
			// round each face's stubs gives a lower bound that is cheap to take and still consistent
			HeuristicBoxCount = 0;
			for (const ESide Side : { ESide::Right, ESide::Left, ESide::Bottom, ESide::Top })
			{
				FRect Box;
				bool bAny = false;
				for (const FCandidate& End : Ends)
				{
					if (End.Side != Side)
					{
						continue;
					}
					if (!bAny)
					{
						Box.Left = Box.Right = End.StubEnd.X;
						Box.Top = Box.Bottom = End.StubEnd.Y;
						bAny = true;
					}
					Box.Left = FMath::Min(Box.Left, End.StubEnd.X);
					Box.Right = FMath::Max(Box.Right, End.StubEnd.X);
					Box.Top = FMath::Min(Box.Top, End.StubEnd.Y);
					Box.Bottom = FMath::Max(Box.Bottom, End.StubEnd.Y);
				}
				if (bAny)
				{
					HeuristicBoxes[HeuristicBoxCount++] = Box;
				}
			}
		}

		double GetDist(int32 State) const
		{
			return StateStamp[State] == Generation ? StateDist[State] : Unreachable;
		}

		void SetState(int32 State, double Dist, int32 Previous, int32 Origin)
		{
			StateStamp[State] = Generation;
			StateDist[State] = Dist;
			StatePrevious[State] = Previous;
			StateOrigin[State] = Origin;
		}

		double GetHeuristic(int32 Cell) const
		{
			const FVector2D Point = GetPoint(Cell);
			double Best = Unreachable;
			for (int32 Index = 0; Index < HeuristicBoxCount; ++Index)
			{
				const FRect& Box = HeuristicBoxes[Index];
				const double DX = FMath::Max3(Box.Left - Point.X, 0.0, Point.X - Box.Right);
				const double DY = FMath::Max3(Box.Top - Point.Y, 0.0, Point.Y - Box.Bottom);
				Best = FMath::Min(Best, DX + DY);
			}
			return Best >= Unreachable ? 0.0 : Best;
		}

		enum ECellFlag : uint8
		{
			ClearKnown = 1 << 0,
			Clear = 1 << 1,
			RightKnown = 1 << 2,
			DownKnown = 1 << 3,
		};

		uint8& TouchCell(int32 Cell)
		{
			if (CellStamp[Cell] != Generation)
			{
				CellStamp[Cell] = Generation;
				CellFlags[Cell] = 0;
			}
			return CellFlags[Cell];
		}

		/** The obstacles a grid row passes through, as open x-intervals. */
		const TArray<FInterval>& GetRowBlocks(int32 Row)
		{
			if (!RowKnown[Row])
			{
				RowKnown[Row] = true;
				TArray<FInterval>& Blocks = RowBlocks[Row];
				Blocks.Reset();
				const double Y = Ys[Row];
				for (const FRect& Obstacle : Obstacles)
				{
					if (Y > Obstacle.Top + Epsilon && Y < Obstacle.Bottom - Epsilon)
					{
						Blocks.Add({ Obstacle.Left + Epsilon, Obstacle.Right - Epsilon });
					}
				}
			}
			return RowBlocks[Row];
		}

		const TArray<FInterval>& GetColumnBlocks(int32 Column)
		{
			if (!ColumnKnown[Column])
			{
				ColumnKnown[Column] = true;
				TArray<FInterval>& Blocks = ColumnBlocks[Column];
				Blocks.Reset();
				const double X = Xs[Column];
				for (const FRect& Obstacle : Obstacles)
				{
					if (X > Obstacle.Left + Epsilon && X < Obstacle.Right - Epsilon)
					{
						Blocks.Add({ Obstacle.Top + Epsilon, Obstacle.Bottom - Epsilon });
					}
				}
			}
			return ColumnBlocks[Column];
		}

		/** Whether a grid point is outside every obstacle. */
		bool IsClear(int32 Cell)
		{
			uint8& Flags = TouchCell(Cell);
			if (!(Flags & ClearKnown))
			{
				const double X = Xs[Cell % Nx];
				bool bClear = true;
				for (const FInterval& Block : GetRowBlocks(Cell / Nx))
				{
					if (X > Block.Lo && X < Block.Hi)
					{
						bClear = false;
						break;
					}
				}
				Flags |= static_cast<uint8>(bClear ? (ClearKnown | Clear) : ClearKnown);
			}
			return (Flags & Clear) != 0;
		}

		/**
		 * travel(): one step between neighbouring grid points costs its length plus Cross for every wire it crosses;
		 * through a card, or along a lane already taken, it cannot be made at all.
		 */
		double GetTravel(int32 From, int32 To)
		{
			const bool bHorizontal = From / Nx == To / Nx;
			const int32 Key = FMath::Min(From, To);
			uint8& Flags = TouchCell(Key);
			if (Flags & (bHorizontal ? RightKnown : DownKnown))
			{
				return bHorizontal ? RightCost[Key] : DownCost[Key];
			}

			const int32 Column = Key % Nx;
			const int32 Row = Key / Nx;
			double Cost = Unreachable;
			if (bHorizontal)
			{
				const double X0 = Xs[Column];
				const double X1 = Xs[Column + 1];
				const double Y = Ys[Row];
				bool bBlocked = false;
				for (const FInterval& Block : GetRowBlocks(Row))
				{
					if (X1 > Block.Lo && X0 < Block.Hi)
					{
						bBlocked = true;
						break;
					}
				}
				if (!bBlocked && !IsLaneBlocked(FVector2D(X0, Y), FVector2D(X1, Y), false))
				{
					Cost = X1 - X0;
					for (int32 Index = Algo::UpperBoundBy(Vertical, X0, [](const FSegment& Segment) { return Segment.Coord; }); Index < Vertical.Num() && Vertical[Index].Coord <= X1; ++Index)
					{
						if (Y > Vertical[Index].Lo && Y < Vertical[Index].Hi)
						{
							Cost += Cross;
						}
					}
				}
				Flags |= static_cast<uint8>(RightKnown);
				RightCost[Key] = Cost;
			}
			else
			{
				const double Y0 = Ys[Row];
				const double Y1 = Ys[Row + 1];
				const double X = Xs[Column];
				bool bBlocked = false;
				for (const FInterval& Block : GetColumnBlocks(Column))
				{
					if (Y1 > Block.Lo && Y0 < Block.Hi)
					{
						bBlocked = true;
						break;
					}
				}
				if (!bBlocked && !IsLaneBlocked(FVector2D(X, Y0), FVector2D(X, Y1), false))
				{
					Cost = Y1 - Y0;
					for (int32 Index = Algo::UpperBoundBy(Horizontal, Y0, [](const FSegment& Segment) { return Segment.Coord; }); Index < Horizontal.Num() && Horizontal[Index].Coord <= Y1; ++Index)
					{
						if (X > Horizontal[Index].Lo && X < Horizontal[Index].Hi)
						{
							Cost += Cross;
						}
					}
				}
				Flags |= static_cast<uint8>(DownKnown);
				DownCost[Key] = Cost;
			}
			return Cost;
		}

		TConstArrayView<FNode> Nodes;
		TConstArrayView<FEdge> Edges;
		TArray<TArray<int32>> Ancestors;
		TSet<uint64> EdgeKeys;
		FRect Canvas;

		// The wire being routed
		const FEdge* CurrentEdge = nullptr;
		bool bCurrentFlip = false;
		FRect Region;
		double Lane = BareLaneHalf;
		TArray<FRect> Obstacles;
		TArray<FSegment> Horizontal;
		TArray<FSegment> Vertical;
		TArray<FVector2D> Occupied;
		TArray<FCandidate> Starts;
		TArray<FCandidate> Ends;
		TMap<int32, int32> Goals;
		FRect HeuristicBoxes[4];
		int32 HeuristicBoxCount = 0;
		TArray<double> Xs;
		TArray<double> Ys;
		int32 Nx = 0;
		int32 Ny = 0;

		// Search scratch, reused across wires
		uint32 Generation = 0;
		TArray<uint32> StateStamp;
		TArray<double> StateDist;
		TArray<int32> StatePrevious;
		TArray<int32> StateOrigin;
		TArray<uint32> CellStamp;
		TArray<uint8> CellFlags;
		TArray<double> RightCost;
		TArray<double> DownCost;
		TArray<TArray<FInterval>> RowBlocks;
		TArray<TArray<FInterval>> ColumnBlocks;
		TBitArray<> RowKnown;
		TBitArray<> ColumnKnown;
		TArray<FOpen> Heap;
	};
}

double GetLaneHalf(int32 Members)
{
	return Members > 1 ? Private::PipLaneHalf : Private::BareLaneHalf;
}

FScore Score(TConstArrayView<TArray<FVector2D>> Routes, TConstArrayView<FEdge> Edges)
{
	FScore Result;
	Result.Crossings = Private::GetCrossingPairs(Routes).Num();
	for (int32 Wire = 0; Wire < Routes.Num(); ++Wire)
	{
		const TArray<FVector2D>& Points = Routes[Wire];
		const int32 Steps = FMath::Max(0, Points.Num() - 2);
		const bool bCarriesPips = Edges.IsValidIndex(Wire) && Edges[Wire].Members > 1;
		Result.Bends += Steps;
		Result.Weighted += Steps * (bCarriesPips ? PipBend : 1.0);
		for (int32 Index = 1; Index < Points.Num(); ++Index)
		{
			Result.Length += FMath::Abs(Points[Index].X - Points[Index - 1].X) + FMath::Abs(Points[Index].Y - Points[Index - 1].Y);
		}
	}
	return Result;
}

bool IsTidier(const FScore& A, const FScore* B)
{
	if (B == nullptr)
	{
		return true;
	}
	if (A.Crossings != B->Crossings)
	{
		return A.Crossings < B->Crossings;
	}
	if (A.Weighted != B->Weighted)
	{
		return A.Weighted < B->Weighted;
	}
	if (A.Bends != B->Bends)
	{
		return A.Bends < B->Bends;
	}
	return A.Length < B->Length;
}

bool IsDetour(TConstArrayView<FVector2D> Points)
{
	return Points.Num() > 2 && (FMath::Abs(Points[0].Y - Points.Last().Y) < Private::Epsilon || FMath::Abs(Points[0].X - Points.Last().X) < Private::Epsilon);
}

TArray<TArray<FVector2D>> RouteAll(TConstArrayView<FNode> Nodes, TConstArrayView<FEdge> Edges, int32* OutUnroutable)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(StateTreeUX_WireRouter_RouteAll);
	Private::FRouter Router(Nodes, Edges);
	int32 Unroutable = 0;
	TArray<TArray<FVector2D>> Routes = Router.RouteAll(INDEX_NONE, Unroutable);
	if (OutUnroutable)
	{
		*OutUnroutable = Unroutable;
	}
	return Routes;
}

TArray<TArray<FVector2D>> RouteStable(TConstArrayView<FNode> Nodes, TConstArrayView<FEdge> Edges, TConstArrayView<TArray<FVector2D>> Previous, int32* OutUnroutable)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(StateTreeUX_WireRouter_RouteStable);
	Private::FRouter Router(Nodes, Edges);
	int32 Unroutable = 0;
	TArray<TArray<FVector2D>> Routes = Router.RouteStable(Previous, Unroutable);
	if (OutUnroutable)
	{
		*OutUnroutable = Unroutable;
	}
	return Routes;
}
}

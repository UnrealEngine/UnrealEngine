// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "StateTreeUXWireGeometry.h"

#include "Algo/Reverse.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/Tuple.h"

namespace UE::UAF::StateTreeUX::WireGeometry
{
namespace Private
{
	/** JavaScript's Math.round, which rounds halves up. */
	double RoundHalfUp(double Value)
	{
		return FMath::FloorToDouble(Value + 0.5);
	}

	double Sign(double Value)
	{
		return Value > 0.0 ? 1.0 : Value < 0.0 ? -1.0 : 0.0;
	}

	struct FSpanBox
	{
		double X0 = 0.0;
		double X1 = 0.0;
		double Y0 = 0.0;
		double Y1 = 0.0;
	};

	bool BoxHits(const FSpanBox& A, const FSpanBox& B, double Pad)
	{
		return A.X0 - Pad <= B.X1 && A.X1 + Pad >= B.X0 && A.Y0 - Pad <= B.Y1 && A.Y1 + Pad >= B.Y0;
	}

	/** A straight leg of non-zero length, by distance along the wire. */
	struct FLeg
	{
		double Lo = 0.0;
		double Hi = 0.0;
		bool bFirst = false;
		bool bLast = false;
		FVector2D A = FVector2D::ZeroVector;
		FVector2D B = FVector2D::ZeroVector;
	};

	TArray<FLeg> GetLegs(TConstArrayView<FVector2D> Points)
	{
		TArray<FLeg> Legs;
		double Walked = 0.0;
		for (int32 Index = 0; Index + 1 < Points.Num(); ++Index)
		{
			const double Length = FMath::Abs(Points[Index + 1].X - Points[Index].X) + FMath::Abs(Points[Index + 1].Y - Points[Index].Y);
			if (Length != 0.0)
			{
				FLeg& Leg = Legs.AddDefaulted_GetRef();
				Leg.Lo = Walked;
				Leg.Hi = Walked + Length;
				Leg.bFirst = Legs.Num() == 1;
				Leg.A = Points[Index];
				Leg.B = Points[Index + 1];
			}
			Walked += Length;
		}
		if (!Legs.IsEmpty())
		{
			Legs.Last().bLast = true;
		}
		return Legs;
	}

	/** sgChevronBox: the box one chevron covers, tip at Tip along the wire. */
	FSpanBox GetChevronBox(TConstArrayView<FVector2D> Points, double Tip)
	{
		FVector2D Direction;
		const FVector2D Q = GetPointAlong(Points, Tip, Direction);
		const double BackX = Q.X - Direction.X * ChevronArm;
		const double BackY = Q.Y - Direction.Y * ChevronArm;
		const double Xs[3] = { Q.X, BackX - Direction.Y * ChevronArm, BackX + Direction.Y * ChevronArm };
		const double Ys[3] = { Q.Y, BackY + Direction.X * ChevronArm, BackY - Direction.X * ChevronArm };
		FSpanBox Box;
		Box.X0 = FMath::Min3(Xs[0], Xs[1], Xs[2]);
		Box.X1 = FMath::Max3(Xs[0], Xs[1], Xs[2]);
		Box.Y0 = FMath::Min3(Ys[0], Ys[1], Ys[2]);
		Box.Y1 = FMath::Max3(Ys[0], Ys[1], Ys[2]);
		return Box;
	}

	/**
	 * sgChevronGroup: the tips of Count chevrons, as distances along the wire, on the first leg (or from the end, the
	 * last) that holds them clear of its corners and of every pip. The tip and the back of each chevron are measured
	 * against each pip's centre: a group of three wants real air round the circles (a whole pip step and a radius, the
	 * room another pip would take) or the hop reads as busy; one only has to not touch (a radius and two).
	 */
	bool PlaceChevronGroup(TConstArrayView<FVector2D> Points, int32 Count, bool bFromEnd, TConstArrayView<FVector2D> Pips, TArray<double>& OutTips)
	{
		OutTips.Reset();
		TArray<FLeg> Legs = GetLegs(Points);
		const double Total = GetLength(Points);
		const double Span = (Count - 1) * ChevronGap;
		const double Reach = Count > 1 ? PipStep + PipRadius : PipRadius + 2.0;
		auto Hits = [&Points, &Pips, Reach](TConstArrayView<double> Tips)
		{
			for (const double Tip : Tips)
			{
				for (const double At : { Tip, Tip - ChevronArm })
				{
					FVector2D Direction;
					const FVector2D Q = GetPointAlong(Points, At, Direction);
					for (const FVector2D& Pip : Pips)
					{
						if (FVector2D::Distance(Pip, Q) < Reach)
						{
							return true;
						}
					}
				}
			}
			return false;
		};

		if (bFromEnd)
		{
			Algo::Reverse(Legs);
		}
		for (const FLeg& Leg : Legs)
		{
			const double TipLow = Leg.bFirst ? ChevronFirst : Leg.Lo + ChevronClear + ChevronArm;
			const double TipHigh = Leg.bLast ? Total - ChevronEnd : Leg.Hi - ChevronClear;
			if (TipHigh - TipLow < Span)
			{
				continue;
			}
			const double FirstTip = bFromEnd ? TipHigh - Span : TipLow;

			// A lone chevron on a leg carrying pips sits in the middle of the gap it has: card to first pip, or last
			// pip to the arrowhead's base. Pips a lane over count too, by where they fall along this leg
			if (Count == 1)
			{
				const bool bFlat = FMath::Abs(Leg.A.Y - Leg.B.Y) < 0.01;
				TArray<double> Along;
				for (const FVector2D& Pip : Pips)
				{
					const double Perpendicular = bFlat ? FMath::Abs(Pip.Y - Leg.A.Y) : FMath::Abs(Pip.X - Leg.A.X);
					const double At = Leg.Lo + (bFlat ? (Pip.X - Leg.A.X) * Sign(Leg.B.X - Leg.A.X) : (Pip.Y - Leg.A.Y) * Sign(Leg.B.Y - Leg.A.Y));
					if (Perpendicular < PipRadius + ChevronArm + 2.0 && At > Leg.Lo && At < Leg.Hi)
					{
						Along.Add(At);
					}
				}
				Along.Sort();
				if (!Along.IsEmpty())
				{
					const double Head = Leg.bLast ? Total - ChevronHead : Leg.Hi - ChevronClear;
					const double Tail = Leg.bFirst ? 0.0 : Leg.Lo + ChevronClear;
					const double U = bFromEnd ? Along.Last() + PipRadius : Tail;
					const double V = bFromEnd ? Head : Along[0] - PipRadius;
					const double Tip = (U + V) / 2.0 + ChevronArm / 2.0;
					if (V - U >= ChevronArm + 4.0 && !Hits({ Tip }))
					{
						OutTips.Add(Tip);
						return true;
					}
				}
			}

			TArray<double> Tips;
			for (int32 Index = 0; Index < Count; ++Index)
			{
				Tips.Add(FirstTip + Index * ChevronGap);
			}
			if (!Hits(Tips))
			{
				OutTips = MoveTemp(Tips);
				return true;
			}

			// A lone chevron may slide to the nearest clear spot on the leg, and on the end legs a little nearer the
			// card or the arrowhead than a group sits, so a short hop crowded with pips still says which way it runs
			if (Count == 1)
			{
				const double SlideLow = Leg.bFirst ? ChevronArm + 3.0 : TipLow;
				const double SlideHigh = Leg.bLast ? Total - ChevronEnd + 4.0 : TipHigh;
				for (double Offset = 1.0; Offset <= SlideHigh - SlideLow; Offset += 1.0)
				{
					for (const double Tip : { FirstTip + (bFromEnd ? -Offset : Offset), FirstTip - (bFromEnd ? -Offset : Offset) })
					{
						if (Tip >= SlideLow && Tip <= SlideHigh && !Hits({ Tip }))
						{
							OutTips.Add(Tip);
							return true;
						}
					}
				}
			}
		}
		return false;
	}

	/** sgChevronEnds: three each end if both fit, one each if not; false when no leg holds even one. */
	bool PlaceChevronEnds(TConstArrayView<FVector2D> Points, TConstArrayView<FVector2D> Pips, TArray<double>& OutStart, TArray<double>& OutEnd)
	{
		for (const int32 Count : { 3, 1 })
		{
			const bool bStart = PlaceChevronGroup(Points, Count, false, Pips, OutStart);
			const bool bEnd = PlaceChevronGroup(Points, Count, true, Pips, OutEnd);
			// The two groups may land on one leg; they must not meet on it
			if (bStart && bEnd && OutEnd[0] - ChevronArm - 2.0 > OutStart.Last() + ChevronGap)
			{
				return true;
			}
		}
		OutStart.Reset();
		OutEnd.Reset();
		return false;
	}

	/**
	 * sgMidChevrons: on a long run the end groups are a screen apart, so each long leg carries a group every
	 * ChevronEvery. Each starts at the middle of its share and slides until its box, plus ChevronAir all round, is
	 * clear of every other wire, every chevron already placed on another wire, the pips, the leg's corners and the end
	 * groups. A parallel neighbour a lane over never blocks one; a crossing or a neighbour's chevron does, and sliding
	 * past those staggers the groups rather than stacking them. A group with nowhere clear to go is left out.
	 */
	TArray<TArray<double>> PlaceMidChevrons(TConstArrayView<FVector2D> Points, const TArray<double>* StartGroup, const TArray<double>* EndGroup, TConstArrayView<FVector2D> Pips, TConstArrayView<FSpanBox> Others, TConstArrayView<FSpanBox> Taken)
	{
		constexpr int32 GroupCount = 3;
		const double Span = (GroupCount - 1) * ChevronGap;
		const double Reach = PipStep + PipRadius;
		const double LowestTip = StartGroup ? StartGroup->Last() + ChevronKeep : 0.0;
		const double HighestTip = EndGroup ? (*EndGroup)[0] - ChevronArm - ChevronKeep : GetLength(Points);

		TArray<TArray<double>> Groups;
		TArray<FSpanBox> NearOthers;
		double Walked = 0.0;
		for (int32 Index = 0; Index + 1 < Points.Num(); ++Index)
		{
			const FVector2D& A = Points[Index];
			const FVector2D& B = Points[Index + 1];
			const double Length = FMath::Abs(B.X - A.X) + FMath::Abs(B.Y - A.Y);
			const double LegStart = Walked;
			Walked += Length;
			if (Length < ChevronLong)
			{
				continue;
			}

			// Only wires near this leg can touch a chevron on it; the rest are dropped once rather than per test
			FSpanBox LegBox;
			LegBox.X0 = FMath::Min(A.X, B.X);
			LegBox.X1 = FMath::Max(A.X, B.X);
			LegBox.Y0 = FMath::Min(A.Y, B.Y);
			LegBox.Y1 = FMath::Max(A.Y, B.Y);
			NearOthers.Reset();
			for (const FSpanBox& Other : Others)
			{
				if (BoxHits(LegBox, Other, 2.0 * ChevronArm + ChevronAir + 1.0))
				{
					NearOthers.Add(Other);
				}
			}

			auto IsClear = [&Points, &NearOthers, &Taken, &Pips, Reach](double FirstTip)
			{
				for (int32 Chevron = 0; Chevron < GroupCount; ++Chevron)
				{
					const double Tip = FirstTip + Chevron * ChevronGap;
					const FSpanBox Box = GetChevronBox(Points, Tip);
					for (const FSpanBox& Other : NearOthers)
					{
						if (BoxHits(Box, Other, ChevronAir))
						{
							return false;
						}
					}
					for (const FSpanBox& Other : Taken)
					{
						if (BoxHits(Box, Other, ChevronAir))
						{
							return false;
						}
					}
					FVector2D Direction;
					const FVector2D Q = GetPointAlong(Points, Tip - ChevronArm / 2.0, Direction);
					for (const FVector2D& Pip : Pips)
					{
						if (FVector2D::Distance(Pip, Q) < Reach)
						{
							return false;
						}
					}
				}
				return true;
			};

			const int32 Shares = FMath::Max(1, FMath::FloorToInt32(Length / ChevronEvery));
			const double Share = Length / Shares;
			for (int32 ShareIndex = 0; ShareIndex < Shares; ++ShareIndex)
			{
				// The first tip may go no nearer this share's start (or a corner, or an end group) than this, and the
				// last no nearer its end
				const double TipLow = FMath::Max(LegStart + ShareIndex * Share + ChevronClear + ChevronArm, LowestTip);
				const double TipHigh = FMath::Min(LegStart + (ShareIndex + 1) * Share - ChevronClear, HighestTip);
				if (TipHigh - TipLow < Span)
				{
					continue;
				}
				const double Mid = RoundHalfUp((TipLow + TipHigh - Span) / 2.0);
				for (double Slide = 0.0; Slide <= (TipHigh - TipLow - Span) / 2.0 + 1.0; Slide += 1.0)
				{
					bool bPlaced = false;
					for (const double FirstTip : { Mid + Slide, Mid - Slide })
					{
						if (FirstTip >= TipLow && FirstTip + Span <= TipHigh && IsClear(FirstTip))
						{
							TArray<double>& Group = Groups.AddDefaulted_GetRef();
							for (int32 Chevron = 0; Chevron < GroupCount; ++Chevron)
							{
								Group.Add(FirstTip + Chevron * ChevronGap);
							}
							bPlaced = true;
							break;
						}
					}
					if (bPlaced)
					{
						break;
					}
				}
			}
		}
		return Groups;
	}

	/**
	 * sgGapMap: for each wire, the stretches of its horizontal legs another wire passes through. A break falls clear
	 * of its leg's own corners, and further clear of the arrowhead on the arm carrying it; the tail is a plain stub
	 * against the card it leaves and a break close behind it still reads as a wire. A wire turning a corner on another
	 * is meeting it, not passing through, and keeps its corner. Crossings close together become one break: lanes are
	 * eight apart, so wires cross in twos and threes, and separate holes strand specks of wire between them.
	 */
	TArray<TArray<FGap>> MakeGapMap(TConstArrayView<FWireInput> Wires)
	{
		struct FUpright
		{
			int32 Wire;
			double X;
			double Lo;
			double Hi;
		};
		struct FFlat
		{
			int32 Wire;
			int32 Leg;
			double Y;
			double From;
			double To;
		};
		TArray<FUpright> Uprights;
		TArray<FFlat> Flats;
		for (int32 Wire = 0; Wire < Wires.Num(); ++Wire)
		{
			const TConstArrayView<FVector2D> Points = Wires[Wire].Points;
			for (int32 Index = 0; Index + 1 < Points.Num(); ++Index)
			{
				const FVector2D& A = Points[Index];
				const FVector2D& B = Points[Index + 1];
				if (FMath::Abs(A.X - B.X) < 0.01)
				{
					if (FMath::Abs(A.Y - B.Y) >= 0.01)
					{
						Uprights.Add({ Wire, A.X, FMath::Min(A.Y, B.Y), FMath::Max(A.Y, B.Y) });
					}
				}
				else if (FMath::Abs(A.Y - B.Y) < 0.01)
				{
					const double Low = FMath::Min(A.X, B.X);
					const double High = FMath::Max(A.X, B.X);
					const bool bLastLeg = Index == Points.Num() - 2;
					auto IsTip = [bLastLeg, &B](double X) { return bLastLeg && FMath::Abs(X - B.X) < 0.01; };
					Flats.Add({ Wire, Index, A.Y, Low + (IsTip(Low) ? CrossingGapEnd : CrossingGap), High - (IsTip(High) ? CrossingGapEnd : CrossingGap) });
				}
			}
		}

		TArray<TArray<FGap>> Map;
		Map.SetNum(Wires.Num());
		TArray<double> At;
		for (const FFlat& Flat : Flats)
		{
			At.Reset();
			for (const FUpright& Upright : Uprights)
			{
				if (Upright.Wire != Flat.Wire && Upright.Lo <= Flat.Y - 0.01 && Upright.Hi >= Flat.Y + 0.01 && Upright.X > Flat.From && Upright.X < Flat.To)
				{
					At.Add(Upright.X);
				}
			}
			if (At.IsEmpty())
			{
				continue;
			}
			At.Sort();
			TArray<FGap>& Gaps = Map[Flat.Wire];
			const int32 FirstOfLeg = Gaps.Num();
			for (const double X : At)
			{
				if (Gaps.Num() > FirstOfLeg && X - CrossingGap <= Gaps.Last().Hi + CrossingGap)
				{
					Gaps.Last().Hi = X + CrossingGap;
				}
				else
				{
					FGap& Gap = Gaps.AddDefaulted_GetRef();
					Gap.Leg = Flat.Leg;
					Gap.Lo = X - CrossingGap;
					Gap.Hi = X + CrossingGap;
				}
			}
		}
		return Map;
	}

	/** sgChevronStroke: the wire in pieces with a hole behind each group, so its last point is still the arrowhead's. */
	void MakeChevronStroke(TConstArrayView<FVector2D> Points, TConstArrayView<FGap> Gaps, const TArray<TArray<double>>& Groups, TArray<TArray<FVector2D>>& OutPieces, TArray<TArray<FVector2D>>& OutMarks)
	{
		const double Total = GetLength(Points);
		double From = 0.0;
		for (const TArray<double>& Group : Groups)
		{
			AppendSubPath(Points, Gaps, From, Group[0] - ChevronArm - 2.0, OutPieces);
			From = Group.Last();
			for (const double Tip : Group)
			{
				FVector2D Direction;
				const FVector2D Q = GetPointAlong(Points, Tip, Direction);
				const FVector2D Back = Q - Direction * ChevronArm;
				TArray<FVector2D>& Mark = OutMarks.AddDefaulted_GetRef();
				Mark.Add(FVector2D(Back.X - Direction.Y * ChevronArm, Back.Y + Direction.X * ChevronArm));
				Mark.Add(Q);
				Mark.Add(FVector2D(Back.X + Direction.Y * ChevronArm, Back.Y - Direction.X * ChevronArm));
			}
		}
		AppendSubPath(Points, Gaps, From, Total, OutPieces);
	}

	struct FTrack
	{
		TConstArrayView<FVector2D> Points;
		TArray<double> Distances;
		double From = 0.0;
		double To = 0.0;
		double Total = 0.0;
	};

	/** sgPipTrack: a route measured out, cumulative distance and the leg worth riding (the longest, first of equals). */
	bool MakeTrack(TConstArrayView<FVector2D> Points, FTrack& OutTrack)
	{
		if (Points.Num() < 2)
		{
			return false;
		}
		OutTrack.Points = Points;
		OutTrack.Distances.Reset();
		OutTrack.Distances.Add(0.0);
		for (int32 Index = 1; Index < Points.Num(); ++Index)
		{
			OutTrack.Distances.Add(OutTrack.Distances[Index - 1] + FVector2D::Distance(Points[Index], Points[Index - 1]));
		}
		int32 Leg = 1;
		double Longest = -1.0;
		for (int32 Index = 1; Index < Points.Num(); ++Index)
		{
			if (OutTrack.Distances[Index] - OutTrack.Distances[Index - 1] > Longest)
			{
				Longest = OutTrack.Distances[Index] - OutTrack.Distances[Index - 1];
				Leg = Index;
			}
		}
		OutTrack.From = OutTrack.Distances[Leg - 1];
		OutTrack.To = OutTrack.Distances[Leg];
		OutTrack.Total = OutTrack.Distances.Last();
		return true;
	}

	FVector2D GetPipPoint(const FTrack& Track, double At)
	{
		int32 Index = 1;
		while (Index < Track.Points.Num() - 1 && Track.Distances[Index] < At)
		{
			++Index;
		}
		const double LegLength = Track.Distances[Index] - Track.Distances[Index - 1];
		const double U = (At - Track.Distances[Index - 1]) / (LegLength != 0.0 ? LegLength : 1.0);
		return Track.Points[Index - 1] + (Track.Points[Index] - Track.Points[Index - 1]) * U;
	}

	/** sgPipWindow: the stretch of the leg a run may use. */
	void GetPipWindow(const FTrack& Track, double& OutLo, double& OutHi)
	{
		OutLo = FMath::Min(Track.From + PipLead, Track.Total);
		OutHi = FMath::Max(Track.To - PipTail, OutLo);
	}

	/** sgPipSpots: Count pips centred in Lo..Hi, compressed towards PipMin rather than ever turned across the wire. */
	TArray<FVector2D> GetPipSpots(const FTrack& Track, int32 Count, double Lo, double Hi, double Shift)
	{
		const double Step = Count > 1 ? FMath::Max(PipMin, FMath::Min(PipStep, (Hi - Lo) / (Count - 1))) : 0.0;
		const double Run = Step * (Count - 1);
		const double Start = FMath::Max(0.0, FMath::Min(Track.Total - Run, Lo + (Hi - Lo - Run) / 2.0 + Shift));
		TArray<FVector2D> Spots;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			Spots.Add(GetPipPoint(Track, Start + Step * Index));
		}
		return Spots;
	}
}

double GetLength(TConstArrayView<FVector2D> Points)
{
	double Length = 0.0;
	for (int32 Index = 1; Index < Points.Num(); ++Index)
	{
		Length += FMath::Abs(Points[Index].X - Points[Index - 1].X) + FMath::Abs(Points[Index].Y - Points[Index - 1].Y);
	}
	return Length;
}

FVector2D GetPointAlong(TConstArrayView<FVector2D> Points, double Distance, FVector2D& OutDirection)
{
	double Walked = 0.0;
	for (int32 Index = 0; Index + 1 < Points.Num(); ++Index)
	{
		const FVector2D& A = Points[Index];
		const FVector2D& B = Points[Index + 1];
		const double Length = FMath::Abs(B.X - A.X) + FMath::Abs(B.Y - A.Y);
		if (Length == 0.0)
		{
			continue;
		}
		if (Distance <= Walked + Length || Index + 2 == Points.Num())
		{
			OutDirection = (B - A) / Length;
			return A + OutDirection * FMath::Min(Length, FMath::Max(0.0, Distance - Walked));
		}
		Walked += Length;
	}
	OutDirection = FVector2D(1.0, 0.0);
	return Points.IsEmpty() ? FVector2D::ZeroVector : Points[0];
}

/**
 * The pips ride the wire in priority order, on its longest straight leg: a run draped round a bend stops reading as
 * one sequence. A two-way pair often shares one corridor a lane apart, and two centred runs land on each other, so
 * slide instead of squeeze: both runs move the same distance further from their own source until they interleave,
 * each still a full step apart along its own wire. Sliding both the same way separates a pair running its corridor
 * in opposite directions; every distance is also tried with the runs moving apart, for a pair running the same way.
 * Both wires run this identical search over both tracks, so they agree whichever is placed first; only if no slide
 * untangles them does each take the half of its wire nearest the state it leaves.
 */
TArray<FVector2D> PlacePips(TConstArrayView<FVector2D> Points, int32 Count, bool bBeforeBack, TConstArrayView<FVector2D> BackPoints, int32 BackCount)
{
	using namespace Private;
	FTrack Track;
	if (Count <= 0 || !MakeTrack(Points, Track))
	{
		return {};
	}
	double Lo = 0.0;
	double Hi = 0.0;
	GetPipWindow(Track, Lo, Hi);
	FTrack BackTrack;
	if (BackCount <= 0 || !MakeTrack(BackPoints, BackTrack))
	{
		return GetPipSpots(Track, Count, Lo, Hi, 0.0);
	}

	double BackLo = 0.0;
	double BackHi = 0.0;
	GetPipWindow(BackTrack, BackLo, BackHi);
	auto TryShift = [&Track, &BackTrack, Count, BackCount, Lo, Hi, BackLo, BackHi](double MineShift, double TheirShift, TArray<FVector2D>& OutSpots)
	{
		TArray<FVector2D> Mine = GetPipSpots(Track, Count, Lo, Hi, MineShift);
		const TArray<FVector2D> Theirs = GetPipSpots(BackTrack, BackCount, BackLo, BackHi, TheirShift);
		for (const FVector2D& A : Mine)
		{
			for (const FVector2D& B : Theirs)
			{
				if (FVector2D::Distance(A, B) < PipClear)
				{
					return false;
				}
			}
		}
		OutSpots = MoveTemp(Mine);
		return true;
	};

	// Which goes which way is settled by the two wires' order: arbitrary, but both wires read the same two
	const double Apart = bBeforeBack ? 1.0 : -1.0;
	TArray<FVector2D> Spots;
	for (int32 Step = 0; Step <= 16; ++Step)
	{
		const double Distance = Step * PipStep / 16.0;
		if (TryShift(Distance, Distance, Spots) || TryShift(-Distance, -Distance, Spots) || TryShift(Distance * Apart, -Distance * Apart, Spots))
		{
			return Spots;
		}
	}
	return GetPipSpots(Track, Count, Lo, FMath::Max(Lo, FMath::Min(Hi, Track.Total / 2.0 - PipSplit)), 0.0);
}

void AppendSubPath(TConstArrayView<FVector2D> Points, TConstArrayView<FGap> Gaps, double From, double To, TArray<TArray<FVector2D>>& OutPieces)
{
	bool bHaveLast = false;
	FVector2D Last = FVector2D::ZeroVector;
	double Walked = 0.0;
	TArray<TPair<double, double>> Spans;
	for (int32 Index = 0; Index + 1 < Points.Num(); ++Index)
	{
		const FVector2D& A = Points[Index];
		const FVector2D& B = Points[Index + 1];
		const double Length = FMath::Abs(B.X - A.X) + FMath::Abs(B.Y - A.Y);
		const double Lo = FMath::Max(From, Walked);
		const double Hi = FMath::Min(To, Walked + Length);
		if (Length > 0.0 && Hi > Lo)
		{
			Spans.Reset();
			Spans.Emplace(Lo, Hi);
			if (FMath::Abs(A.Y - B.Y) < 0.001)
			{
				for (const FGap& Gap : Gaps)
				{
					if (Gap.Leg != Index)
					{
						continue;
					}
					const double G0 = Walked + FMath::Min(FMath::Abs(Gap.Lo - A.X), FMath::Abs(Gap.Hi - A.X));
					const double G1 = Walked + FMath::Max(FMath::Abs(Gap.Lo - A.X), FMath::Abs(Gap.Hi - A.X));
					TArray<TPair<double, double>> Cut;
					for (const TPair<double, double>& Span : Spans)
					{
						if (G1 <= Span.Key || G0 >= Span.Value)
						{
							Cut.Add(Span);
							continue;
						}
						if (FMath::Min(Span.Value, G0) > Span.Key)
						{
							Cut.Emplace(Span.Key, FMath::Min(Span.Value, G0));
						}
						if (Span.Value > FMath::Max(Span.Key, G1))
						{
							Cut.Emplace(FMath::Max(Span.Key, G1), Span.Value);
						}
					}
					Spans = MoveTemp(Cut);
				}
			}
			for (const TPair<double, double>& Span : Spans)
			{
				const FVector2D P = A + (B - A) * ((Span.Key - Walked) / Length);
				const FVector2D Q = A + (B - A) * ((Span.Value - Walked) / Length);
				if (!bHaveLast || FMath::Abs(Last.X - P.X) > 0.001 || FMath::Abs(Last.Y - P.Y) > 0.001)
				{
					TArray<FVector2D>& Piece = OutPieces.AddDefaulted_GetRef();
					Piece.Add(P);
				}
				OutPieces.Last().Add(Q);
				Last = Q;
				bHaveLast = true;
			}
		}
		Walked += Length;
	}
}

void Compute(TConstArrayView<FWireInput> Wires, TArray<FWireShape>& OutShapes)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(StateTreeUX_WireGeometry_Compute);
	using namespace Private;
	OutShapes.Reset();
	OutShapes.SetNum(Wires.Num());

	const TArray<TArray<FGap>> GapMap = MakeGapMap(Wires);
	for (int32 Wire = 0; Wire < Wires.Num(); ++Wire)
	{
		OutShapes[Wire].Gaps = GapMap[Wire];
	}

	// The pips first, a two-way pair's solved together, because the chevrons keep clear of both wires' pips
	for (int32 Wire = 0; Wire < Wires.Num(); ++Wire)
	{
		const FWireInput& Input = Wires[Wire];
		if (Input.Points.Num() < 2 || Input.Members < 2)
		{
			continue;
		}
		const bool bHasBack = Wires.IsValidIndex(Input.Back) && Wires[Input.Back].Points.Num() >= 2;
		OutShapes[Wire].Pips = PlacePips(Input.Points, Input.Members, Input.bBeforeBack, bHasBack ? Wires[Input.Back].Points : TConstArrayView<FVector2D>(), bHasBack ? Wires[Input.Back].Members : 0);
	}

	// Every wire's end groups before any mid-run group, so a long run's chevrons keep clear of them too
	TArray<TArray<FVector2D>> NearPips;
	NearPips.SetNum(Wires.Num());
	TArray<bool> HasEnds;
	HasEnds.Init(false, Wires.Num());
	TArray<TArray<double>> StartGroups;
	TArray<TArray<double>> EndGroups;
	StartGroups.SetNum(Wires.Num());
	EndGroups.SetNum(Wires.Num());
	TArray<FSpanBox> Taken;
	for (int32 Wire = 0; Wire < Wires.Num(); ++Wire)
	{
		const FWireInput& Input = Wires[Wire];
		if (Input.Points.Num() < 2)
		{
			continue;
		}
		NearPips[Wire] = OutShapes[Wire].Pips;
		if (Wires.IsValidIndex(Input.Back))
		{
			NearPips[Wire].Append(OutShapes[Input.Back].Pips);
		}
		HasEnds[Wire] = PlaceChevronEnds(Input.Points, NearPips[Wire], StartGroups[Wire], EndGroups[Wire]);
		if (HasEnds[Wire])
		{
			for (const TArray<double>* Group : { &StartGroups[Wire], &EndGroups[Wire] })
			{
				for (const double Tip : *Group)
				{
					Taken.Add(GetChevronBox(Input.Points, Tip));
				}
			}
		}
	}

	struct FOtherLeg
	{
		int32 Wire;
		FSpanBox Box;
	};
	TArray<FOtherLeg> Legs;
	for (int32 Wire = 0; Wire < Wires.Num(); ++Wire)
	{
		const TConstArrayView<FVector2D> Points = Wires[Wire].Points;
		for (int32 Index = 1; Index < Points.Num(); ++Index)
		{
			FOtherLeg& Leg = Legs.AddDefaulted_GetRef();
			Leg.Wire = Wire;
			Leg.Box.X0 = FMath::Min(Points[Index - 1].X, Points[Index].X);
			Leg.Box.X1 = FMath::Max(Points[Index - 1].X, Points[Index].X);
			Leg.Box.Y0 = FMath::Min(Points[Index - 1].Y, Points[Index].Y);
			Leg.Box.Y1 = FMath::Max(Points[Index - 1].Y, Points[Index].Y);
		}
	}

	TArray<FSpanBox> Others;
	for (int32 Wire = 0; Wire < Wires.Num(); ++Wire)
	{
		const FWireInput& Input = Wires[Wire];
		FWireShape& Shape = OutShapes[Wire];
		if (Input.Points.Num() < 2)
		{
			continue;
		}

		AppendSubPath(Input.Points, Shape.Gaps, 0.0, GetLength(Input.Points), Shape.Pieces);
		if (!HasEnds[Wire])
		{
			// No leg holds even one chevron: the wire is drawn plain
			Shape.ChevronPieces = Shape.Pieces;
			continue;
		}

		Others.Reset();
		for (const FOtherLeg& Leg : Legs)
		{
			if (Leg.Wire != Wire)
			{
				Others.Add(Leg.Box);
			}
		}
		const TArray<TArray<double>> Mids = PlaceMidChevrons(Input.Points, &StartGroups[Wire], &EndGroups[Wire], NearPips[Wire], Others, Taken);
		for (const TArray<double>& Group : Mids)
		{
			for (const double Tip : Group)
			{
				Taken.Add(GetChevronBox(Input.Points, Tip));
			}
		}

		Shape.ChevronGroups.Add(StartGroups[Wire]);
		Shape.ChevronGroups.Append(Mids);
		Shape.ChevronGroups.Add(EndGroups[Wire]);
		MakeChevronStroke(Input.Points, Shape.Gaps, Shape.ChevronGroups, Shape.ChevronPieces, Shape.ChevronMarks);
	}
}
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ColorGradientStopLayout.h"

namespace UE::ColorGradientEditor
{
	namespace Private
	{
		/** Indices into Stops of the stops in one row, sorted by X, with list order breaking ties. */
		static TArray<int32> GetSortedRow(TConstArrayView<FStopLayoutInput> Stops, int32 Row)
		{
			TArray<int32> Result;
			for (int32 Index = 0; Index < Stops.Num(); ++Index)
			{
				if (Stops[Index].Row == Row)
				{
					Result.Add(Index);
				}
			}

			Result.StableSort([Stops](int32 A, int32 B)
			{
				if (Stops[A].X != Stops[B].X)
				{
					return Stops[A].X < Stops[B].X;
				}
				return Stops[A].Order < Stops[B].Order;
			});

			return Result;
		}

		/** How many shifted markers fit between the selected marker at X and the end of the bar in direction Dir (+1 right, -1 left). */
		static int32 GetRoom(double X, int32 Dir, double BarWidth)
		{
			const double Edge = Dir > 0 ? BarWidth - StopLayoutHalfWidth : StopLayoutHalfWidth;
			const double First = X + Dir * StopLayoutShift;
			if (Dir > 0 ? First > Edge : First < Edge)
			{
				return 0;
			}
			return FMath::Min(StopLayoutMaxFan, FMath::FloorToInt32(FMath::Abs(Edge - First) / StopLayoutFan) + 1);
		}
	}

	TArray<FStopLayoutResult> LayoutStopMarkers(TConstArrayView<FStopLayoutInput> Stops, int32 SelectedIndex, double BarWidth)
	{
		using namespace Private;

		TArray<FStopLayoutResult> Out;
		Out.SetNum(Stops.Num());

		// 1) Stops that sit (almost) on top of each other overlap a little so every one shows.
		//    Always left to right in ascending value order. Near the right end the stack steps back to the left.
		for (int32 Row = 0; Row < 2; ++Row)
		{
			const TArray<int32> Sorted = GetSortedRow(Stops, Row);

			int32 First = 0;
			while (First < Sorted.Num())
			{
				int32 Last = First;
				while (Last + 1 < Sorted.Num() && (Stops[Sorted[Last + 1]].X - Stops[Sorted[Last]].X) < StopLayoutFan)
				{
					++Last;
				}

				const int32 Count = Last - First + 1;
				if (Count == 1)
				{
					Out[Sorted[First]] = { 0.0, 11 };
					First = Last + 1;
					continue;
				}

				TArray<double, TInlineAllocator<16>> TrueX;
				for (int32 K = 0; K < Count; ++K)
				{
					TrueX.Add(Stops[Sorted[First + K]].X);
				}
				TArray<double, TInlineAllocator<16>> DrawX = TrueX;

				const bool bRightEnd = TrueX[Count - 1] > 0.9 * BarWidth;
				if (!bRightEnd)
				{
					for (int32 K = 1; K < Count; ++K)
					{
						DrawX[K] = FMath::Max(TrueX[K], DrawX[K - 1] + (K < StopLayoutMaxFan ? StopLayoutFan : 0.0));
					}
				}
				else
				{
					for (int32 K = Count - 2; K >= 0; --K)
					{
						DrawX[K] = FMath::Min(TrueX[K], DrawX[K + 1] - ((Count - 1 - K) < StopLayoutMaxFan ? StopLayoutFan : 0.0));
					}
				}

				for (int32 K = 0; K < Count; ++K)
				{
					const int32 StepsFromAnchor = bRightEnd ? Count - 1 - K : K;
					Out[Sorted[First + K]] = { DrawX[K] - TrueX[K], 11 - FMath::Min(StepsFromAnchor, 9) };
				}

				First = Last + 1;
			}
		}

		// 2) The selected stop stays exactly on its time, drawn large and on top.
		if (!Stops.IsValidIndex(SelectedIndex))
		{
			return Out;
		}

		const TArray<int32> Row = GetSortedRow(Stops, Stops[SelectedIndex].Row);
		const int32 SelectedRowIndex = Row.IndexOfByKey(SelectedIndex);
		const double SelectedX = Stops[SelectedIndex].X;
		Out[SelectedIndex] = { 0.0, StopLayoutSelectedZ };

		//    Every stop in the same row whose marker would touch the selected one slides clear of it:
		//    lower values to its left, higher values to its right, nearest first, in numerical order.
		TArray<int32> Right;
		TArray<int32> Left;
		{
			double Prev = SelectedX + StopLayoutShift - StopLayoutFan;
			for (int32 I = SelectedRowIndex + 1; I < Row.Num(); ++I)
			{
				const double OtherX = Stops[Row[I]].X;
				if (OtherX >= SelectedX + StopLayoutShift && OtherX >= Prev + StopLayoutFan)
				{
					break; // Already clear, and so is everything above it.
				}
				Prev = FMath::Max(OtherX, Prev + StopLayoutFan);
				Right.Add(Row[I]);
			}

			Prev = SelectedX - StopLayoutShift + StopLayoutFan;
			for (int32 I = SelectedRowIndex - 1; I >= 0; --I)
			{
				const double OtherX = Stops[Row[I]].X;
				if (OtherX <= SelectedX - StopLayoutShift && OtherX <= Prev - StopLayoutFan)
				{
					break;
				}
				Prev = FMath::Min(OtherX, Prev - StopLayoutFan);
				Left.Add(Row[I]);
			}
		}

		//    Shifted markers never leave the color bar. If a side has no room (selected stop near either end),
		//    that side's stops move to the other side of the selected stop, nearest first.
		//    This is the one allowed exception to numerical order.
		const int32 CapRight = GetRoom(SelectedX, 1, BarWidth);
		const int32 CapLeft = GetRoom(SelectedX, -1, BarWidth);

		const TArrayView<const int32> KeepRight = TArrayView<const int32>(Right).Left(CapRight);
		const TArrayView<const int32> KeepLeft = TArrayView<const int32>(Left).Left(CapLeft);
		const TArrayView<const int32> OverRight = TArrayView<const int32>(Right).RightChop(CapRight);
		const TArrayView<const int32> OverLeft = TArrayView<const int32>(Left).RightChop(CapLeft);

		TArray<int32> SequenceRight;
		TArray<int32> SequenceLeft;
		if (CapRight > 0)
		{
			SequenceRight.Append(OverLeft.GetData(), OverLeft.Num());
		}
		SequenceRight.Append(KeepRight.GetData(), KeepRight.Num());
		if (CapLeft > 0)
		{
			SequenceLeft.Append(OverRight.GetData(), OverRight.Num());
		}
		SequenceLeft.Append(KeepLeft.GetData(), KeepLeft.Num());

		// No room on either side: stay stacked at the bar edge.
		if (CapRight == 0)
		{
			SequenceLeft.Append(OverLeft.GetData(), OverLeft.Num());
		}
		if (CapLeft == 0)
		{
			SequenceRight.Append(OverRight.GetData(), OverRight.Num());
		}

		auto Place = [&Out, Stops, SelectedX, BarWidth](const TArray<int32>& Sequence, int32 Dir)
		{
			for (int32 K = 0; K < Sequence.Num(); ++K)
			{
				double CenterX = SelectedX + Dir * (StopLayoutShift + StopLayoutFan * FMath::Min(K, StopLayoutMaxFan - 1));
				CenterX = FMath::Clamp(CenterX, (double)StopLayoutHalfWidth, FMath::Max(BarWidth - StopLayoutHalfWidth, (double)StopLayoutHalfWidth));
				Out[Sequence[K]] = { CenterX - Stops[Sequence[K]].X, 20 - FMath::Min(K, 9) };
			}
		};
		Place(SequenceRight, 1);
		Place(SequenceLeft, -1);

		return Out;
	}
}

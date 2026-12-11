// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Parameterization/BoxPacking.h"

#include "BoxTypes.h"
#include "Math/UnrealMathUtility.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace UE::Geometry
{
namespace BoxPackingLocals
{
	// Compares Min + Size against Max, the same sum that places a box. A row exactly as wide as its boxes' summed widths then fits them all.
	bool FitsIn(const FAxisAlignedBox2d& Rect, const FVector2d& Size)
	{
		return Rect.Min.X + Size.X <= Rect.Max.X && Rect.Min.Y + Size.Y <= Rect.Max.Y;
	}

	struct FShelfBoxes
	{
		// Non-finite and negative components set to 0
		TArray<FVector2d> Sizes;
		// Placement order, by decreasing height
		TArray<int32> Order;
		// Smallest width of the boxes from each position in Order to the end, with one more entry for past the end
		TArray<double> MinWidthsFrom;
		// Same as MinWidthsFrom, but over the boxes that aren't outliers
		TArray<double> KeptMinWidthsFrom;
		// Last position in Order of a box that isn't an outlier, or INDEX_NONE if all are
		int32 LastKept = INDEX_NONE;
		// Empty rectangles inside each box, relative to its min corner and clipped to it. Rectangles no wider or taller than Gap are dropped. Empty if none were given.
		TArray<TArray<FAxisAlignedBox2d>> EmptyRects;
		// Area the empty rectangles offer to other boxes at scale 1
		double EmptyArea = 0.0;

		// AspectRatio and MaxWidth set the estimated domain height used to pick outliers. MaxWidth is ignored if not positive.
		FShelfBoxes(TConstArrayView<FVector2d> InSizes, TConstArrayView<TArray<FAxisAlignedBox2d>> InEmptyRects, double Gap, double AspectRatio, double MaxWidth)
		{
			Sizes.Reserve(InSizes.Num());
			Order.Reserve(InSizes.Num());
			for (const FVector2d& Size : InSizes)
			{
				Order.Add(Sizes.Num());
				Sizes.Add(FVector2d(FMath::IsFinite(Size.X) ? FMath::Max(Size.X, 0.0) : 0.0, FMath::IsFinite(Size.Y) ? FMath::Max(Size.Y, 0.0) : 0.0));
			}
			if (InEmptyRects.Num() == InSizes.Num())
			{
				EmptyRects.SetNum(Sizes.Num());
				for (int32 BoxIdx = 0; BoxIdx < Sizes.Num(); ++BoxIdx)
				{
					for (const FAxisAlignedBox2d& Rect : InEmptyRects[BoxIdx])
					{
						// Clipping would widen a NaN rectangle to the whole box
						if (Rect.Min.ContainsNaN() || Rect.Max.ContainsNaN())
						{
							continue;
						}
						const FAxisAlignedBox2d Clipped(FVector2d::Max(Rect.Min, FVector2d::Zero()), FVector2d::Min(Rect.Max, Sizes[BoxIdx]));
						if (Clipped.Max.X - Clipped.Min.X > Gap && Clipped.Max.Y - Clipped.Min.Y > Gap)
						{
							EmptyRects[BoxIdx].Add(Clipped);
							EmptyArea += (Clipped.Width() - Gap) * (Clipped.Height() - Gap);
						}
					}
				}
			}
			// Place boxes in order of decreasing height. Scaling the boxes keeps this order.
			Order.Sort([this](int32 BoxA, int32 BoxB) { return Sizes[BoxA].Y > Sizes[BoxB].Y; });
			MinWidthsFrom.SetNumUninitialized(Order.Num() + 1);
			MinWidthsFrom[Order.Num()] = TNumericLimits<double>::Max();
			for (int32 OrderIdx = Order.Num() - 1; OrderIdx >= 0; --OrderIdx)
			{
				MinWidthsFrom[OrderIdx] = FMath::Min(MinWidthsFrom[OrderIdx + 1], Sizes[Order[OrderIdx]].X);
			}

			// Outliers are the boxes with the smallest larger side whose unscaled padded heights sum to at most 1% of the estimated domain height.
			// PackAtWidth ignores outliers when dropping free rectangles while other boxes remain. At worst each outlier gets a new shelf of its own height.
			constexpr double OutlierHeightFraction = 0.01;
			double PaddedArea = 0.0;
			for (const FVector2d& Size : Sizes)
			{
				PaddedArea += (Size.X + Gap) * (Size.Y + Gap);
			}
			double DomainHeight = FMath::Sqrt(PaddedArea / AspectRatio);
			if (MaxWidth > 0.0)
			{
				DomainHeight = FMath::Min(DomainHeight, MaxWidth / AspectRatio);
			}
			const double OutlierHeightBudget = OutlierHeightFraction * DomainHeight;
			auto IsSmaller = [this](int32 BoxA, int32 BoxB) { return Sizes[BoxA].GetMax() < Sizes[BoxB].GetMax(); };
			TArray<int32> ByLargerSide = Order;
			ByLargerSide.Heapify(IsSmaller);
			TArray<bool> IsOutlier;
			IsOutlier.SetNumZeroed(Sizes.Num());
			double OutlierHeightSum = 0.0;
			while (!ByLargerSide.IsEmpty())
			{
				int32 BoxIdx = INDEX_NONE;
				ByLargerSide.HeapPop(BoxIdx, IsSmaller, EAllowShrinking::No);
				OutlierHeightSum += Sizes[BoxIdx].Y + Gap;
				if (OutlierHeightSum > OutlierHeightBudget)
				{
					break;
				}
				IsOutlier[BoxIdx] = true;
			}
			KeptMinWidthsFrom.SetNumUninitialized(Order.Num() + 1);
			KeptMinWidthsFrom[Order.Num()] = TNumericLimits<double>::Max();
			for (int32 OrderIdx = Order.Num() - 1; OrderIdx >= 0; --OrderIdx)
			{
				const int32 BoxIdx = Order[OrderIdx];
				KeptMinWidthsFrom[OrderIdx] = IsOutlier[BoxIdx] ? KeptMinWidthsFrom[OrderIdx + 1] : FMath::Min(KeptMinWidthsFrom[OrderIdx + 1], Sizes[BoxIdx].X);
				if (LastKept == INDEX_NONE && !IsOutlier[BoxIdx])
				{
					LastKept = OrderIdx;
				}
			}
		}

		// Places the boxes on shelves of the given width. Returns the height of the shelves.
		// Scales boxes by Scale and pads them by Gap / 2 on every side. Puts each box in the smallest free rectangle it fits in, or on a new shelf if none fits.
		// Boxes wider than Width overflow it.
		double PackAtWidth(double Scale, double Gap, double Width, TArray<FVector2d>& OutMinCorners) const
		{
			const double Padding = 0.5 * Gap;
			const double MinHeight = Order.IsEmpty() ? 0.0 : Sizes[Order.Last()].Y * Scale + Gap;
			const double KeptMinHeight = LastKept == INDEX_NONE ? MinHeight : Sizes[Order[LastKept]].Y * Scale + Gap;

			TArray<FAxisAlignedBox2d> FreeRects;
			double ShelvesHeight = 0.0;
			for (int32 OrderIdx = 0; OrderIdx < Order.Num(); ++OrderIdx)
			{
				const int32 BoxIdx = Order[OrderIdx];
				const FVector2d Padded = Sizes[BoxIdx] * Scale + Gap;
				int32 BestRect = INDEX_NONE;
				double BestArea = TNumericLimits<double>::Max();
				double BestHeight = TNumericLimits<double>::Max();
				for (int32 RectIdx = 0; RectIdx < FreeRects.Num(); ++RectIdx)
				{
					const FAxisAlignedBox2d& FreeRect = FreeRects[RectIdx];
					const double RectHeight = FreeRect.Height();
					const double RectArea = FreeRect.Width() * RectHeight;
					if (FitsIn(FreeRect, Padded) && (RectArea < BestArea || (RectArea == BestArea && RectHeight < BestHeight)))
					{
						BestRect = RectIdx;
						BestArea = RectArea;
						BestHeight = RectHeight;
					}
				}
				if (BestRect == INDEX_NONE)
				{
					BestRect = FreeRects.Add(FAxisAlignedBox2d(FVector2d(0.0, ShelvesHeight), FVector2d(Width, ShelvesHeight + Padded.Y)));
					ShelvesHeight += Padded.Y;
				}
				const FAxisAlignedBox2d Rect = FreeRects[BestRect];
				FreeRects.RemoveAtSwap(BestRect, EAllowShrinking::No);
				OutMinCorners[BoxIdx] = Rect.Min + Padding;

				// Split the leftover space in two. The rectangle above the box spans the full width if the space beside it is no wider than the space above is tall.
				const FVector2d BoxMax = Rect.Min + Padded;
				const bool bAboveSpansRect = Rect.Max.X - BoxMax.X <= Rect.Max.Y - BoxMax.Y;
				FreeRects.Add(FAxisAlignedBox2d(FVector2d(BoxMax.X, Rect.Min.Y), FVector2d(Rect.Max.X, bAboveSpansRect ? BoxMax.Y : Rect.Max.Y)));
				FreeRects.Add(FAxisAlignedBox2d(FVector2d(Rect.Min.X, BoxMax.Y), FVector2d(bAboveSpansRect ? Rect.Max.X : BoxMax.X, Rect.Max.Y)));
				// Add this box's empty rectangles as free space, inset so boxes placed in them keep Gap from its content
				if (!EmptyRects.IsEmpty())
				{
					for (const FAxisAlignedBox2d& Empty : EmptyRects[BoxIdx])
					{
						FreeRects.Add(FAxisAlignedBox2d(Rect.Min + Empty.Min * Scale + Gap, Rect.Min + Empty.Max * Scale));
					}
				}

				// Drop rectangles no remaining box fits in. Ignore the outliers while other boxes remain.
				const bool bOnlyOutliersRemain = OrderIdx >= LastKept;
				const double NextMinWidth = (bOnlyOutliersRemain ? MinWidthsFrom[OrderIdx + 1] : KeptMinWidthsFrom[OrderIdx + 1]) * Scale + Gap;
				const double NextMinHeight = bOnlyOutliersRemain ? MinHeight : KeptMinHeight;
				for (int32 RectIdx = FreeRects.Num() - 1; RectIdx >= 0; --RectIdx)
				{
					const FAxisAlignedBox2d& FreeRect = FreeRects[RectIdx];
					if (FreeRect.Width() <= 0.0 || FreeRect.Height() <= 0.0 || !FitsIn(FreeRect, FVector2d(NextMinWidth, NextMinHeight)))
					{
						FreeRects.RemoveAtSwap(RectIdx, EAllowShrinking::No);
					}
				}
				// Bound the search for each box. Past the limit, drop the smallest rectangle.
				constexpr int32 MaxFreeRects = 256;
				while (FreeRects.Num() > MaxFreeRects)
				{
					int32 SmallestRect = 0;
					for (int32 RectIdx = 1; RectIdx < FreeRects.Num(); ++RectIdx)
					{
						if (FreeRects[RectIdx].Area() < FreeRects[SmallestRect].Area())
						{
							SmallestRect = RectIdx;
						}
					}
					FreeRects.RemoveAtSwap(SmallestRect, EAllowShrinking::No);
				}
			}
			return ShelvesHeight;
		}
	};

	// Places the boxes in the narrowest domain found with the given aspect ratio. Returns the domain's size.
	FVector2d PackInSmallestDomain(const FShelfBoxes& Boxes, double Gap, double AspectRatio, TArray<FVector2d>& OutMinCorners)
	{
		double PaddedArea = 0.0;
		double PaddedWidthSum = 0.0;
		FVector2d LargestPadded = FVector2d::Zero();
		// Sum the widths in placement order, to match PackAtWidth's sums exactly
		for (int32 BoxIdx : Boxes.Order)
		{
			const FVector2d Padded = Boxes.Sizes[BoxIdx] + Gap;
			PaddedArea += Padded.X * Padded.Y;
			PaddedWidthSum += Padded.X;
			LargestPadded = FVector2d::Max(LargestPadded, Padded);
		}

		// Find the narrowest width whose shelves are no taller than the aspect ratio allows.
		// The domain is at least as wide as the widest box, and at least as tall as the tallest.
		// Boxes in other boxes' empty rectangles take no area of their own
		const double MinWidth = FMath::Max3(FMath::Sqrt(FMath::Max(PaddedArea - Boxes.EmptyArea, 0.0) * AspectRatio), LargestPadded.X, LargestPadded.Y * AspectRatio);
		// At MaxWidth all boxes fit on one shelf, which is no taller than the aspect ratio allows
		const double MaxWidth = FMath::Max(PaddedWidthSum, MinWidth);
		double FitWidth = MinWidth;
		double FitHeight = Boxes.PackAtWidth(1.0, Gap, FitWidth, OutMinCorners);
		if (FitHeight * AspectRatio > FitWidth)
		{
			// Grow the width until the shelves fit or it reaches MaxWidth. Start with a factor of 1.02 and square it each step.
			double FailWidth = MinWidth;
			double Growth = 1.02;
			while (true)
			{
				FitWidth = FMath::Min(FailWidth * Growth, MaxWidth);
				FitHeight = Boxes.PackAtWidth(1.0, Gap, FitWidth, OutMinCorners);
				if (FitHeight * AspectRatio <= FitWidth || FitWidth >= MaxWidth)
				{
					break;
				}
				FailWidth = FitWidth;
				Growth *= Growth;
			}
			// Bisect between the widest width that failed and the narrowest that fit, to within 0.1%.
			// The shelf height isn't monotonic in the width. Bisection can miss a narrower fit, but keeps a width that fits.
			constexpr double WidthTolerance = 1.001;
			constexpr int32 MaxBisections = 64;
			for (int32 Bisection = 0; Bisection < MaxBisections && FitWidth > FailWidth * WidthTolerance; ++Bisection)
			{
				const double MidWidth = FMath::Sqrt(FailWidth * FitWidth);
				const double MidHeight = Boxes.PackAtWidth(1.0, Gap, MidWidth, OutMinCorners);
				if (MidHeight * AspectRatio <= MidWidth)
				{
					FitWidth = MidWidth;
					FitHeight = MidHeight;
				}
				else
				{
					FailWidth = MidWidth;
				}
			}
			// Bisection leaves OutMinCorners at the last width tried
			FitHeight = Boxes.PackAtWidth(1.0, Gap, FitWidth, OutMinCorners);
		}
		// Grow the shorter side so the domain has the aspect ratio
		return FVector2d(FMath::Max(FitWidth, FitHeight * AspectRatio), FMath::Max(FitHeight, FitWidth / AspectRatio));
	}

	// Places the boxes in a domain of the given size, scaled by the largest factor up to 1 found to fit. The gap isn't scaled.
	// Returns the scale, or 0 if no positive scale is found to fit. OutMinCorners is only valid for a positive scale.
	double PackScaledInDomain(const FShelfBoxes& Boxes, double Gap, FVector2d DomainSize, TArray<FVector2d>& OutMinCorners)
	{
		double WidestBox = 0.0;
		for (const FVector2d& Size : Boxes.Sizes)
		{
			WidestBox = FMath::Max(WidestBox, Size.X);
		}
		// Every box must fit across the domain, and the shelves must fit in its height
		auto Fits = [&Boxes, &OutMinCorners, Gap, DomainSize, WidestBox](double Scale)
		{
			return WidestBox * Scale + Gap <= DomainSize.X && Boxes.PackAtWidth(Scale, Gap, DomainSize.X, OutMinCorners) <= DomainSize.Y;
		};
		if (Fits(1.0))
		{
			return 1.0;
		}
		if (!Fits(0.0))
		{
			return 0.0;
		}
		// Bisect between the largest scale that fit and the smallest that failed, to within 0.1%.
		// The shelf height isn't monotonic in the scale. Bisection can miss a larger fit, but keeps a scale that fits.
		double FitScale = 0.0;
		double FailScale = 1.0;
		constexpr double ScaleTolerance = 1.001;
		constexpr int32 MaxBisections = 64;
		for (int32 Bisection = 0; Bisection < MaxBisections && FailScale > FitScale * ScaleTolerance; ++Bisection)
		{
			const double MidScale = 0.5 * (FitScale + FailScale);
			if (Fits(MidScale))
			{
				FitScale = MidScale;
			}
			else
			{
				FailScale = MidScale;
			}
		}
		// Bisection leaves OutMinCorners at the last scale tried
		Boxes.PackAtWidth(FitScale, Gap, DomainSize.X, OutMinCorners);
		return FitScale;
	}
} // namespace BoxPackingLocals

const FGuid BoxPackingAlgorithmVersion(0x0821C6F7, 0x65E64315, 0xB6EAA8E1, 0x66FEF4C1);

FBoxPackResult PackBoxes(TConstArrayView<FVector2d> Sizes, double Gap, TArray<FVector2d>& OutMinCorners, double AspectRatio, double MaxWidth, TConstArrayView<TArray<FAxisAlignedBox2d>> EmptyRects)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(PackBoxes);
	using namespace BoxPackingLocals;

	Gap = FMath::IsFinite(Gap) ? FMath::Max(Gap, 0.0) : 0.0;
	if (!FMath::IsFinite(AspectRatio) || AspectRatio <= 0.0)
	{
		AspectRatio = 1.0;
	}
	const FShelfBoxes Boxes(Sizes, EmptyRects, Gap, AspectRatio, MaxWidth);
	OutMinCorners.SetNum(Sizes.Num());
	FBoxPackResult Result;
	Result.DomainSize = PackInSmallestDomain(Boxes, Gap, AspectRatio, OutMinCorners);
	if (!(MaxWidth > 0.0) || Result.DomainSize.X <= MaxWidth)
	{
		return Result;
	}

	// Shrink the boxes to fit the largest allowed domain, keeping the gap
	const double UniformScale = MaxWidth / Result.DomainSize.X;
	Result.DomainSize = FVector2d(MaxWidth, MaxWidth / AspectRatio);
	TArray<FVector2d> ScaledMinCorners;
	ScaledMinCorners.SetNum(Sizes.Num());
	Result.BoxScale = PackScaledInDomain(Boxes, Gap, Result.DomainSize, ScaledMinCorners);
	if (Result.BoxScale > 0.0)
	{
		OutMinCorners = MoveTemp(ScaledMinCorners);
	}
	else
	{
		// The gaps alone don't fit. Scale the unconstrained packing down instead, gap included.
		for (FVector2d& MinCorner : OutMinCorners)
		{
			MinCorner *= UniformScale;
		}
		Result.BoxScale = UniformScale;
		Result.GapScale = UniformScale;
	}
	return Result;
}
} // namespace UE::Geometry

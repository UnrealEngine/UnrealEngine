// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionChannelBorderTexels.h"

#include "Containers/Map.h"
#include "Math/NumericLimits.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector2D.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

namespace UE::MeshPartition
{

namespace MeshPartitionChannelBorderTexelsLocals
{
	// Search radius around island edges, in texels. Should be above sqrt(2), since bilinear samples inside an island read texels that far out.
	constexpr double MaxEdgeDistance = 2.0;

	struct FClosestEdgePoint
	{
		double DistanceSqr = 0.0;
		FChannelBorderTexelSample Sample;
	};

	uint64 MakeEdgeKey(const int32 InElementA, const int32 InElementB)
	{
		return ((uint64)(uint32)FMath::Min(InElementA, InElementB) << 32) | (uint64)(uint32)FMath::Max(InElementA, InElementB);
	}
}

TArray<FChannelBorderTexelSample> FindChannelBorderTexels(TConstArrayView<int32> InIndices, TConstArrayView<FVector2f> InUVs, FUint32Vector2 InResolution)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(MeshPartition::FindChannelBorderTexels);
	using namespace MeshPartitionChannelBorderTexelsLocals;

	check(InResolution.X <= 0xFFFF && InResolution.Y <= 0xFFFF);
	if (InResolution.X == 0 || InResolution.Y == 0)
	{
		return {};
	}

	TArray<uint64> EdgeKeys;
	EdgeKeys.Reserve(InIndices.Num());
	for (int32 Corner = 0; Corner + 2 < InIndices.Num(); Corner += 3)
	{
		for (int32 Side = 0; Side < 3; ++Side)
		{
			EdgeKeys.Add(MakeEdgeKey(InIndices[Corner + Side], InIndices[Corner + (Side + 1) % 3]));
		}
	}
	EdgeKeys.Sort();

	const FVector2d Resolution((double)InResolution.X, (double)InResolution.Y);
	const int32 MaxX = (int32)InResolution.X - 1;
	const int32 MaxY = (int32)InResolution.Y - 1;
	TMap<uint32, FClosestEdgePoint> ClosestPerTexel;

	for (int32 KeyIndex = 0; KeyIndex < EdgeKeys.Num();)
	{
		int32 RunEnd = KeyIndex + 1;
		while (RunEnd < EdgeKeys.Num() && EdgeKeys[RunEnd] == EdgeKeys[KeyIndex])
		{
			++RunEnd;
		}
		const bool bIsIslandEdge = (RunEnd - KeyIndex) == 1;
		const uint64 EdgeKey = EdgeKeys[KeyIndex];
		KeyIndex = RunEnd;
		if (!bIsIslandEdge)
		{
			continue;
		}

		const int32 ElementA = (int32)(uint32)(EdgeKey >> 32);
		const int32 ElementB = (int32)(uint32)(EdgeKey & 0xFFFFFFFFull);
		const FVector2d PointA = FVector2d(InUVs[ElementA]) * Resolution;
		const FVector2d PointB = FVector2d(InUVs[ElementB]) * Resolution;
		const FVector2d Edge = PointB - PointA;
		const double EdgeLengthSqr = Edge.SquaredLength();

		// Texel X covers [X, X + 1) and its center is X + 0.5
		const int32 FirstX = FMath::Max(0, FMath::FloorToInt32(FMath::Min(PointA.X, PointB.X) - MaxEdgeDistance - 0.5));
		const int32 LastX = FMath::Min(MaxX, FMath::CeilToInt32(FMath::Max(PointA.X, PointB.X) + MaxEdgeDistance - 0.5));
		const int32 FirstY = FMath::Max(0, FMath::FloorToInt32(FMath::Min(PointA.Y, PointB.Y) - MaxEdgeDistance - 0.5));
		const int32 LastY = FMath::Min(MaxY, FMath::CeilToInt32(FMath::Max(PointA.Y, PointB.Y) + MaxEdgeDistance - 0.5));

		for (int32 Y = FirstY; Y <= LastY; ++Y)
		{
			// Only the part of the edge within MaxEdgeDistance of this row can be close to its texel centers
			const double RowCenter = (double)Y + 0.5;
			double RowFirstParam = 0.0;
			double RowLastParam = 1.0;
			if (Edge.Y != 0.0)
			{
				const double ParamA = (RowCenter - MaxEdgeDistance - PointA.Y) / Edge.Y;
				const double ParamB = (RowCenter + MaxEdgeDistance - PointA.Y) / Edge.Y;
				RowFirstParam = FMath::Clamp(FMath::Min(ParamA, ParamB), 0.0, 1.0);
				RowLastParam = FMath::Clamp(FMath::Max(ParamA, ParamB), 0.0, 1.0);
			}
			const double RowMinX = FMath::Min(PointA.X + RowFirstParam * Edge.X, PointA.X + RowLastParam * Edge.X);
			const double RowMaxX = FMath::Max(PointA.X + RowFirstParam * Edge.X, PointA.X + RowLastParam * Edge.X);
			const int32 RowFirstX = FMath::Max(FirstX, FMath::FloorToInt32(RowMinX - MaxEdgeDistance - 0.5));
			const int32 RowLastX = FMath::Min(LastX, FMath::CeilToInt32(RowMaxX + MaxEdgeDistance - 0.5));
			for (int32 X = RowFirstX; X <= RowLastX; ++X)
			{
				const FVector2d Center((double)X + 0.5, (double)Y + 0.5);
				const double EdgeParam = EdgeLengthSqr > 0.0 ? FMath::Clamp((Center - PointA).Dot(Edge) / EdgeLengthSqr, 0.0, 1.0) : 0.0;
				const double DistanceSqr = (PointA + EdgeParam * Edge - Center).SquaredLength();
				if (DistanceSqr > MaxEdgeDistance * MaxEdgeDistance)
				{
					continue;
				}

				const uint32 PackedTexel = (uint32)X | ((uint32)Y << 16);
				FClosestEdgePoint* Closest = ClosestPerTexel.Find(PackedTexel);
				if (!Closest)
				{
					Closest = &ClosestPerTexel.Add(PackedTexel, FClosestEdgePoint{ .DistanceSqr = TNumericLimits<double>::Max() });
				}
				if (DistanceSqr < Closest->DistanceSqr)
				{
					Closest->DistanceSqr = DistanceSqr;
					Closest->Sample = FChannelBorderTexelSample{ .PackedTexel = PackedTexel, .ElementA = ElementA, .ElementB = ElementB, .EdgeParam = (float)EdgeParam };
				}
			}
		}
	}

	TArray<FChannelBorderTexelSample> Samples;
	Samples.Reserve(ClosestPerTexel.Num());
	for (const TPair<uint32, FClosestEdgePoint>& Entry : ClosestPerTexel)
	{
		Samples.Add(Entry.Value.Sample);
	}
	Samples.Sort([](const FChannelBorderTexelSample& InA, const FChannelBorderTexelSample& InB) { return InA.PackedTexel < InB.PackedTexel; });
	return Samples;
}

} // namespace UE::MeshPartition

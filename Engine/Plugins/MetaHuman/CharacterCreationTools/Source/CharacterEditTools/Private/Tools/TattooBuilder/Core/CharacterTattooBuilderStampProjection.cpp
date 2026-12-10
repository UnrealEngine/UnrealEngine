// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Core/CharacterTattooBuilderStampProjection.h"

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/IntPoint.h"
#include "Misc/ScopeLock.h"
#include "Misc/SecureHash.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderUtils.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderAnchors.h"
#include "Tools/TattooBuilder/Core/CharacterTattooBuilderSkinSurface.h"
#include "VectorTypes.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderStampProjection"

namespace UE::CharacterEditTools::Tattoo::Projection::Private
{
	/** Projector-space corner (prototype poly entry): u, v, normalized depth, facing, surface U, surface V. */
	struct FCorner
	{
		double V[6];

		double operator[](int32 InIndex) const
		{
			return V[InIndex];
		}
	};

	using FPolygon = TArray<FCorner, TInlineAllocator<12>>;

	double Cross2(const FCorner& InA, const FCorner& InB, const FCorner& InC)
	{
		return (InB[0] - InA[0]) * (InC[1] - InA[1]) - (InB[1] - InA[1]) * (InC[0] - InA[0]);
	}

	/** surface_stamp._area on the projector (u, v) components. */
	double Area(TConstArrayView<FCorner> InPolygon)
	{
		if (InPolygon.Num() < 3)
		{
			return 0.0;
		}
		double Sum = 0.0;
		for (int32 Index = 1; Index + 1 < InPolygon.Num(); ++Index)
		{
			Sum += Cross2(InPolygon[0], InPolygon[Index], InPolygon[Index + 1]);
		}
		return FMath::Abs(Sum) * 0.5;
	}

	/** _area on the surface UV components. */
	double UVArea(TConstArrayView<FCorner> InPolygon)
	{
		if (InPolygon.Num() < 3)
		{
			return 0.0;
		}
		double Sum = 0.0;
		const FCorner& A = InPolygon[0];
		for (int32 Index = 1; Index + 1 < InPolygon.Num(); ++Index)
		{
			const FCorner& B = InPolygon[Index];
			const FCorner& C = InPolygon[Index + 1];
			Sum += (B[4] - A[4]) * (C[5] - A[5]) - (B[5] - A[5]) * (C[4] - A[4]);
		}
		return FMath::Abs(Sum) * 0.5;
	}

	double Dist2(const FCorner& InA, const FCorner& InB)
	{
		return FMath::Sqrt(FMath::Square(InA[0] - InB[0]) + FMath::Square(InA[1] - InB[1]));
	}

	/** surface_stamp._clip: keep distance >= 0, dedupe at 1e-12, empty when the area is <= 1e-14. */
	template<typename FDistance>
	void Clip(TConstArrayView<FCorner> InPolygon, FDistance&& InDistance, FPolygon& OutPolygon)
	{
		FPolygon Out;
		const int32 Num = InPolygon.Num();
		for (int32 Index = 0; Index < Num; ++Index)
		{
			const FCorner& P = InPolygon[Index];
			const FCorner& Q = InPolygon[(Index + 1) % Num];
			const double A = InDistance(P);
			const double B = InDistance(Q);
			if (A >= 0.0)
			{
				Out.Add(P);
			}
			if ((A < 0.0) != (B < 0.0))
			{
				const double T = A / (A - B);
				FCorner& Corner = Out.AddDefaulted_GetRef();
				for (int32 Axis = 0; Axis < 6; ++Axis)
				{
					Corner.V[Axis] = P.V[Axis] + T * (Q.V[Axis] - P.V[Axis]);
				}
			}
		}
		OutPolygon.Reset();
		for (const FCorner& Corner : Out)
		{
			if (OutPolygon.IsEmpty() || Dist2(Corner, OutPolygon.Last()) > 1e-12)
			{
				OutPolygon.Add(Corner);
			}
		}
		if (OutPolygon.Num() > 1 && Dist2(OutPolygon[0], OutPolygon.Last()) <= 1e-12)
		{
			OutPolygon.Pop(EAllowShrinking::No);
		}
		if (Area(OutPolygon) <= 1e-14)
		{
			OutPolygon.Reset();
		}
	}

	/** A projector-space axis limit (prototype limits). */
	struct FLimit
	{
		int32 Axis;
		double Low;
		double High;
	};

	/** _edge_interval: the surviving parameter range of edge InA -> InB, or false. */
	bool EdgeInterval(const FCorner& InA, const FCorner& InB, TConstArrayView<FLimit> InLimits, FVector2d& OutInterval)
	{
		double Lo = 0.0;
		double Hi = 1.0;
		for (const FLimit& Limit : InLimits)
		{
			const double Pairs[2][2] = { { InA[Limit.Axis] - Limit.Low, InB[Limit.Axis] - Limit.Low }, { Limit.High - InA[Limit.Axis], Limit.High - InB[Limit.Axis] } };
			for (const double (&Pair)[2] : Pairs)
			{
				const double P = Pair[0];
				const double Q = Pair[1];
				if (P < 0.0 && Q < 0.0)
				{
					return false;
				}
				if ((P < 0.0) != (Q < 0.0))
				{
					const double T = P / (P - Q);
					if (P < 0.0)
					{
						Lo = FMath::Max(Lo, T);
					}
					else
					{
						Hi = FMath::Min(Hi, T);
					}
				}
			}
		}
		if (Hi - Lo > 1e-10)
		{
			OutInterval = FVector2d(Lo, Hi);
			return true;
		}
		return false;
	}

	/** _occluder_planes: the occluder's convex edges (inside >= 0) and its depth plane (occluder nearer >= 0). */
	struct FOccluderPlanes
	{
		TArray<FCorner, TInlineAllocator<12>> Edges;
		double Sign = 1.0;
		double X = 0.0;
		double Y = 0.0;
		double Z = 0.0;
		double DepthEpsilon = 1e-7;
		bool bValid = false;

		int32 Num() const
		{
			return Edges.Num() + 1;
		}

		double Distance(int32 InPlane, const FCorner& InPoint) const
		{
			if (InPlane < Edges.Num())
			{
				const FCorner& A = Edges[InPlane];
				const FCorner& B = Edges[(InPlane + 1) % Edges.Num()];
				return Sign * Cross2(A, B, InPoint);
			}
			return X * InPoint[0] + Y * InPoint[1] + Z - InPoint[2] - DepthEpsilon;
		}
	};

	FOccluderPlanes MakeOccluderPlanes(TConstArrayView<FCorner> InOccluder, double InDepthEpsilon)
	{
		FOccluderPlanes Planes;
		Planes.DepthEpsilon = InDepthEpsilon;
		const FCorner& A = InOccluder[0];
		// _depth_plane: the first non-degenerate fan triangle.
		for (int32 Index = 1; Index + 1 < InOccluder.Num(); ++Index)
		{
			const FCorner& B = InOccluder[Index];
			const FCorner& C = InOccluder[Index + 1];
			const double Det = Cross2(A, B, C);
			if (FMath::Abs(Det) > 1e-14)
			{
				Planes.X = ((B[2] - A[2]) * (C[1] - A[1]) - (C[2] - A[2]) * (B[1] - A[1])) / Det;
				Planes.Y = ((B[0] - A[0]) * (C[2] - A[2]) - (C[0] - A[0]) * (B[2] - A[2])) / Det;
				Planes.Z = A[2] - Planes.X * A[0] - Planes.Y * A[1];
				Planes.bValid = true;
				break;
			}
		}
		double Signed = 0.0;
		for (int32 Index = 1; Index + 1 < InOccluder.Num(); ++Index)
		{
			Signed += Cross2(InOccluder[0], InOccluder[Index], InOccluder[Index + 1]);
		}
		Planes.Sign = Signed > 0.0 ? 1.0 : -1.0;
		Planes.Edges.Append(InOccluder.GetData(), InOccluder.Num());
		return Planes;
	}

	/** _subtract_occluder: the parts of InSubject outside the region where the occluder is nearer the projector. */
	void SubtractOccluder(const FPolygon& InSubject, const FOccluderPlanes& InPlanes, TArray<FPolygon>& OutParts)
	{
		FPolygon Overlap = InSubject;
		FPolygon Next;
		for (int32 Plane = 0; Plane < InPlanes.Num(); ++Plane)
		{
			Clip(Overlap, [&InPlanes, Plane](const FCorner& InCorner) { return InPlanes.Distance(Plane, InCorner); }, Next);
			Swap(Overlap, Next);
			if (Overlap.IsEmpty())
			{
				OutParts.Add(InSubject);
				return;
			}
		}
		FPolygon Inside = InSubject;
		FPolygon Part;
		for (int32 Plane = 0; Plane < InPlanes.Num(); ++Plane)
		{
			Clip(Inside, [&InPlanes, Plane](const FCorner& InCorner) { return -InPlanes.Distance(Plane, InCorner); }, Part);
			if (!Part.IsEmpty())
			{
				OutParts.Add(Part);
			}
			Clip(Inside, [&InPlanes, Plane](const FCorner& InCorner) { return InPlanes.Distance(Plane, InCorner); }, Next);
			Swap(Inside, Next);
			if (Inside.IsEmpty())
			{
				break;
			}
		}
	}

	/** _cells: projector-grid cells touched by the polygon's (u, v) bounds. */
	template<typename FFunc>
	void ForEachCell(TConstArrayView<FCorner> InPolygon, int32 InDivisions, FFunc&& InFunc)
	{
		double MinU = TNumericLimits<double>::Max();
		double MinV = TNumericLimits<double>::Max();
		double MaxU = TNumericLimits<double>::Lowest();
		double MaxV = TNumericLimits<double>::Lowest();
		for (const FCorner& Corner : InPolygon)
		{
			MinU = FMath::Min(MinU, Corner[0]);
			MaxU = FMath::Max(MaxU, Corner[0]);
			MinV = FMath::Min(MinV, Corner[1]);
			MaxV = FMath::Max(MaxV, Corner[1]);
		}
		const int32 X0 = FMath::FloorToInt32(MinU * InDivisions);
		const int32 X1 = FMath::FloorToInt32(MaxU * InDivisions);
		const int32 Y0 = FMath::FloorToInt32(MinV * InDivisions);
		const int32 Y1 = FMath::FloorToInt32(MaxV * InDivisions);
		for (int32 X = X0; X <= X1; ++X)
		{
			for (int32 Y = Y0; Y <= Y1; ++Y)
			{
				InFunc(FIntPoint(X, Y));
			}
		}
	}

	/** Global face id: snapshot surface + triangle, ordered surface first (deterministic sorted iteration). */
	struct FFace
	{
		int32 Surface = 0;
		int32 Triangle = 0;

		bool operator==(const FFace& InOther) const
		{
			return Surface == InOther.Surface && Triangle == InOther.Triangle;
		}

		bool operator<(const FFace& InOther) const
		{
			return Surface != InOther.Surface ? Surface < InOther.Surface : Triangle < InOther.Triangle;
		}

		friend uint32 GetTypeHash(const FFace& InFace)
		{
			return HashCombineFast(::GetTypeHash(InFace.Surface), ::GetTypeHash(InFace.Triangle));
		}
	};

	/** A clipped candidate: the clipped polygon, the original corners and the per-edge surviving intervals (edge c -> c+1). */
	struct FClipped
	{
		FPolygon Polygon;
		FCorner Corners[3];
		bool bEdgeValid[3] = { false, false, false };
		FVector2d EdgeIntervals[3];
	};

	/** One neighbour across an edge: the face, its edge index and whether its edge runs the other way. */
	struct FNeighbour
	{
		int32 Edge = 0;
		FFace Face;
		int32 OtherEdge = 0;
		bool bFlipped = false;
	};

	/** Edge index and direction on a triangle for the edge between corners InC0 and InC1. */
	void EdgeOf(uint8 InC0, uint8 InC1, int32& OutEdge, bool& bOutForward)
	{
		if ((InC0 + 1) % 3 == InC1)
		{
			OutEdge = InC0;
			bOutForward = true;
		}
		else
		{
			OutEdge = InC1;
			bOutForward = false;
		}
	}

	FText Cancelled()
	{
		return LOCTEXT("Cancelled", "Stamp projection was cancelled.");
	}

	FText OverBudget()
	{
		return LOCTEXT("Budget", "Stamp projection exceeds its geometry budget");
	}

	FString FormatDouble(double InValue)
	{
		return FString::Printf(TEXT("%.17g"), InValue);
	}
}

bool FCharacterTattooBuilderStampProjection::Project(const FCharacterTattooBuilderSkinSnapshot& InSnapshot, const FCharacterTattooBuilderLayer& InStampLayer,
	int32 InMaxTriangles, bool bInBuildPatches, bool bInExactOcclusion, TFunctionRef<bool()> InCancel, FCharacterTattooBuilderProjectedPatch& OutPatch, FText& OutError)
{
	using namespace UE::CharacterEditTools::Tattoo::Projection::Private;

	OutPatch = FCharacterTattooBuilderProjectedPatch();
	OutPatch.PerSurface.SetNum(InSnapshot.Surfaces.Num());
	OutPatch.ConnectedTriangles.SetNum(InSnapshot.Surfaces.Num());
	OutError = FText::GetEmpty();

	const FCharacterTattooBuilderStamp& Stamp = InStampLayer.Stamp;
	if (InStampLayer.Kind != ECharacterTattooBuilderLayerKind::Stamp)
	{
		OutError = LOCTEXT("NotStamp", "Only stamp layers can be projected.");
		return false;
	}
	if (!UE::CharacterEditTools::Tattoo::Anchors::Resolve(InSnapshot, Stamp.Anchor, OutError))
	{
		return false;
	}
	if (!FMath::IsFinite(Stamp.SizeCm.X) || !FMath::IsFinite(Stamp.SizeCm.Y) || !FMath::IsFinite(Stamp.DepthCm) || !FMath::IsFinite(Stamp.RotationDegrees)
		|| !FMath::IsFinite(Stamp.MinFacing) || Stamp.SizeCm.X <= 0.0 || Stamp.SizeCm.Y <= 0.0 || Stamp.DepthCm <= 0.f)
	{
		OutError = LOCTEXT("BadStamp", "The stamp size, depth, rotation and minimum facing must be finite, size and depth above 0.");
		return false;
	}

	const int32 AnchorSurface = InSnapshot.FindSurface(Stamp.Anchor.Surface);
	const FCharacterTattooBuilderSkinSurface& Primary = *InSnapshot.Surfaces[AnchorSurface];
	const FVector3d Center = Primary.PointAt(Stamp.Anchor.Triangle, Stamp.Anchor.Barycentric);
	const double Width = Stamp.SizeCm.X;
	const double Height = Stamp.SizeCm.Y;
	const double Depth = Stamp.DepthCm;
	const double Angle = FMath::DegreesToRadians(double(Stamp.RotationDegrees));
	const double C = FMath::Cos(Angle);
	const double S = FMath::Sin(Angle);
	const FVector3d AnchorRight(Stamp.Anchor.Right);
	const FVector3d AnchorUp(Stamp.Anchor.Up);
	const FVector3d Normal(Stamp.Anchor.Normal);
	const FVector3d Right = AnchorRight * C + AnchorUp * S;
	const FVector3d Up = AnchorRight * -S + AnchorUp * C;

	FCharacterTattooBuilderStampProjector& Projector = OutPatch.Projector;
	Projector.Center = FVector3f(Center);
	Projector.Right = FVector3f(Right);
	Projector.Up = FVector3f(Up);
	Projector.Normal = FVector3f(Normal);
	Projector.SizeCm = FVector3f(float(Width), float(Height), float(Depth));
	Projector.MinFacing = Stamp.MinFacing;

	if (!InStampLayer.bVisible || InStampLayer.Opacity == 0.f)
	{
		// Prototype: hidden stamps project to an empty patch (anchors still validated).
		return true;
	}
	if (InMaxTriangles < 1)
	{
		OutError = LOCTEXT("BadBudget", "Invalid projection geometry budget");
		return false;
	}

	const bool bSkinScope = Stamp.Scope == ECharacterTattooBuilderStampScope::Skin;
	const FLimit Limits[4] = { { 0, 0.0, 1.0 }, { 1, 0.0, 1.0 }, { 2, -1.0, 1.0 }, { 3, double(Stamp.MinFacing), 1.000001 } };
	const double Radius = FMath::Sqrt(FMath::Square(Width * 0.5) + FMath::Square(Height * 0.5) + FMath::Square(Depth)) + 1e-7;

	// 1-3: candidates of every surface, clipped in projector space.
	TMap<FFace, FClipped> Clipped;
	TMap<FIntPoint, TArray<FFace>> Grid;
	TArray<FFace> ClippedOrder;
	int32 CandidateIndex = 0;
	TArray<int32> Candidates;
	for (int32 SurfaceIndex = 0; SurfaceIndex < InSnapshot.Surfaces.Num(); ++SurfaceIndex)
	{
		const FCharacterTattooBuilderSkinSurface& Surface = *InSnapshot.Surfaces[SurfaceIndex];
		const TArray<int32>& Indices = Surface.Data->Indices;
		const TArray<FVector2f>& UVs = Surface.Data->UV0s;
		Surface.TriangleIndex.Query(Center - FVector3d(Radius), Center + FVector3d(Radius), Candidates);
		for (const int32 Triangle : Candidates)
		{
			if (CandidateIndex++ % 32 == 0 && InCancel())
			{
				OutError = Cancelled();
				return false;
			}
			FClipped Entry;
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				const int32 Vertex = Indices[Triangle * 3 + Corner];
				const FVector3d Delta = Surface.Positions[Vertex] - Center;
				Entry.Corners[Corner] = { { 0.5 + Delta.Dot(Right) / Width, 0.5 - Delta.Dot(Up) / Height, Delta.Dot(Normal) / Depth,
					Surface.UnitNormals[Vertex].Dot(Normal), double(UVs[Vertex].X), double(UVs[Vertex].Y) } };
			}
			FPolygon Polygon(Entry.Corners, 3);
			FPolygon Next;
			for (const FLimit& Limit : Limits)
			{
				Clip(Polygon, [&Limit](const FCorner& InCorner) { return InCorner[Limit.Axis] - Limit.Low; }, Next);
				Clip(Next, [&Limit](const FCorner& InCorner) { return Limit.High - InCorner[Limit.Axis]; }, Polygon);
				if (Polygon.IsEmpty())
				{
					break;
				}
			}
			if (Polygon.IsEmpty())
			{
				continue;
			}
			for (int32 Edge = 0; Edge < 3; ++Edge)
			{
				Entry.bEdgeValid[Edge] = EdgeInterval(Entry.Corners[Edge], Entry.Corners[(Edge + 1) % 3], Limits, Entry.EdgeIntervals[Edge]);
			}
			const FFace Face{ SurfaceIndex, Triangle };
			if (bInExactOcclusion)
			{
				ForEachCell(Polygon, 32, [&Grid, &Face](const FIntPoint& InCell) { Grid.FindOrAdd(InCell).Add(Face); });
			}
			Entry.Polygon = MoveTemp(Polygon);
			Clipped.Add(Face, MoveTemp(Entry));
			ClippedOrder.Add(Face);
		}
	}

	// Seam neighbours (Skin scope only): (surface, triangle) -> faces across the seam.
	TMap<FFace, TArray<FNeighbour, TInlineAllocator<2>>> SeamNeighbours;
	if (bSkinScope)
	{
		for (const FCharacterTattooBuilderSeam& Seam : InSnapshot.Seams)
		{
			for (const FCharacterTattooBuilderSeam::FEdge& Edge : Seam.Edges)
			{
				int32 EdgeA;
				int32 EdgeB;
				bool bForwardA;
				bool bForwardB;
				EdgeOf(Edge.A0, Edge.A1, EdgeA, bForwardA);
				EdgeOf(Edge.B0, Edge.B1, EdgeB, bForwardB);
				const FFace FaceA{ Seam.SurfaceA, Edge.TriangleA };
				const FFace FaceB{ Seam.SurfaceB, Edge.TriangleB };
				SeamNeighbours.FindOrAdd(FaceA).Add({ EdgeA, FaceB, EdgeB, bForwardA != bForwardB });
				SeamNeighbours.FindOrAdd(FaceB).Add({ EdgeB, FaceA, EdgeA, bForwardA != bForwardB });
			}
		}
	}

	// 4: connected flood from the anchor over edges whose surviving intervals overlap.
	auto Overlaps = [&Clipped](const FFace& InFace, int32 InEdge, const FFace& InOther, int32 InOtherEdge, bool bInFlipped)
	{
		const FClipped* Self = Clipped.Find(InFace);
		const FClipped* Other = Clipped.Find(InOther);
		if (!Self || !Other || !Self->bEdgeValid[InEdge] || !Other->bEdgeValid[InOtherEdge])
		{
			return false;
		}
		const FVector2d A = Self->EdgeIntervals[InEdge];
		const FVector2d B = bInFlipped ? FVector2d(1.0 - Other->EdgeIntervals[InOtherEdge].Y, 1.0 - Other->EdgeIntervals[InOtherEdge].X) : Other->EdgeIntervals[InOtherEdge];
		return FMath::Min(A.Y, B.Y) - FMath::Max(A.X, B.X) > 1e-10;
	};

	TSet<FFace> Connected;
	TArray<FFace> Stack;
	Stack.Add(FFace{ AnchorSurface, Stamp.Anchor.Triangle });
	int32 Steps = 0;
	while (!Stack.IsEmpty())
	{
		if (Steps++ % 16 == 0 && InCancel())
		{
			OutError = Cancelled();
			return false;
		}
		const FFace Face = Stack.Pop(EAllowShrinking::No);
		if (Connected.Contains(Face) || !Clipped.Contains(Face))
		{
			continue;
		}
		const UCharacterTattooBuilderSurfaceData& Data = *InSnapshot.Surfaces[Face.Surface]->Data;
		if (Data.TriangleFlags[Face.Triangle] & static_cast<uint8>(ECharacterTattooBuilderTriangleFlags::Ambiguous))
		{
			OutError = LOCTEXT("Ambiguous", "Stamp touches an ambiguous non-manifold surface edge");
			return false;
		}
		Connected.Add(Face);
		for (int32 Edge = 0; Edge < 3; ++Edge)
		{
			const int32 Other = Data.Adjacency[Face.Triangle * 3 + Edge];
			if (Other == INDEX_NONE || Other < 0 || Other >= Data.GetNumTriangles())
			{
				continue;
			}
			const uint8 Packed = Data.AdjacencyCorners[Face.Triangle * 3 + Edge];
			const uint8 OtherC = Packed & 3;
			const uint8 OtherC1 = (Packed >> 2) & 3;
			int32 OtherEdge;
			bool bForward;
			EdgeOf(OtherC, OtherC1, OtherEdge, bForward);
			const FFace OtherFace{ Face.Surface, Other };
			if (Overlaps(Face, Edge, OtherFace, OtherEdge, !bForward))
			{
				Stack.Add(OtherFace);
			}
		}
		if (const TArray<FNeighbour, TInlineAllocator<2>>* Neighbours = SeamNeighbours.Find(Face))
		{
			for (const FNeighbour& Neighbour : *Neighbours)
			{
				if (Overlaps(Face, Neighbour.Edge, Neighbour.Face, Neighbour.OtherEdge, Neighbour.bFlipped))
				{
					Stack.Add(Neighbour.Face);
				}
			}
		}
	}

	TArray<FFace> ConnectedSorted = Connected.Array();
	ConnectedSorted.Sort();
	for (const FFace& Face : ConnectedSorted)
	{
		OutPatch.ConnectedTriangles[Face.Surface].Add(Face.Triangle);
	}
	int32 NumOccluderTriangles = 0;
	if (!bInExactOcclusion)
	{
		for (const FFace& Face : ClippedOrder)
		{
			NumOccluderTriangles += FMath::Max(0, Clipped[Face].Polygon.Num() - 2);
		}
	}
	if (!bInBuildPatches && ConnectedSorted.Num() + NumOccluderTriangles > InMaxTriangles)
	{
		OutError = OverBudget();
		return false;
	}
	if (!bInExactOcclusion)
	{
		// GPU depth input must match the facing- and volume-clipped coverage used by projection.
		TSharedPtr<FCharacterTattooBuilderStampOccluders> Occluders = MakeShared<FCharacterTattooBuilderStampOccluders>();
		auto PositionAt = [&Center, &Right, &Up, &Normal, Width, Height, Depth](const FCorner& InCorner)
		{
			return Center + Right * ((InCorner[0] - 0.5) * Width) + Up * ((0.5 - InCorner[1]) * Height) + Normal * (InCorner[2] * Depth);
		};
		for (const FFace& Face : ClippedOrder)
		{
			const FPolygon& Polygon = Clipped[Face].Polygon;
			for (int32 Index = 1; Index + 1 < Polygon.Num(); ++Index)
			{
				Occluders->Positions.Add(FVector3f(PositionAt(Polygon[0])));
				Occluders->Positions.Add(FVector3f(PositionAt(Polygon[Index])));
				Occluders->Positions.Add(FVector3f(PositionAt(Polygon[Index + 1])));
			}
		}
		OutPatch.Occluders = MoveTemp(Occluders);
	}

	// 5-6: subtract nearer occluders, reject UV0 overlaps, fan into triangles.
	TArray<TArray<FVector4f>> ProjectorCorners;
	TArray<TArray<FVector2f>> TargetUVs;
	TArray<TArray<int32>> SurfaceTriangles;
	ProjectorCorners.SetNum(InSnapshot.Surfaces.Num());
	TargetUVs.SetNum(InSnapshot.Surfaces.Num());
	SurfaceTriangles.SetNum(InSnapshot.Surfaces.Num());
	TMap<FFace, FOccluderPlanes> OccluderPlanes;
	int32 NumTriangles = 0;
	int32 Checkpoint = 0;
	auto CheckCancel = [&Checkpoint, &InCancel]()
	{
		return Checkpoint++ % 16 == 0 && InCancel();
	};

	for (const FFace& Face : ConnectedSorted)
	{
		if (CheckCancel())
		{
			OutError = Cancelled();
			return false;
		}
		const FClipped& Entry = Clipped[Face];
		TArray<FPolygon> Parts;
		Parts.Add(Entry.Polygon);
		if (bInExactOcclusion)
		{
			TSet<FFace> OccluderSet;
			ForEachCell(Entry.Polygon, 32, [&Grid, &OccluderSet](const FIntPoint& InCell)
			{
				if (const TArray<FFace>* Faces = Grid.Find(InCell))
				{
					OccluderSet.Append(*Faces);
				}
			});
			OccluderSet.Remove(Face);
			TArray<FFace> Occluders = OccluderSet.Array();
			Occluders.Sort();
			TArray<FPolygon> NextParts;
			for (const FFace& Other : Occluders)
			{
				if (CheckCancel())
				{
					OutError = Cancelled();
					return false;
				}
				const FOccluderPlanes* Planes = OccluderPlanes.Find(Other);
				if (!Planes)
				{
					Planes = &OccluderPlanes.Add(Other, MakeOccluderPlanes(Clipped[Other].Polygon, 1e-7));
				}
				if (!Planes->bValid)
				{
					OutError = LOCTEXT("DegenerateProjection", "Degenerate stamp projection");
					return false;
				}
				NextParts.Reset();
				for (const FPolygon& Part : Parts)
				{
					SubtractOccluder(Part, *Planes, NextParts);
				}
				Swap(Parts, NextParts);
				if (Parts.Num() + NumTriangles > InMaxTriangles)
				{
					OutError = OverBudget();
					return false;
				}
				if (Parts.IsEmpty())
				{
					break;
				}
			}
		}

		const FCharacterTattooBuilderSkinSurface& Surface = *InSnapshot.Surfaces[Face.Surface];
		const TArray<int32>& Indices = Surface.Data->Indices;
		const TArray<FVector2f>& UVs = Surface.Data->UV0s;
		auto TriangleUV = [&Indices, &UVs](int32 InTriangle, FVector2d (&OutUV)[3])
		{
			for (int32 Corner = 0; Corner < 3; ++Corner)
			{
				OutUV[Corner] = FVector2d(UVs[Indices[InTriangle * 3 + Corner]]);
			}
		};
		FVector2d FaceUV[3];
		TriangleUV(Face.Triangle, FaceUV);
		auto PositionAt = [&Surface, &Indices](const FVector2d& InUV, int32 InTriangle, const FVector2d (&InTriangleUV)[3])
		{
			using UE::Geometry::Orient;
			const double Det = Orient(InTriangleUV[0], InTriangleUV[1], InTriangleUV[2]);
			const double W0 = Orient(InUV, InTriangleUV[1], InTriangleUV[2]) / Det;
			const double W1 = Orient(InTriangleUV[0], InUV, InTriangleUV[2]) / Det;
			const double W2 = 1.0 - (W0 + W1);
			return Surface.Positions[Indices[InTriangle * 3]] * W0 + Surface.Positions[Indices[InTriangle * 3 + 1]] * W1 + Surface.Positions[Indices[InTriangle * 3 + 2]] * W2;
		};

		for (const FPolygon& Part : Parts)
		{
			if (bInExactOcclusion)
			{
				// Only exact CPU projection can test overlap on the visible region; GPU depth testing removes hidden regions later.
				using UE::CharacterEditTools::Tattoo::Geometry::PolygonArea;
				if (PolygonArea(FaceUV) < 1e-14)
				{
					OutError = LOCTEXT("DegenerateUV", "Stamp touches degenerate rendered skin UV0");
					return false;
				}
				TArray<FVector2d, TInlineAllocator<12>> Target;
				FVector2d Low(TNumericLimits<double>::Max());
				FVector2d High(TNumericLimits<double>::Lowest());
				for (const FCorner& Corner : Part)
				{
					const FVector2d UV(Corner[4], Corner[5]);
					Target.Add(UV);
					Low = FVector2d::Min(Low, UV);
					High = FVector2d::Max(High, UV);
				}
				if (PolygonArea(Target) < 1e-14)
				{
					continue;
				}
				TArray<int32> UVCandidates;
				Surface.UVIndex.Query(Low - FVector2d(1e-9), High + FVector2d(1e-9), UVCandidates);
				TArray<FVector2d> Overlap;
				for (const int32 Other : UVCandidates)
				{
					if (Other == Face.Triangle)
					{
						continue;
					}
					if (CheckCancel())
					{
						OutError = Cancelled();
						return false;
					}
					FVector2d OtherUV[3];
					TriangleUV(Other, OtherUV);
					if (FMath::Abs(UE::Geometry::Orient(OtherUV[0], OtherUV[1], OtherUV[2])) < 1e-14)
					{
						continue;
					}
					UE::CharacterEditTools::Tattoo::Geometry::ClipConvex(Target, OtherUV, Overlap);
					if (PolygonArea(Overlap) > 1e-12)
					{
						for (const FVector2d& Point : Overlap)
						{
							if (FVector3d::Distance(PositionAt(Point, Face.Triangle, FaceUV), PositionAt(Point, Other, OtherUV)) > 0.002)
							{
								OutError = LOCTEXT("UVOverlap", "Stamp touches an ambiguous body UV0 overlap");
								return false;
							}
						}
					}
				}
			}
			if (!bInBuildPatches)
			{
				continue;
			}
			for (int32 Index = 1; Index + 1 < Part.Num(); ++Index)
			{
				const FCorner Triangle[3] = { Part[0], Part[Index], Part[Index + 1] };
				if (Area(Triangle) > 1e-14 && UVArea(Triangle) > 1e-14)
				{
					for (const FCorner& Corner : Triangle)
					{
						ProjectorCorners[Face.Surface].Add(FVector4f(float(Corner[0]), float(Corner[1]), float(Corner[2]), float(Corner[3])));
						TargetUVs[Face.Surface].Add(FVector2f(float(Corner[4]), float(Corner[5])));
					}
					// The surface-data triangle this patch triangle was cut from (ghost and footprint mapping onto posed positions).
					SurfaceTriangles[Face.Surface].Add(Face.Triangle);
					if (++NumTriangles > InMaxTriangles)
					{
						OutError = OverBudget();
						return false;
					}
				}
			}
		}
	}

	if (InCancel())
	{
		OutError = Cancelled();
		return false;
	}
	OutPatch.NumTriangles = (bInBuildPatches ? NumTriangles : ConnectedSorted.Num()) + NumOccluderTriangles;
	if (OutPatch.NumTriangles > InMaxTriangles)
	{
		OutError = OverBudget();
		return false;
	}
	if (bInBuildPatches)
	{
		for (int32 SurfaceIndex = 0; SurfaceIndex < InSnapshot.Surfaces.Num(); ++SurfaceIndex)
		{
			if (TargetUVs[SurfaceIndex].IsEmpty())
			{
				continue;
			}
			TSharedPtr<FCharacterTattooBuilderStampPatch> Patch = MakeShared<FCharacterTattooBuilderStampPatch>();
			Patch->ProjectorCorners = MoveTemp(ProjectorCorners[SurfaceIndex]);
			Patch->TargetUVs = MoveTemp(TargetUVs[SurfaceIndex]);
			Patch->SurfaceTriangles = MoveTemp(SurfaceTriangles[SurfaceIndex]);
			Patch->Key = MakeKey(Stamp, InSnapshot.Revision) + TEXT("@") + InSnapshot.Surfaces[SurfaceIndex]->Surface.ToString();
			OutPatch.PerSurface[SurfaceIndex] = MoveTemp(Patch);
		}
	}
	return true;
}

FString FCharacterTattooBuilderStampProjection::MakeKey(const FCharacterTattooBuilderStamp& InStamp, const FString& InSnapshotRevision)
{
	using namespace UE::CharacterEditTools::Tattoo::Projection::Private;

	// stamp_cache.geometry_key: geometry fields only (no opacity, visibility, artwork or name).
	const FCharacterTattooBuilderSurfaceAnchor& Anchor = InStamp.Anchor;
	TStringBuilder<1024> Text;
	Text << TEXT("stamp-1|") << FormatDouble(InStamp.SizeCm.X) << TEXT(",") << FormatDouble(InStamp.SizeCm.Y)
		<< TEXT("|r") << FormatDouble(InStamp.RotationDegrees) << TEXT("|d") << FormatDouble(InStamp.DepthCm) << TEXT("|f") << FormatDouble(InStamp.MinFacing)
		<< TEXT("|") << (InStamp.Scope == ECharacterTattooBuilderStampScope::Skin ? TEXT("skin") : TEXT("primary"))
		<< TEXT("|") << Anchor.Surface.ToString() << TEXT("|") << Anchor.SurfaceRevision << TEXT("|t") << Anchor.Triangle;
	for (const FVector* Vector : { &Anchor.Barycentric, &Anchor.Right, &Anchor.Up, &Anchor.Normal })
	{
		Text << TEXT("|") << FormatDouble(Vector->X) << TEXT(",") << FormatDouble(Vector->Y) << TEXT(",") << FormatDouble(Vector->Z);
	}
	Text << TEXT("|") << InSnapshotRevision;

	FSHAHash Hash;
	const FTCHARToUTF8 Utf8(Text.ToString(), Text.Len());
	FSHA1::HashBuffer(Utf8.Get(), Utf8.Length(), Hash.Hash);
	return Hash.ToString().ToLower();
}

FCharacterTattooBuilderProjectionCache::FCharacterTattooBuilderProjectionCache(int32 InMaxEntries, int32 InMaxTriangles)
	: MaxEntries(FMath::Max(0, InMaxEntries))
	, MaxTriangles(FMath::Max(0, InMaxTriangles))
{
}

TSharedPtr<const FCharacterTattooBuilderProjectedPatch> FCharacterTattooBuilderProjectionCache::Find(const FString& InKey)
{
	FScopeLock Lock(&Mutex);
	if (const TSharedPtr<const FCharacterTattooBuilderProjectedPatch>* Found = Entries.Find(InKey))
	{
		++Stats.Hits;
		Order.Remove(InKey);
		Order.Add(InKey);
		return *Found;
	}
	++Stats.Misses;
	return nullptr;
}

void FCharacterTattooBuilderProjectionCache::Add(const FString& InKey, TSharedPtr<const FCharacterTattooBuilderProjectedPatch> InPatch)
{
	if (!InPatch)
	{
		return;
	}
	FScopeLock Lock(&Mutex);
	if (const TSharedPtr<const FCharacterTattooBuilderProjectedPatch>* Existing = Entries.Find(InKey))
	{
		NumTriangles -= (*Existing)->NumTriangles;
		Entries.Remove(InKey);
		Order.Remove(InKey);
	}
	// stamp_cache: patches over the whole triangle budget never enter.
	if (InPatch->NumTriangles > MaxTriangles || MaxEntries == 0)
	{
		return;
	}
	Entries.Add(InKey, InPatch);
	Order.Add(InKey);
	NumTriangles += InPatch->NumTriangles;
	while (!Order.IsEmpty() && (Entries.Num() > MaxEntries || NumTriangles > MaxTriangles))
	{
		const FString Oldest = Order[0];
		Order.RemoveAt(0);
		if (const TSharedPtr<const FCharacterTattooBuilderProjectedPatch>* Evicted = Entries.Find(Oldest))
		{
			NumTriangles -= (*Evicted)->NumTriangles;
			Entries.Remove(Oldest);
			++Stats.Evictions;
		}
	}
}

void FCharacterTattooBuilderProjectionCache::Reset()
{
	FScopeLock Lock(&Mutex);
	Order.Reset();
	Entries.Reset();
	NumTriangles = 0;
}

FCharacterTattooBuilderProjectionCache::FStats FCharacterTattooBuilderProjectionCache::GetStats() const
{
	FScopeLock Lock(&Mutex);
	return Stats;
}

#undef LOCTEXT_NAMESPACE

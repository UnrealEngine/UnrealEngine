// Copyright Epic Games, Inc. All Rights Reserved.

#include "Chaos/Deformable/DeformableDebugDraw.h"

namespace DeformableDebugDrawFilter
{
	bool ShouldDrawCrossAssetBinding(
		const FDeformableDebugDrawFilter& SourceFilter,
		const FDeformableDebugDrawFilter& TargetFilter,
		TConstArrayView<int32> SourceLocalIndices,
		TConstArrayView<int32> TargetLocalIndices)
	{
		const bool bSrcHas = HasFilter(SourceFilter);
		const bool bTgtHas = HasFilter(TargetFilter);
		if (!bSrcHas && !bTgtHas)
		{
			return true;
		}
		if (bSrcHas)
		{
			for (int32 Idx : SourceLocalIndices)
			{
				if (ShouldDrawParticle(SourceFilter, Idx))
				{
					return true;
				}
			}
		}
		if (bTgtHas)
		{
			for (int32 Idx : TargetLocalIndices)
			{
				if (ShouldDrawParticle(TargetFilter, Idx))
				{
					return true;
				}
			}
		}
		return false;
	}
}

#if CHAOS_DEBUG_DRAW

void FDeformableDebugDrawMesh::Reserve(int32 NumTriangles)
{
	Positions.Reserve(NumTriangles * 3);
	Normals.Reserve(NumTriangles * 3);
	Triangles.Reserve(NumTriangles);
	VertexColors.Reserve(NumTriangles * 3);
}

void FDeformableDebugDrawMesh::AddTriangle(const FVector& P0, const FVector& P1, const FVector& P2,
	const FVector& Normal, FColor C0, FColor C1, FColor C2)
{
	const int32 Base = Positions.Num();
	Positions.Emplace(P0);
	Positions.Emplace(P1);
	Positions.Emplace(P2);
	Normals.Emplace(Normal);
	Normals.Emplace(Normal);
	Normals.Emplace(Normal);
	VertexColors.Emplace(C0);
	VertexColors.Emplace(C1);
	VertexColors.Emplace(C2);
	Triangles.Emplace(Base, Base + 1, Base + 2);
}

int32 FDeformableDebugDrawMesh::GetMaxVertexIndex() const { return Positions.Num(); }
bool FDeformableDebugDrawMesh::IsValidVertex(int32 VertexIndex) const { return VertexIndex >= 0 && VertexIndex < Positions.Num(); }
FVector FDeformableDebugDrawMesh::GetVertexPosition(int32 VertexIndex) const { return Positions[VertexIndex]; }
FVector FDeformableDebugDrawMesh::GetVertexNormal(int32 VertexIndex) const { return Normals[VertexIndex]; }
int32 FDeformableDebugDrawMesh::GetMaxTriangleIndex() const { return Triangles.Num(); }
bool FDeformableDebugDrawMesh::IsValidTriangle(int32 TriangleIndex) const { return TriangleIndex >= 0 && TriangleIndex < Triangles.Num(); }
FIntVector3 FDeformableDebugDrawMesh::GetTriangle(int32 TriangleIndex) const { return Triangles[TriangleIndex]; }
bool FDeformableDebugDrawMesh::HasVertexColor() const { return true; }

FColor FDeformableDebugDrawMesh::GetVertexColorImpl(int32 VertexIndex) const { return VertexColors[VertexIndex]; }

namespace DeformableDebugDraw
{
	void DrawWireTriangle(const Chaos::IDebugDrawInterface& Draw, const FVector& P0, const FVector& P1, const FVector& P2)
	{
		Draw.DrawLine(P0, P1);
		Draw.DrawLine(P1, P2);
		Draw.DrawLine(P2, P0);
	}

	void DrawWireSphere(const Chaos::IDebugDrawInterface& Draw, const FVector& Center, double Radius, int32 NumSegments)
	{
		auto DrawCircle = [&Draw, &Center, Radius, NumSegments](const FVector& Axis0, const FVector& Axis1)
		{
			const double AngleStep = 2.0 * UE_PI / NumSegments;
			FVector PrevPoint = Center + Axis0 * Radius;
			for (int32 SegmentIndex = 1; SegmentIndex <= NumSegments; ++SegmentIndex)
			{
				const double Angle = SegmentIndex * AngleStep;
				const FVector CurrentPoint = Center + (Axis0 * FMath::Cos(Angle) + Axis1 * FMath::Sin(Angle)) * Radius;
				Draw.DrawLine(PrevPoint, CurrentPoint);
				PrevPoint = CurrentPoint;
			}
		};
		DrawCircle(FVector::XAxisVector, FVector::YAxisVector);
		DrawCircle(FVector::YAxisVector, FVector::ZAxisVector);
		DrawCircle(FVector::ZAxisVector, FVector::XAxisVector);
	}

	void DrawWireTaperedCylinder(const Chaos::IDebugDrawInterface& Draw, const FVector& Pos0, const FVector& Pos1, double Radius0, double Radius1, int32 NumSides)
	{
		const FVector Axis = (Pos1 - Pos0).GetSafeNormal();
		FVector Perp0, Perp1;
		Axis.FindBestAxisVectors(Perp0, Perp1);

		const double AngleStep = 2.0 * UE_PI / NumSides;
		for (int32 SideIndex = 0; SideIndex < NumSides; ++SideIndex)
		{
			const double Angle0 = SideIndex * AngleStep;
			const double Angle1 = (SideIndex + 1) * AngleStep;
			const FVector Dir0 = Perp0 * FMath::Cos(Angle0) + Perp1 * FMath::Sin(Angle0);
			const FVector Dir1 = Perp0 * FMath::Cos(Angle1) + Perp1 * FMath::Sin(Angle1);

			// End cap circles
			Draw.DrawLine(Pos0 + Dir0 * Radius0, Pos0 + Dir1 * Radius0);
			Draw.DrawLine(Pos1 + Dir0 * Radius1, Pos1 + Dir1 * Radius1);
			// Connecting lines
			Draw.DrawLine(Pos0 + Dir0 * Radius0, Pos1 + Dir0 * Radius1);
		}
	}

	void DrawWireArc(const Chaos::IDebugDrawInterface& Draw, const FVector& Center, const FVector& Axis0, const FVector& Axis1, double MinAngleDeg, double MaxAngleDeg, double Radius, int32 NumSegments)
	{
		const double AngleStep = FMath::DegreesToRadians((MaxAngleDeg - MinAngleDeg) / NumSegments);
		double CurrentAngle = FMath::DegreesToRadians(MinAngleDeg);
		FVector PrevPoint = Center + (Axis0 * FMath::Cos(CurrentAngle) + Axis1 * FMath::Sin(CurrentAngle)) * Radius;
		for (int32 SegmentIndex = 0; SegmentIndex < NumSegments; ++SegmentIndex)
		{
			CurrentAngle += AngleStep;
			const FVector CurrentPoint = Center + (Axis0 * FMath::Cos(CurrentAngle) + Axis1 * FMath::Sin(CurrentAngle)) * Radius;
			Draw.DrawLine(PrevPoint, CurrentPoint);
			PrevPoint = CurrentPoint;
		}
	}
}

#endif // CHAOS_DEBUG_DRAW

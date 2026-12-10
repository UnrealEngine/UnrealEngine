// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Core/CharacterTattooBuilderTriangleTree.h"

#include "Algo/Sort.h"
#include "MeshAdapter.h"
#include "Spatial/MeshAABBTree3.h"

namespace UE::CharacterEditTools::Tattoo::TriangleTree::Private
{
	/** Inclusive overlap of [InMin, InMax] and [InLow, InHigh] on all axes. */
	bool Overlaps(const FVector3d& InMin, const FVector3d& InMax, const FVector3d& InLow, const FVector3d& InHigh)
	{
		return InMin.X <= InHigh.X && InMax.X >= InLow.X && InMin.Y <= InHigh.Y && InMax.Y >= InLow.Y && InMin.Z <= InHigh.Z && InMax.Z >= InLow.Z;
	}

	/** Slab test of the ray (t >= 0) against an inclusive box. */
	bool RayHitsBox(const FVector3d& InOrigin, const FVector3d& InDirection, const FVector3d& InMin, const FVector3d& InMax)
	{
		double Near = 0.0;
		double Far = TNumericLimits<double>::Max();
		for (int32 Axis = 0; Axis < 3; ++Axis)
		{
			if (InDirection[Axis] == 0.0)
			{
				if (InOrigin[Axis] < InMin[Axis] || InOrigin[Axis] > InMax[Axis])
				{
					return false;
				}
			}
			else
			{
				const double A = (InMin[Axis] - InOrigin[Axis]) / InDirection[Axis];
				const double B = (InMax[Axis] - InOrigin[Axis]) / InDirection[Axis];
				Near = FMath::Max(Near, FMath::Min(A, B));
				Far = FMath::Min(Far, FMath::Max(A, B));
				if (Near > Far)
				{
					return false;
				}
			}
		}
		return true;
	}
}

struct FCharacterTattooBuilderTriangleTree::FImpl
{
	using FMeshAdapter = UE::Geometry::TIndexMeshArrayAdapter<int32, double, FVector3d>;
	using FTree = UE::Geometry::TMeshAABBTree3<FMeshAdapter>;

	TArray<FVector3d> Vertices;
	TArray<int32> Indices;
	/** Per triangle, its bounds grown by the build's expansion: the exact test of the candidates. */
	TArray<FVector3d> TriangleMins;
	TArray<FVector3d> TriangleMaxs;
	/**
	 * Growth of the tree's node boxes: the expansion plus the rounding of their centre/extent storage, so pruning by node box never
	 * drops a triangle the exact test accepts.
	 */
	double NodePadding = 0.0;
	/** Points at Vertices/Indices; FImpl lives on the heap and never moves. */
	FMeshAdapter Mesh;
	FTree Tree;

	/** Candidates of the traversal: NextBoxF prunes by padded node box, InAccept is the exact per-triangle test. */
	template<typename BoxTestType, typename TriangleTestType>
	void Traverse(BoxTestType&& InBoxTest, TriangleTestType&& InAccept, TArray<int32>& OutTriangles) const
	{
		const FVector3d Padding(NodePadding);
		FTree::FTreeTraversal Traversal;
		Traversal.NextBoxF = [&InBoxTest, &Padding](const UE::Geometry::FAxisAlignedBox3d& InBox, int32)
		{
			return InBoxTest(InBox.Min - Padding, InBox.Max + Padding);
		};
		Traversal.NextTriangleF = [this, &InAccept, &OutTriangles](int32 InTriangle)
		{
			if (InAccept(TriangleMins[InTriangle], TriangleMaxs[InTriangle]))
			{
				OutTriangles.Add(InTriangle);
			}
		};
		Tree.DoTraversal(Traversal);
		Algo::Sort(OutTriangles);
	}
};

void FCharacterTattooBuilderTriangleTree::Build(TConstArrayView<FVector3d> InVertices, TConstArrayView<int32> InIndices, double InExpand)
{
	BuildFromVertices(TArray<FVector3d>(InVertices), InIndices, InExpand);
}

void FCharacterTattooBuilderTriangleTree::Build(TConstArrayView<FVector3f> InVertices, TConstArrayView<int32> InIndices, double InExpand)
{
	TArray<FVector3d> Vertices;
	Vertices.Reserve(InVertices.Num());
	for (const FVector3f& Vertex : InVertices)
	{
		Vertices.Add(FVector3d(Vertex));
	}
	BuildFromVertices(MoveTemp(Vertices), InIndices, InExpand);
}

void FCharacterTattooBuilderTriangleTree::Build(TConstArrayView<FVector2d> InVertices, TConstArrayView<int32> InIndices, double InExpand)
{
	TArray<FVector3d> Vertices;
	Vertices.Reserve(InVertices.Num());
	for (const FVector2d& Vertex : InVertices)
	{
		Vertices.Add(FVector3d(Vertex.X, Vertex.Y, 0.0));
	}
	BuildFromVertices(MoveTemp(Vertices), InIndices, InExpand);
}

void FCharacterTattooBuilderTriangleTree::Build(TConstArrayView<FVector2f> InVertices, TConstArrayView<int32> InIndices, double InExpand)
{
	TArray<FVector3d> Vertices;
	Vertices.Reserve(InVertices.Num());
	for (const FVector2f& Vertex : InVertices)
	{
		Vertices.Add(FVector3d(Vertex.X, Vertex.Y, 0.0));
	}
	BuildFromVertices(MoveTemp(Vertices), InIndices, InExpand);
}

void FCharacterTattooBuilderTriangleTree::BuildFromVertices(TArray<FVector3d>&& InVertices, TConstArrayView<int32> InIndices, double InExpand)
{
	Impl.Reset();

	TSharedRef<FImpl> NewImpl = MakeShared<FImpl>();
	NewImpl->Vertices = MoveTemp(InVertices);
	if (InIndices.IsEmpty())
	{
		const int32 NumCorners = NewImpl->Vertices.Num() / 3 * 3;
		NewImpl->Indices.Reserve(NumCorners);
		for (int32 Corner = 0; Corner < NumCorners; ++Corner)
		{
			NewImpl->Indices.Add(Corner);
		}
	}
	else
	{
		NewImpl->Indices = TArray<int32>(InIndices.Left(InIndices.Num() / 3 * 3));
	}

	// Out-of-range corners point at an extra vertex at the origin.
	const int32 NumSourceVertices = NewImpl->Vertices.Num();
	int32 OriginVertex = INDEX_NONE;
	for (int32& Index : NewImpl->Indices)
	{
		if (Index < 0 || Index >= NumSourceVertices)
		{
			if (OriginVertex == INDEX_NONE)
			{
				OriginVertex = NewImpl->Vertices.Add(FVector3d::ZeroVector);
			}
			Index = OriginVertex;
		}
	}

	const int32 NumTriangles = NewImpl->Indices.Num() / 3;
	if (NumTriangles == 0)
	{
		return;
	}

	const FVector3d Expand(InExpand);
	NewImpl->TriangleMins.SetNumUninitialized(NumTriangles);
	NewImpl->TriangleMaxs.SetNumUninitialized(NumTriangles);
	double MaxAbsCoordinate = 0.0;
	bool bAnyFinite = false;
	for (int32 Triangle = 0; Triangle < NumTriangles; ++Triangle)
	{
		const FVector3d& A = NewImpl->Vertices[NewImpl->Indices[Triangle * 3]];
		const FVector3d& B = NewImpl->Vertices[NewImpl->Indices[Triangle * 3 + 1]];
		const FVector3d& C = NewImpl->Vertices[NewImpl->Indices[Triangle * 3 + 2]];
		NewImpl->TriangleMins[Triangle] = A.ComponentMin(B).ComponentMin(C) - Expand;
		NewImpl->TriangleMaxs[Triangle] = A.ComponentMax(B).ComponentMax(C) + Expand;
		// TMeshAABBTree3 leaves out triangles with a non-finite centroid.
		if (!A.ContainsNaN() && !B.ContainsNaN() && !C.ContainsNaN())
		{
			bAnyFinite = true;
			MaxAbsCoordinate = FMath::Max(MaxAbsCoordinate, FMath::Max(A.GetAbsMax(), FMath::Max(B.GetAbsMax(), C.GetAbsMax())));
		}
	}
	if (!bAnyFinite)
	{
		return;
	}

	NewImpl->NodePadding = InExpand + 64.0 * DBL_EPSILON * (MaxAbsCoordinate + InExpand);
	NewImpl->Mesh.SetSources(&NewImpl->Vertices, &NewImpl->Indices);
	NewImpl->Tree.SetMesh(&NewImpl->Mesh, /*bAutoBuild*/ true);
	Impl = MoveTemp(NewImpl);
}

void FCharacterTattooBuilderTriangleTree::Reset()
{
	Impl.Reset();
}

bool FCharacterTattooBuilderTriangleTree::IsEmpty() const
{
	return !Impl.IsValid();
}

void FCharacterTattooBuilderTriangleTree::Query(const FVector3d& InLow, const FVector3d& InHigh, TArray<int32>& OutTriangles) const
{
	using namespace UE::CharacterEditTools::Tattoo::TriangleTree::Private;

	OutTriangles.Reset();
	if (!Impl)
	{
		return;
	}
	auto Test = [&InLow, &InHigh](const FVector3d& InMin, const FVector3d& InMax)
	{
		return Overlaps(InMin, InMax, InLow, InHigh);
	};
	Impl->Traverse(Test, Test, OutTriangles);
}

void FCharacterTattooBuilderTriangleTree::Query(const FVector2d& InLow, const FVector2d& InHigh, TArray<int32>& OutTriangles) const
{
	Query(FVector3d(InLow.X, InLow.Y, 0.0), FVector3d(InHigh.X, InHigh.Y, 0.0), OutTriangles);
}

TArray<int32> FCharacterTattooBuilderTriangleTree::Query(const FVector3d& InLow, const FVector3d& InHigh) const
{
	TArray<int32> Result;
	Query(InLow, InHigh, Result);
	return Result;
}

TArray<int32> FCharacterTattooBuilderTriangleTree::Query(const FVector2d& InLow, const FVector2d& InHigh) const
{
	TArray<int32> Result;
	Query(InLow, InHigh, Result);
	return Result;
}

void FCharacterTattooBuilderTriangleTree::QueryRay(const FVector3d& InOrigin, const FVector3d& InDirection, TArray<int32>& OutTriangles) const
{
	using namespace UE::CharacterEditTools::Tattoo::TriangleTree::Private;

	OutTriangles.Reset();
	if (!Impl)
	{
		return;
	}
	auto Test = [&InOrigin, &InDirection](const FVector3d& InMin, const FVector3d& InMax)
	{
		return RayHitsBox(InOrigin, InDirection, InMin, InMax);
	};
	Impl->Traverse(Test, Test, OutTriangles);
}

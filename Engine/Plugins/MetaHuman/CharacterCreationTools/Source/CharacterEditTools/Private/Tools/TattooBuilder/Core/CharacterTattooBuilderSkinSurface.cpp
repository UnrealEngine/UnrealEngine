// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/Core/CharacterTattooBuilderSkinSurface.h"

#include "Algo/Sort.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/IntVector.h"
#include "Misc/SecureHash.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"

#define LOCTEXT_NAMESPACE "CharacterTattooBuilderSkinSurface"

namespace UE::CharacterEditTools::Tattoo::SkinSurface::Private
{
	/** Prototype weld key: round(p * 1e4) per axis (Python round = half to even). */
	FIntVector WeldKey(const FVector3d& InPoint)
	{
		return FIntVector(static_cast<int32>(FMath::RoundHalfToEven(InPoint.X * 1e4)), static_cast<int32>(FMath::RoundHalfToEven(InPoint.Y * 1e4)),
			static_cast<int32>(FMath::RoundHalfToEven(InPoint.Z * 1e4)));
	}

	bool KeyLess(const FIntVector& InA, const FIntVector& InB)
	{
		return InA.X != InB.X ? InA.X < InB.X : (InA.Y != InB.Y ? InA.Y < InB.Y : InA.Z < InB.Z);
	}

	/** Sorted welded endpoint keys of an edge. */
	struct FEdgeKey
	{
		FIntVector A;
		FIntVector B;

		bool operator==(const FEdgeKey& InOther) const
		{
			return A == InOther.A && B == InOther.B;
		}

		bool operator<(const FEdgeKey& InOther) const
		{
			return A != InOther.A ? KeyLess(A, InOther.A) : KeyLess(B, InOther.B);
		}

		friend uint32 GetTypeHash(const FEdgeKey& InKey)
		{
			return HashCombineFast(GetTypeHash(InKey.A), GetTypeHash(InKey.B));
		}
	};

	/** One boundary edge with its corners ordered by welded key (the first corner has the smaller key). */
	struct FBoundaryEntry
	{
		int32 Triangle = INDEX_NONE;
		uint8 Corner0 = 0;
		uint8 Corner1 = 1;
	};

	/** multi_surface._boundaries on the surface's current positions: welded key -> the edge, edges whose key repeats are dropped. */
	TMap<FEdgeKey, FBoundaryEntry> GetBoundaries(const FCharacterTattooBuilderSkinSurface& InSurface)
	{
		TMap<FEdgeKey, FBoundaryEntry> Result;
		TSet<FEdgeKey> Repeated;
		const TArray<int32>& Indices = InSurface.Data->Indices;
		for (const FCharacterTattooBuilderBoundaryEdge& Edge : InSurface.Data->BoundaryEdges)
		{
			if (Edge.Triangle < 0 || Edge.Triangle * 3 + 2 >= Indices.Num() || Edge.Corner0 > 2 || Edge.Corner1 > 2)
			{
				continue;
			}
			const FIntVector K0 = WeldKey(InSurface.Positions[Indices[Edge.Triangle * 3 + Edge.Corner0]]);
			const FIntVector K1 = WeldKey(InSurface.Positions[Indices[Edge.Triangle * 3 + Edge.Corner1]]);
			if (K0 == K1)
			{
				continue;
			}
			const bool bOrdered = KeyLess(K0, K1);
			const FEdgeKey Key{ bOrdered ? K0 : K1, bOrdered ? K1 : K0 };
			if (Repeated.Contains(Key))
			{
				continue;
			}
			if (Result.Contains(Key))
			{
				Result.Remove(Key);
				Repeated.Add(Key);
				continue;
			}
			Result.Add(Key, { Edge.Triangle, bOrdered ? Edge.Corner0 : Edge.Corner1, bOrdered ? Edge.Corner1 : Edge.Corner0 });
		}
		return Result;
	}

	FString HashHex(const FString& InText)
	{
		FSHAHash Hash;
		const FTCHARToUTF8 Utf8(*InText);
		FSHA1::HashBuffer(Utf8.Get(), Utf8.Length(), Hash.Hash);
		return Hash.ToString().ToLower();
	}

	FText DescribeSurface(FName InSurface)
	{
		return FText::FromName(InSurface);
	}
}

TSharedPtr<FCharacterTattooBuilderSkinSurface> FCharacterTattooBuilderSkinSurface::Create(FName InSurface, TNotNull<const UCharacterTattooBuilderSurfaceData*> InData,
	TConstArrayView<FVector3f> InLivePositions, TConstArrayView<FVector3f> InLiveNormals, FText& OutError)
{
	using namespace UE::CharacterEditTools::Tattoo::SkinSurface::Private;

	const int32 NumVertices = InData->Positions.Num();
	const int32 NumTriangles = InData->GetNumTriangles();
	if (!InData->HasGeometry() || InData->Indices.Num() % 3 != 0)
	{
		OutError = FText::Format(LOCTEXT("NoGeometry", "The surface data of {0} has no skin geometry."), DescribeSurface(InSurface));
		return nullptr;
	}
	if (InData->Normals.Num() != NumVertices || InData->UV0s.Num() != NumVertices || InData->Adjacency.Num() != NumTriangles * 3
		|| InData->AdjacencyCorners.Num() != NumTriangles * 3 || InData->TriangleFlags.Num() != NumTriangles)
	{
		OutError = FText::Format(LOCTEXT("IncompleteGeometry", "The skin geometry of {0} is incomplete (vertex or triangle arrays differ in size); rebuild its surface data."),
			DescribeSurface(InSurface));
		return nullptr;
	}
	for (const int32 Index : InData->Indices)
	{
		if (Index < 0 || Index >= NumVertices)
		{
			OutError = FText::Format(LOCTEXT("BadIndex", "The skin geometry of {0} has a vertex index out of range; rebuild its surface data."), DescribeSurface(InSurface));
			return nullptr;
		}
	}
	const bool bLive = !InLivePositions.IsEmpty();
	if (bLive && (InLivePositions.Num() != NumVertices || InLiveNormals.Num() != NumVertices))
	{
		OutError = FText::Format(LOCTEXT("LiveMismatch", "The live geometry of {0} has {1} vertices; its surface data has {2}."), DescribeSurface(InSurface),
			FText::AsNumber(InLivePositions.Num()), FText::AsNumber(NumVertices));
		return nullptr;
	}

	TSharedPtr<FCharacterTattooBuilderSkinSurface> Surface = MakeShared<FCharacterTattooBuilderSkinSurface>();
	Surface->Surface = InSurface;
	Surface->Data.Reset(InData);
	Surface->bLive = bLive;
	Surface->Positions.SetNumUninitialized(NumVertices);
	Surface->UnitNormals.SetNumUninitialized(NumVertices);
	for (int32 Vertex = 0; Vertex < NumVertices; ++Vertex)
	{
		const FVector3d Position(bLive ? InLivePositions[Vertex] : InData->Positions[Vertex]);
		const FVector3d Normal(bLive ? InLiveNormals[Vertex] : InData->Normals[Vertex]);
		const double Length = Normal.Length();
		if (!Position.ContainsNaN() && !Normal.ContainsNaN() && Length >= 1e-12)
		{
			Surface->Positions[Vertex] = Position;
			Surface->UnitNormals[Vertex] = Normal / Length;
			continue;
		}
		// Prototype Surface: 'Degenerate stamp frame or surface normal'.
		OutError = FText::Format(LOCTEXT("DegenerateNormal", "Vertex {1} of {0} has a degenerate normal or a non-finite position."), DescribeSurface(InSurface), FText::AsNumber(Vertex));
		return nullptr;
	}

	Surface->TriangleIndex.Build(Surface->Positions, InData->Indices);
	Surface->UVIndex.Build(InData->UV0s, InData->Indices);

	if (bLive || InData->GeometryRevision.IsEmpty())
	{
		// Live: the key follows the captured positions (cache entries of the reference geometry never match it).
		TStringBuilder<256> Text;
		Text << InData->TopologyRevision << TEXT("|live|");
		FSHA1 Sha;
		Sha.UpdateWithString(*Text, Text.Len());
		Sha.Update(reinterpret_cast<const uint8*>(Surface->Positions.GetData()), Surface->Positions.Num() * sizeof(FVector3d));
		Sha.Update(reinterpret_cast<const uint8*>(Surface->UnitNormals.GetData()), Surface->UnitNormals.Num() * sizeof(FVector3d));
		Sha.Final();
		FSHAHash Hash;
		Sha.GetHash(Hash.Hash);
		Surface->GeometryKey = Hash.ToString().ToLower();
	}
	else
	{
		Surface->GeometryKey = InData->GeometryRevision;
	}
	OutError = FText::GetEmpty();
	return Surface;
}

FVector3d FCharacterTattooBuilderSkinSurface::PointAt(int32 InTriangle, const FVector3d& InBarycentric) const
{
	if (!Data || InTriangle < 0 || InTriangle >= Data->GetNumTriangles())
	{
		return FVector3d::ZeroVector;
	}
	const TArray<int32>& Indices = Data->Indices;
	FVector3d Result = FVector3d::ZeroVector;
	// Prototype Surface.point: sum over corners, per axis.
	for (int32 Corner = 0; Corner < 3; ++Corner)
	{
		Result += Positions[Indices[InTriangle * 3 + Corner]] * InBarycentric[Corner];
	}
	return Result;
}

TSharedPtr<const FCharacterTattooBuilderSkinSnapshot> FCharacterTattooBuilderSkinSnapshot::Create(TArray<TSharedPtr<const FCharacterTattooBuilderSkinSurface>> InSurfaces,
	double InSeamToleranceCm, TArray<FText>& OutWarnings)
{
	using namespace UE::CharacterEditTools::Tattoo::SkinSurface::Private;

	TSharedPtr<FCharacterTattooBuilderSkinSnapshot> Snapshot = MakeShared<FCharacterTattooBuilderSkinSnapshot>();
	InSurfaces.RemoveAll([](const TSharedPtr<const FCharacterTattooBuilderSkinSurface>& InSurface) { return !InSurface || !InSurface->Data; });
	Snapshot->Surfaces = MoveTemp(InSurfaces);

	// Seam vertices (welded keys) per surface index, for the normal reconciliation below.
	TMap<int32, TSet<FIntVector>> SeamKeysBySurface;
	TSet<FIntVector> SeamKeys;
	// Every pair of surfaces is a seam candidate; a seam exists where their open boundary edges coincide.
	const int32 NumSurfaces = Snapshot->Surfaces.Num();
	TArray<TMap<FEdgeKey, FBoundaryEntry>> Boundaries;
	Boundaries.Reserve(NumSurfaces);
	for (const TSharedPtr<const FCharacterTattooBuilderSkinSurface>& Surface : Snapshot->Surfaces)
	{
		Boundaries.Add(GetBoundaries(*Surface));
	}
	TArray<TPair<int32, int32>> SurfacePairs;
	for (int32 IndexA = 0; IndexA < NumSurfaces && InSeamToleranceCm >= 0.0; ++IndexA)
	{
		for (int32 IndexB = IndexA + 1; IndexB < NumSurfaces; ++IndexB)
		{
			SurfacePairs.Emplace(IndexA, IndexB);
		}
	}
	for (const TPair<int32, int32>& SurfacePair : SurfacePairs)
	{
		const int32 IndexA = SurfacePair.Key;
		const int32 IndexB = SurfacePair.Value;
		const FCharacterTattooBuilderSkinSurface& A = *Snapshot->Surfaces[IndexA];
		const FCharacterTattooBuilderSkinSurface& B = *Snapshot->Surfaces[IndexB];
		const FText NameA = DescribeSurface(A.Surface);
		const FText NameB = DescribeSurface(B.Surface);
		const TMap<FEdgeKey, FBoundaryEntry>& BoundaryA = Boundaries[IndexA];
		const TMap<FEdgeKey, FBoundaryEntry>& BoundaryB = Boundaries[IndexB];
		TArray<FEdgeKey> Matched;
		for (const TPair<FEdgeKey, FBoundaryEntry>& Pair : BoundaryA)
		{
			if (BoundaryB.Contains(Pair.Key))
			{
				Matched.Add(Pair.Key);
			}
		}
		if (Matched.IsEmpty())
		{
			// Not adjacent (multi_surface.matching_boundary_seam: never a nearest-vertex fallback).
			continue;
		}
		Algo::Sort(Matched);

		FCharacterTattooBuilderSeam Seam;
		Seam.SurfaceA = IndexA;
		Seam.SurfaceB = IndexB;
		bool bWithinTolerance = true;
		double WorstDistance = 0.0;
		for (const FEdgeKey& Key : Matched)
		{
			const FBoundaryEntry& EdgeA = BoundaryA[Key];
			const FBoundaryEntry& EdgeB = BoundaryB[Key];
			for (int32 End = 0; End < 2; ++End)
			{
				const FVector3d& PA = A.Positions[A.Data->Indices[EdgeA.Triangle * 3 + (End == 0 ? EdgeA.Corner0 : EdgeA.Corner1)]];
				const FVector3d& PB = B.Positions[B.Data->Indices[EdgeB.Triangle * 3 + (End == 0 ? EdgeB.Corner0 : EdgeB.Corner1)]];
				const double Distance = FVector3d::Distance(PA, PB);
				WorstDistance = FMath::Max(WorstDistance, Distance);
				bWithinTolerance &= Distance <= InSeamToleranceCm;
			}
			Seam.Edges.Add({ EdgeA.Triangle, EdgeA.Corner0, EdgeA.Corner1, EdgeB.Triangle, EdgeB.Corner0, EdgeB.Corner1 });
		}
		if (!bWithinTolerance)
		{
			OutWarnings.Add(FText::Format(LOCTEXT("SeamTolerance", "The skin boundary between {0} and {1} is {2} cm apart (tolerance {3} cm); Skin stamps stay on their surface."),
				NameA, NameB, FText::AsNumber(WorstDistance), FText::AsNumber(InSeamToleranceCm)));
			continue;
		}
		for (const FEdgeKey& Key : Matched)
		{
			SeamKeys.Add(Key.A);
			SeamKeys.Add(Key.B);
			for (const int32 Surface : { IndexA, IndexB })
			{
				SeamKeysBySurface.FindOrAdd(Surface).Add(Key.A);
				SeamKeysBySurface.FindOrAdd(Surface).Add(Key.B);
			}
		}
		Snapshot->Seams.Add(MoveTemp(Seam));
	}

	// multi_surface lines 147-163: reconcile ONLY the projection normals at seam vertices (mean of per-surface unit means), in a copy.
	if (!SeamKeys.IsEmpty())
	{
		struct FVertexRef
		{
			int32 Surface;
			int32 Vertex;
			int32 Corners;
		};
		TMap<FIntVector, TArray<FVertexRef>> Joined;
		for (const TPair<int32, TSet<FIntVector>>& Pair : SeamKeysBySurface)
		{
			const FCharacterTattooBuilderSkinSurface& Surface = *Snapshot->Surfaces[Pair.Key];
			// The prototype averages per triangle corner: weight each compacted vertex by the corners that use it.
			TArray<int32> CornerCounts;
			CornerCounts.Init(0, Surface.Positions.Num());
			for (const int32 Index : Surface.Data->Indices)
			{
				++CornerCounts[Index];
			}
			for (int32 Vertex = 0; Vertex < Surface.Positions.Num(); ++Vertex)
			{
				const FIntVector Key = WeldKey(Surface.Positions[Vertex]);
				if (CornerCounts[Vertex] > 0 && Pair.Value.Contains(Key))
				{
					Joined.FindOrAdd(Key).Add({ Pair.Key, Vertex, CornerCounts[Vertex] });
				}
			}
		}

		TMap<int32, TSharedPtr<FCharacterTattooBuilderSkinSurface>> Copies;
		for (const TPair<FIntVector, TArray<FVertexRef>>& Pair : Joined)
		{
			TMap<int32, FVector3d> Sums;
			for (const FVertexRef& Ref : Pair.Value)
			{
				Sums.FindOrAdd(Ref.Surface, FVector3d::ZeroVector) += Snapshot->Surfaces[Ref.Surface]->UnitNormals[Ref.Vertex] * Ref.Corners;
			}
			FVector3d Sum = FVector3d::ZeroVector;
			for (const TPair<int32, FVector3d>& Mean : Sums)
			{
				Sum += Mean.Value.GetSafeNormal(1e-24);
			}
			const FVector3d Normal = Sum.GetSafeNormal(1e-24);
			if (Normal.IsZero())
			{
				continue;
			}
			for (const FVertexRef& Ref : Pair.Value)
			{
				TSharedPtr<FCharacterTattooBuilderSkinSurface>& Copy = Copies.FindOrAdd(Ref.Surface);
				if (!Copy)
				{
					Copy = MakeShared<FCharacterTattooBuilderSkinSurface>(*Snapshot->Surfaces[Ref.Surface]);
				}
				Copy->UnitNormals[Ref.Vertex] = Normal;
			}
		}
		// Stamp geometry caches these normals alongside positions, so reconciled seam normals must change the geometry identity.
		for (const TPair<int32, TSharedPtr<FCharacterTattooBuilderSkinSurface>>& Pair : Copies)
		{
			FCharacterTattooBuilderSkinSurface& Copy = *Pair.Value;
			FSHA1 Sha;
			const FTCHARToUTF8 GeometryKey(*Copy.GeometryKey);
			Sha.Update(reinterpret_cast<const uint8*>(GeometryKey.Get()), GeometryKey.Length());
			Sha.Update(reinterpret_cast<const uint8*>(Copy.UnitNormals.GetData()), Copy.UnitNormals.Num() * sizeof(FVector3d));
			Sha.Final();
			FSHAHash Hash;
			Sha.GetHash(Hash.Hash);
			Copy.GeometryKey = Hash.ToString().ToLower();
			Snapshot->Surfaces[Pair.Key] = Pair.Value;
		}
	}

	// Revision: surfaces by name (input order does not matter) + every seam edge (prototype merged.revision).
	TArray<int32> Order;
	for (int32 Index = 0; Index < Snapshot->Surfaces.Num(); ++Index)
	{
		Order.Add(Index);
	}
	Order.Sort([&Snapshot](int32 InLeft, int32 InRight) { return Snapshot->Surfaces[InLeft]->Surface.LexicalLess(Snapshot->Surfaces[InRight]->Surface); });
	TStringBuilder<1024> Text;
	Text << TEXT("snapshot-1");
	for (const int32 Index : Order)
	{
		Text << TEXT("|") << Snapshot->Surfaces[Index]->Surface.ToString() << TEXT("=") << Snapshot->Surfaces[Index]->GeometryKey;
	}
	TArray<FString> SeamTexts;
	for (const FCharacterTattooBuilderSeam& Seam : Snapshot->Seams)
	{
		const FName NameA = Snapshot->Surfaces[Seam.SurfaceA]->Surface;
		const FName NameB = Snapshot->Surfaces[Seam.SurfaceB]->Surface;
		const bool bSwap = NameB.LexicalLess(NameA);
		TStringBuilder<4096> SeamText;
		SeamText << (bSwap ? NameB : NameA).ToString() << TEXT("+") << (bSwap ? NameA : NameB).ToString();
		TArray<FString> Edges;
		for (const FCharacterTattooBuilderSeam::FEdge& Edge : Seam.Edges)
		{
			Edges.Add(bSwap ? FString::Printf(TEXT("%d.%d%d:%d.%d%d"), Edge.TriangleB, Edge.B0, Edge.B1, Edge.TriangleA, Edge.A0, Edge.A1)
				: FString::Printf(TEXT("%d.%d%d:%d.%d%d"), Edge.TriangleA, Edge.A0, Edge.A1, Edge.TriangleB, Edge.B0, Edge.B1));
		}
		Edges.Sort();
		SeamText << TEXT("[") << FString::Join(Edges, TEXT(",")) << TEXT("]");
		SeamTexts.Add(SeamText.ToString());
	}
	SeamTexts.Sort();
	for (const FString& SeamText : SeamTexts)
	{
		Text << TEXT("|seam ") << SeamText;
	}
	Snapshot->Revision = HashHex(Text.ToString());
	return Snapshot;
}

int32 FCharacterTattooBuilderSkinSnapshot::FindSurface(FName InSurface) const
{
	return Surfaces.IndexOfByPredicate([InSurface](const TSharedPtr<const FCharacterTattooBuilderSkinSurface>& InCandidate) { return InCandidate && InCandidate->Surface == InSurface; });
}

#undef LOCTEXT_NAMESPACE

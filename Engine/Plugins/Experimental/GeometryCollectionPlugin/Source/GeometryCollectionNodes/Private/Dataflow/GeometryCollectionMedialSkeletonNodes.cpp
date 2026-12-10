// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Dataflow/GeometryCollectionMedialSkeletonNodes.h"

#include "Containers/ArrayView.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "GeometryCollection/GeometryCollection.h"
#include "GeometryCollection/GeometryCollectionAlgo.h"
#include "GeometryCollection/GeometryCollectionProximityUtility.h"
#include "GeometryCollectionToDynamicMesh.h"
#include "Internationalization/Text.h"
#include "Math/NumericLimits.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GeometryCollectionMedialSkeletonNodes)

#define LOCTEXT_NAMESPACE "GeometryCollectionMedialSkeletonNodes"

namespace UE::Dataflow
{
	void RegisterGeometryCollectionMedialSkeletonNodes()
	{
		DATAFLOW_NODE_REGISTER_CREATION_FACTORY(FCollectionMedialSkeletonFromProximityDataflowNode);
	}
}

namespace UE::Dataflow::Private
{
	/** Name of the Collection's geometry-group proximity attribute. */
	static const FName ProximityAttributeName("Proximity");

	/**
	 * Approximate the radius of the largest sphere centred on Center that fits inside a piece, by taking the closest of the piece's vertices, edge midpoints and triangle centroids.
	 * This matches how the Collection's own InnerRadius attribute is defined, but is recomputed in Collection space so it stays correct under non-unit transform scale and cannot go stale.
	 *
	 * @param PieceVertices Collection-space vertex positions of the piece, in VertexStart order
	 * @param PieceFaces Triangles of the piece, indexing the Collection's whole Vertices group
	 * @param VertexStart Offset to rebase PieceFaces indices onto PieceVertices
	 * @return The radius, or a negative value when the piece has no vertices to measure against
	 */
	static double ComputeInscribedRadius(const FVector& Center, TConstArrayView<FVector> PieceVertices, TConstArrayView<FIntVector> PieceFaces, int32 VertexStart)
	{
		if (PieceVertices.IsEmpty())
		{
			return -1.0;
		}

		double MinDistSquared = TNumericLimits<double>::Max();
		for (const FVector& Position : PieceVertices)
		{
			MinDistSquared = FMath::Min(MinDistSquared, FVector::DistSquared(Center, Position));
		}

		for (const FIntVector& Face : PieceFaces)
		{
			const int32 Index0 = Face.X - VertexStart;
			const int32 Index1 = Face.Y - VertexStart;
			const int32 Index2 = Face.Z - VertexStart;
			if (!PieceVertices.IsValidIndex(Index0) || !PieceVertices.IsValidIndex(Index1) || !PieceVertices.IsValidIndex(Index2))
			{
				continue;
			}

			const FVector& Position0 = PieceVertices[Index0];
			const FVector& Position1 = PieceVertices[Index1];
			const FVector& Position2 = PieceVertices[Index2];

			MinDistSquared = FMath::Min(MinDistSquared, FVector::DistSquared(Center, (Position0 + Position1 + Position2) / 3.0));
			MinDistSquared = FMath::Min(MinDistSquared, FVector::DistSquared(Center, (Position0 + Position1) * 0.5));
			MinDistSquared = FMath::Min(MinDistSquared, FVector::DistSquared(Center, (Position1 + Position2) * 0.5));
			MinDistSquared = FMath::Min(MinDistSquared, FVector::DistSquared(Center, (Position2 + Position0) * 0.5));
		}

		return FMath::Sqrt(MinDistSquared);
	}
}

FCollectionMedialSkeletonFromProximityDataflowNode::FCollectionMedialSkeletonFromProximityDataflowNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterInputConnection(&Collection);
	RegisterInputConnection(&OptionalSelectionFilter);
	RegisterInputConnection(&RadiusScale).SetCanHidePin(true).SetPinIsHidden(true);
	RegisterInputConnection(&MinRadius).SetCanHidePin(true).SetPinIsHidden(true);
	RegisterInputConnection(&bIncludeIsolatedPieces).SetCanHidePin(true).SetPinIsHidden(true);
	RegisterInputConnection(&bWeldVertices).SetCanHidePin(true).SetPinIsHidden(true);

	RegisterOutputConnection(&MedialSkeleton);
	RegisterOutputConnection(&Mesh);
	RegisterOutputConnection(&MedialSpheres);
	RegisterOutputConnection(&SpheresTransformIndices);
}

void FCollectionMedialSkeletonFromProximityDataflowNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (!Out->IsA(&MedialSkeleton) && !Out->IsA(&MedialSpheres) && !Out->IsA(&SpheresTransformIndices) && !Out->IsA(&Mesh))
	{
		return;
	}

	const FManagedArrayCollection& InCollection = GetValue(Context, &Collection);

	FDataflowMedialSkeleton OutMedialSkeleton;
	UE::Geometry::MedialAxis::FMedialSkeleton& Skeleton = OutMedialSkeleton.Skeleton;
	TArray<int32> OutClusterTransformIndices;
	UE::Geometry::FDynamicMesh3 OutDynamicMesh;

	TUniquePtr<FGeometryCollection> GeomCollection(InCollection.NewCopy<FGeometryCollection>());
	if (!GeomCollection)
	{
		Context.Error(LOCTEXT("MedialSkeletonFromProximityInvalidCollection", "CollectionMedialSkeletonFromProximity: Collection input is not a valid GeometryCollection"), this, Out);
	}
	else
	{
		// RequireProximity is a no-op when the Collection already carries proximity, so an upstream
		// Proximity node's settings take precedence over this on-demand computation.
		FGeometryCollectionProximityUtility ProximityUtility(GeomCollection.Get());
		ProximityUtility.RequireProximity();

		if (!GeomCollection->HasAttribute(UE::Dataflow::Private::ProximityAttributeName, FGeometryCollection::GeometryGroup))
		{
			Context.Warning(LOCTEXT("MedialSkeletonFromProximityNoProximity", "CollectionMedialSkeletonFromProximity: Collection has no proximity data and none could be computed; the medial skeleton will be empty"), this, Out);
		}
		else
		{
			const TManagedArray<TSet<int32>>& Proximity = GeomCollection->GetAttribute<TSet<int32>>(UE::Dataflow::Private::ProximityAttributeName, FGeometryCollection::GeometryGroup);

			const int32 NumGeometry = GeomCollection->NumElements(FGeometryCollection::GeometryGroup);
			const int32 NumVertices = GeomCollection->NumElements(FGeometryCollection::VerticesGroup);
			const int32 NumFaces = GeomCollection->NumElements(FGeometryCollection::FacesGroup);

			TArray<FTransform> GlobalTransforms;
			GeometryCollectionAlgo::GlobalMatrices(GeomCollection->Transform, GeomCollection->Parent, GlobalTransforms);

			const bool bHasSelectionFilter = IsConnected(&OptionalSelectionFilter);
			const FDataflowTransformSelection& InSelectionFilter = GetValue(Context, &OptionalSelectionFilter);

			const double InRadiusScale = FMath::Max(0.01, (double)GetValue(Context, &RadiusScale));
			const double InMinRadius = FMath::Max(0.0, (double)GetValue(Context, &MinRadius));
			const bool bInIncludeIsolatedPieces = GetValue(Context, &bIncludeIsolatedPieces);

			TArray<int32> GeometryToCluster;
			GeometryToCluster.Init(INDEX_NONE, NumGeometry);

			// Centre and radius of every piece that clears the per-piece filters, indexed by geometry.
			// Whether a piece counts as isolated can only be judged once this whole set is known: the
			// rigid-only, selection and degenerate-radius filters each remove pieces, so a raw proximity
			// entry is no guarantee that the neighbour it names ever reaches the skeleton.
			struct FCandidateSphere
			{
				FVector Center = FVector::ZeroVector;
				double Radius = -1.0;
				int32 TransformIndex = INDEX_NONE;
			};
			TArray<FCandidateSphere> Candidates;
			Candidates.SetNum(NumGeometry);

			TArray<FVector> PieceVertices;
			int32 NumDegeneratePieces = 0;

			for (int32 GeometryIndex = 0; GeometryIndex < NumGeometry; ++GeometryIndex)
			{
				const int32 TransformIndex = GeomCollection->TransformIndex[GeometryIndex];
				if (!GlobalTransforms.IsValidIndex(TransformIndex))
				{
					continue;
				}

				// Proximity only consider non-clustered geometry and ignore also embedded geometry
				if (!GeomCollection->IsRigid(TransformIndex))
				{
					continue;
				}

				if (bHasSelectionFilter && !(InSelectionFilter.IsValidIndex(TransformIndex) && InSelectionFilter.IsSelected(TransformIndex)))
				{
					continue;
				}

				const FTransform& GlobalTransform = GlobalTransforms[TransformIndex];
				const FBox& PieceBounds = GeomCollection->BoundingBox[GeometryIndex];
				const FVector Center = GlobalTransform.TransformPosition(PieceBounds.GetCenter());

				const int32 VertexStart = GeomCollection->VertexStart[GeometryIndex];
				const int32 VertexCount = GeomCollection->VertexCount[GeometryIndex];
				PieceVertices.Reset(VertexCount);
				if (VertexStart >= 0 && VertexCount > 0 && VertexStart + VertexCount <= NumVertices)
				{
					for (int32 VertexIndex = VertexStart; VertexIndex < VertexStart + VertexCount; ++VertexIndex)
					{
						PieceVertices.Add(GlobalTransform.TransformPosition(FVector(GeomCollection->Vertex[VertexIndex])));
					}
				}

				const int32 FaceStart = GeomCollection->FaceStart[GeometryIndex];
				const int32 FaceCount = GeomCollection->FaceCount[GeometryIndex];
				TConstArrayView<FIntVector> PieceFaces;
				if (FaceStart >= 0 && FaceCount > 0 && FaceStart + FaceCount <= NumFaces)
				{
					PieceFaces = TConstArrayView<FIntVector>(GeomCollection->Indices.GetData() + FaceStart, FaceCount);
				}

				double Radius = UE::Dataflow::Private::ComputeInscribedRadius(Center, PieceVertices, PieceFaces, VertexStart);
				if (Radius < 0.0)
				{
					// A piece with no usable vertices still has bounds; fall back to the largest sphere they contain.
					Radius = PieceBounds.TransformBy(GlobalTransform).GetExtent().GetMin();
				}

				Radius = FMath::Max(Radius * InRadiusScale, InMinRadius);
				if (Radius <= 0.0)
				{
					++NumDegeneratePieces;
					continue;
				}

				Candidates[GeometryIndex] = { Center, Radius, TransformIndex };
			}

			// Proximity is symmetric, so a candidate dropped here was nobody else's only neighbour and discarding it cannot isolate anything further 
			// One pass is enough, no cascade to settle.
			for (int32 GeometryIndex = 0; GeometryIndex < NumGeometry; ++GeometryIndex)
			{
				const FCandidateSphere& Candidate = Candidates[GeometryIndex];
				if (Candidate.Radius <= 0.0)
				{
					continue;
				}

				if (!bInIncludeIsolatedPieces)
				{
					bool bHasCandidateNeighbor = false;
					for (const int32 NeighborGeometryIndex : Proximity[GeometryIndex])
					{
						if (NeighborGeometryIndex != GeometryIndex && Candidates.IsValidIndex(NeighborGeometryIndex) && Candidates[NeighborGeometryIndex].Radius > 0.0)
						{
							bHasCandidateNeighbor = true;
							break;
						}
					}

					if (!bHasCandidateNeighbor)
					{
						continue;
					}
				}

				GeometryToCluster[GeometryIndex] = Skeleton.Spheres.Add(FSphere(Candidate.Center, Candidate.Radius));
				OutClusterTransformIndices.Add(Candidate.TransformIndex);
			}

			Skeleton.ClusterNeighbors.SetNum(Skeleton.Spheres.Num());
			for (int32 GeometryIndex = 0; GeometryIndex < NumGeometry; ++GeometryIndex)
			{
				const int32 ClusterIndex = GeometryToCluster[GeometryIndex];
				if (ClusterIndex == INDEX_NONE)
				{
					continue;
				}

				for (const int32 NeighborGeometryIndex : Proximity[GeometryIndex])
				{
					if (!GeometryToCluster.IsValidIndex(NeighborGeometryIndex))
					{
						continue;
					}

					const int32 NeighborClusterIndex = GeometryToCluster[NeighborGeometryIndex];
					if (NeighborClusterIndex == INDEX_NONE || NeighborClusterIndex == ClusterIndex)
					{
						continue;
					}

					// FMedialSkeleton requires mutual adjacency. Proximity is already symmetric, but adding both directions keeps the skeleton valid even given a one-sided entry.
					Skeleton.ClusterNeighbors[ClusterIndex].AddUnique(NeighborClusterIndex);
					Skeleton.ClusterNeighbors[NeighborClusterIndex].AddUnique(ClusterIndex);
				}
			}

			// The mesh is built here rather than taken as an input because a Collection converts to a mesh one piece at a time, welding and reindexing each piece independently.
			// That makes the Collection's own vertex order meaningless downstream, so the only mapping the Simplify and skin-binding nodes will accept is one built against the exact mesh they are handed.
			TArray<int32> TransformToCluster;
			TransformToCluster.Init(INDEX_NONE, GeomCollection->NumElements(FGeometryCollection::TransformGroup));
			for (int32 ClusterIndex = 0; ClusterIndex < OutClusterTransformIndices.Num(); ++ClusterIndex)
			{
				TransformToCluster[OutClusterTransformIndices[ClusterIndex]] = ClusterIndex;
			}

			UE::Geometry::FGeometryCollectionToDynamicMeshes::FToMeshOptions ToMeshOptions;
			ToMeshOptions.bWeldVertices = GetValue(Context, &bWeldVertices);
			ToMeshOptions.bSaveIsolatedVertices = false;

			// Vertex range each piece occupies in the combined mesh, paired with the cluster it feeds
			struct FAppendedPiece
			{
				int32 VertexOffset;
				int32 NumVertex;
				int32 ClusterIndex;
			};
			TArray<FAppendedPiece> AppendedPieces;

			UE::Geometry::FGeometryCollectionToDynamicMeshes CollectionToMeshes;
			if (CollectionToMeshes.InitFromTransformSelection(*GeomCollection, OutClusterTransformIndices, ToMeshOptions))
			{
				AppendedPieces.Reserve(CollectionToMeshes.Meshes.Num());
				for (UE::Geometry::FGeometryCollectionToDynamicMeshes::FMeshInfo& MeshInfo : CollectionToMeshes.Meshes)
				{
					if (!MeshInfo.Mesh.IsValid() || !TransformToCluster.IsValidIndex(MeshInfo.TransformIndex))
					{
						continue;
					}

					const int32 ClusterIndex = TransformToCluster[MeshInfo.TransformIndex];
					if (AppendedPieces.IsEmpty())
					{
						// AppendWithOffsets copies normals, colours, UVs, polygroups and attribute overlays only where the destination already has them, 
						// so appending into an empty mesh would quietly reduce every piece to bare positions and triangles.
						// Taking the first piece whole gives the combined mesh that layer set up front, which is what CollectionToMesh relies on too.
						const int32 NumVertex = MeshInfo.Mesh->MaxVertexID();
						OutDynamicMesh = MoveTemp(*MeshInfo.Mesh);
						AppendedPieces.Add({ 0, NumVertex, ClusterIndex });
					}
					else
					{
						UE::Geometry::FDynamicMesh3::FAppendInfo AppendInfo;
						OutDynamicMesh.AppendWithOffsets(*MeshInfo.Mesh, &AppendInfo);
						AppendedPieces.Add({ AppendInfo.VertexOffset, AppendInfo.NumVertex, ClusterIndex });
					}
				}
			}

			// Sized against MaxVertexID because that is what IsCompatibleWithMesh compares, and seeded with INDEX_NONE 
			// so a slot no append covered stays unassigned rather than silently claiming cluster 0.
			Skeleton.VIDtoClusterIndex.Init(INDEX_NONE, OutDynamicMesh.MaxVertexID());
			for (const FAppendedPiece& Piece : AppendedPieces)
			{
				for (int32 Offset = 0; Offset < Piece.NumVertex; ++Offset)
				{
					const int32 MeshVertexIndex = Piece.VertexOffset + Offset;
					if (Skeleton.VIDtoClusterIndex.IsValidIndex(MeshVertexIndex) && OutDynamicMesh.IsVertex(MeshVertexIndex))
					{
						Skeleton.VIDtoClusterIndex[MeshVertexIndex] = Piece.ClusterIndex;
					}
				}
			}

			if (NumDegeneratePieces > 0)
			{
				Context.Warning(FText::Format(LOCTEXT("MedialSkeletonFromProximityDegeneratePieces", "CollectionMedialSkeletonFromProximity: Skipped {0} piece(s) with no measurable size. Raise Min Radius to include them."), NumDegeneratePieces), this, Out);
			}
		}
	}

	TObjectPtr<UDataflowMesh> OutMesh = NewObject<UDataflowMesh>();
	OutMesh->SetDynamicMesh(MoveTemp(OutDynamicMesh));

	TArray<FSphere> OutMedialSpheres = Skeleton.Spheres;
	SetValue(Context, MoveTemp(OutMedialSkeleton), &MedialSkeleton);
	SetValue(Context, MoveTemp(OutMedialSpheres), &MedialSpheres);
	SetValue(Context, MoveTemp(OutClusterTransformIndices), &SpheresTransformIndices);
	SetValue(Context, OutMesh, &Mesh);
}

#undef LOCTEXT_NAMESPACE

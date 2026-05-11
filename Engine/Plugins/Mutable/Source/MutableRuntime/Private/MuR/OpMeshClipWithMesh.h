// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "IndexTypes.h"
#include "MuR/Platform.h"

namespace UE::Geometry
{
	template<class T>
	class TMeshAABBTree3;
}

namespace UE::Mutable::Private
{
	class FMesh;
	class FImage;
	class FLayout;

	/** Mesh adapter to be used with TMeshAABBTree. It can be a view to a FMesh data or have its own data. */ 
	struct FVolumeMeshTreeAdapter
	{
		TConstArrayView<FVector3f> Positions;
		TConstArrayView<UE::Geometry::FIndex3i> Triangles;

		TArray<FVector3f> OptionalPositionsStorage;
		TArray<UE::Geometry::FIndex3i> OptionalTrianglesStorage;

		FORCEINLINE int32 MaxTriangleID() const
		{
			return Triangles.Num();
		}

		FORCEINLINE int32 MaxVertexID() const
		{
			return Positions.Num();
		}

		FORCEINLINE bool IsTriangle(int32 Index) const
		{
			return Triangles.IsValidIndex(Index);
		}

		FORCEINLINE bool IsVertex(int32 Index) const
		{
			return Positions.IsValidIndex(Index);
		}

		FORCEINLINE int32 TriangleCount() const
		{
			return Triangles.Num();
		}

		FORCEINLINE int32 VertexCount() const
		{
			return Positions.Num();
		}

		FORCEINLINE uint64 GetChangeStamp() const
		{
			return 1;
		}

		FORCEINLINE UE::Geometry::FIndex3i GetTriangle(int32 Index) const
		{
			return Triangles[Index];
		}

		FORCEINLINE FVector3d GetVertex(int32 Index) const
		{
			return FVector3d(Positions[Index]);
		}

		FORCEINLINE void GetTriVertices(int32 TriIndex, FVector3d& V0, FVector3d& V1, FVector3d& V2) const
		{
			const UE::Geometry::FIndex3i& Indices = Triangles[TriIndex];

			V0 = FVector3d(Positions[Indices.A]);
			V1 = FVector3d(Positions[Indices.B]);
			V2 = FVector3d(Positions[Indices.C]);
		}
	};

    /** Generate a classification list for which vertex of pBase is fully contained in pClipMesh */
	extern void MeshClipMeshClassifyVertices(TBitArray<>& VertexInClipMesh, const FMesh* Base, const FMesh* ClipMesh);
	void MeshClipMeshClassifyVerticesWithAABBTree(TBitArray<>& VertexInsideClipVolume, TNotNull<const FMesh*> Mesh, UE::Geometry::TMeshAABBTree3<FVolumeMeshTreeAdapter>& ClipVolumeTree);

    /**  */
	extern void MeshClipWithMesh(FMesh* Result, const FMesh* Base, const FMesh* ClipMesh, bool bRemoveAllVerticesCulled, bool& bOutSuccess);

    /** Generate a mask mesh with the faces of the base mesh inside the clip mesh. */
	extern void MeshMaskClipMesh(FMesh* Result, const FMesh* Base, const FMesh* ClipMesh, bool& bOutSuccess);

	/** Generate a mask mesh with the faces of the base mesh that have all 3 vertices marked in the given mask. */
	extern void MakeMeshMaskFromUVMask(FMesh* Result, const FMesh* Base, const FMesh* BaseForUVs, const FImage* Mask, uint8 LayoutIndex, bool& bOutSuccess);

    /** Generate a mask mesh with the faces of the base mesh matching the fragment. */
	extern void MeshMaskDiff(FMesh* Result, const FMesh* Base, const FMesh* Fragment, bool& bOutSuccess);

	/** Generate a mask mesh with the faces of the base mesh that have all 3 vertices inside any block of the given layout. */
	extern void MakeMeshMaskFromLayout(FMesh* Result, const FMesh* Base, const FMesh* BaseForUVs, const FLayout* Mask, uint8 LayoutIndex, bool& bOutSuccess);

	/** Return true if the mesh is closed. Usually used to validate clipping meshes. */
	extern bool IsMeshClosed(const FMesh* Mesh);

	FVolumeMeshTreeAdapter MakeClipVolumeMeshAdapter(TArrayView<TNotNull<const FMesh*>> ClipVolumeMeshes);

}

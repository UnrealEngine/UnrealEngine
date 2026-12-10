// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "NaniteBuilder.h"

namespace Nanite
{

class FClusterDAG;

// The simulation meshes of all clothing assets, concatenated in clothing asset order: one triangle index space
struct FClothSimMesh
{
	TArray< FVector3f >		Positions;
	TArray< FVector3f >		Normals;
	TArray< FUintVector3 >	Triangles;
	TArray< FBox3f >		TriangleBounds;
	TArray< FUintVector2 >	DomainTriangles;		// Per clothing asset: first triangle, number of triangles
	TArray< uint32 >		VertexTriangleOffsets;	// Per vertex, its first entry in VertexTriangles (one more entry at the end)
	TArray< uint32 >		VertexTriangles;		// The triangles around each vertex

	bool IsEmpty() const { return Triangles.IsEmpty(); }
};

/** Builds the simulation triangle space of the clothing assets. An invalid simulation mesh contributes no triangles (the runtime must do the same). */
void BuildClothSimMesh( TConstArrayView< FClothDomainInput > Domains, const FString& DebugName, FClothSimMesh& Out );

/**
 * Binds the source vertices referenced by Indexes whose cloth domain (Verts.ClothDomain) is a clothing asset with a simulation mesh to the
 * simulation triangle they follow: the closest one of their clothing asset, preferring the least extrapolation among about as close ones.
 * OutTriangles gets one entry per vertex of Verts, INDEX_NONE for vertices that aren't cloth. The source mesh is dense and close to the
 * simulation mesh, so this is where the closest triangle is reliable; BuildClothData starts from it.
 */
void BindClothVertices( const FClothSimMesh& Sim, const FConstMeshBuildVertexView& Verts, TConstArrayView< uint32 > Indexes, TArray< int32 >& OutTriangles );

/**
 * Builds FCluster::ClothData for every triangle cluster with cloth vertices: a per-vertex mapping onto its clothing asset's simulation mesh,
 * P = sum(b_i * (X_i + d * N_i)), in the simulation triangle space shared by all clothing assets, with a per-cluster palette of simulation
 * triangles and per-cluster bit widths. Vertices that aren't cloth are flagged in the palette index.
 * Each vertex starts from the simulation triangle its source vertex was bound to (FVertexArray::GetClothTriangle, copied through
 * simplification like bone influences) and walks the simulation mesh from there to the closest triangle, so it can't swap across a fold to
 * another part of the cloth that is merely closer.
 * Must run after positions are quantized (the mapping is fit to the final decoded positions) and before encoding infos are calculated.
 */
void BuildClothData( FClusterDAG& ClusterDAG, int32 PositionPrecision );

} // namespace Nanite

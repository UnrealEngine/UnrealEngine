// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshConformer.h"

#include "SnapConformer.generated.h"

/**
 * Conforms a skeletal mesh to a face mesh by snapping overlapping vertices.
 *
 * Vertices that coincide with the reference face archetype are snapped directly to
 * the target face position. All other vertices are offset by the displacement of
 * their nearest matched neighbour.
 */
UCLASS()
class USnapConformer : public UMeshConformer
{
	GENERATED_BODY()

public:
	// ~Begin UMeshConformer interface
	virtual bool Bind(USkeletalMesh* InConformerMesh, USkeletalMesh* InReferenceMesh) override;
	virtual bool IsBound() const override;
	virtual void Update(USkeletalMesh* InTargetMesh, bool bInRebuildRenderData) override;
	// ~End UMeshConformer interface

	/** Number of spatial hash divisions along the longest axis of the reference mesh bounding box. */
	UPROPERTY(EditAnywhere, Category = "Conformer", meta = (ClampMin = 1))
	int32 SpatialHashDivisions = 10;

private:
	// Mapping from conformer mesh description index -> reference mesh description index for overlapping vertices
	TMap<int32, int32> VertexMapping;

	// Original undeformed vertex positions in mesh description order, captured at bind time
	TArray<FVector3f> OriginalVertices;

	// For each unmapped vertex, the index of the nearest mapped vertex (precomputed at bind time)
	TMap<int32, int32> NearestMappedNeighbour;

	// The mesh being conformed (kept so Update can write back to it)
	UPROPERTY(Transient)
	TObjectPtr<USkeletalMesh> ConformerMesh;
};

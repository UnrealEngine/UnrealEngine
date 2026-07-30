// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MeshConformer.h"

#include "WrapConformer.generated.h"

struct FWrapVertexBinding;

/**
 * Conforms a skeletal mesh to a target mesh using a wrap deformer.
 *
 * The algorithm is a reimplementation of the Titan WrapDeformer using UE types:
 *   - Bind: for each wrapped vertex, find the closest point on the driver mesh
 *     surface, store barycentric coordinates and an offset in the triangle's local frame.
 *   - Update: evaluate the barycentric position on the deformed driver mesh,
 *     recompute the local frame, and apply the stored offset.
 */
UCLASS()
class UWrapConformer : public UMeshConformer
{
	GENERATED_BODY()

public:
	UWrapConformer();

	//~Begin UMeshConformer interface
	virtual bool Bind(USkeletalMesh* InConformerMesh, USkeletalMesh* InReferenceMesh) override;
	virtual bool IsBound() const override;
	virtual void Update(USkeletalMesh* InTargetMesh, bool bInRebuildRenderData) override;
	//~End UMeshConformer interface

private:

	/** Per-vertex bindings computed during Bind(). */
	TArray<FWrapVertexBinding> Bindings;

	/** Driver mesh vertex positions captured at bind time. */
	TArray<FVector3f> DriverVertices;

	/** Driver mesh triangles (indices into DriverVertices). */
	TArray<FIntVector3> DriverTriangles;

	/** Original conformer vertex positions at bind time, used as fallback for unbound vertices during Update. */
	TArray<FVector3f> OriginalConformerVertices;

	UPROPERTY(Transient)
	TObjectPtr<USkeletalMesh> ConformerMesh;
};

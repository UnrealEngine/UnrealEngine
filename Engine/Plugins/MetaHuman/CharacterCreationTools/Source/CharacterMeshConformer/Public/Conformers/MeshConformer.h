// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/MathFwd.h"
#include "Misc/NotNull.h"
#include "UObject/Object.h"

#include "MeshConformer.generated.h"

/**
 * Base class for mesh conformers.
 *
 * A conformer adapts a skeletal mesh so that it conforms to a target mesh. This has
 * two phases:
 *   1. Bind   – called once to capture the relationship between the conformer mesh
 *               and a reference mesh (e.g. building a vertex mapping).
 *   2. Update – called whenever the target mesh changes to recompute and apply the
 *               conformed vertex positions.
 */
UCLASS(Abstract)
class UMeshConformer : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * Create the binding between the conformer mesh and its reference mesh.
	 *
	 * @param InConformerMesh  The mesh that will be conformed.
	 * @param InReferenceMesh  The reference mesh used to compute the binding (e.g. the face archetype).
	 * @return true if the binding was created successfully.
	 */
	virtual bool Bind(class USkeletalMesh* InConformerMesh, class USkeletalMesh* InReferenceMesh) PURE_VIRTUAL(UMeshConformer::Bind, return false;);

	/** @return true if Bind() has been called successfully and the binding is valid. */
	virtual bool IsBound() const PURE_VIRTUAL(UMeshConformer::IsBound, return false;);

	/**
	 * Compute and apply the conformed vertex positions.
	 *
	 * @param InTargetMesh          The current state of the target mesh to conform to.
	 * @param bInRebuildRenderData  If true, fully rebuild render data; otherwise only update vertex positions.
	 */
	virtual void Update(class USkeletalMesh* InTargetMesh, bool bInRebuildRenderData) PURE_VIRTUAL(UMeshConformer::Update, );

	/**
	 * Draws diagnostics of the binding and the last update. Conformers decide what to draw, typically through console variables.
	 *
	 * @param PDI              Interface to draw with.
	 * @param InLocalToWorld   Transform from the conformed mesh's space to world space.
	 */
	virtual void DrawDebug(class FPrimitiveDrawInterface* PDI, const FTransform& InLocalToWorld) const PURE_VIRTUAL(UMeshConformer::DrawDebug, );

protected:
	/** Reads vertex positions from a skeletal mesh's mesh description at LOD 0. @return false if the mesh description is missing. */
	static bool GetMeshDescriptionVertices(TNotNull<class USkeletalMesh*> InSkelMesh, TArray<FVector3f>& OutVertices);

	/** Reads triangle vertex indices from a skeletal mesh's mesh description at LOD 0. @return false if the mesh description is missing. */
	static bool GetMeshDescriptionTriangles(TNotNull<class USkeletalMesh*> InSkelMesh, TArray<FIntVector3>& OutTriangles);

	/**
	 * Reads import model (SoftVertices) and reorders them into mesh description vertex order
	 * using MeshToImportVertexMap from the LOD model.
	 */
	static bool GetImportModelVerticesInMeshDescOrder(TNotNull<class USkeletalMesh*> InSkelMesh, TArray<FVector3f>& OutVertices);

	/**
	 * Reads only the specified mesh description vertex positions from the import model.
	 */
	static bool GetImportModelVerticesAtMeshDescIndices(TNotNull<class USkeletalMesh*> InSkelMesh, const TSet<int32>& InMeshDescIndices, TMap<int32, FVector3f>& OutVertices);

	/**
	 * Writes conformed vertex positions (in mesh description order) back to the import model
	 * using MeshToImportVertexMap, then rebuilds render data.
	 */
	static bool WriteConformedVerticesToImportModel(TNotNull<class USkeletalMesh*> InSkelMesh, TConstArrayView<FVector3f> InMeshDescOrderVertices, bool bInRebuildRenderData);
};

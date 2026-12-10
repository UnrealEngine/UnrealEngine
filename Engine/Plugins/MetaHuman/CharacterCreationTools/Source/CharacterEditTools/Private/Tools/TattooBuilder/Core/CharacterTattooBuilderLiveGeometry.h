// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Internationalization/Text.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Templates/SharedPointer.h"

class UCharacterTattooBuilderSurfaceData;
class USkeletalMesh;

/**
 * Where the surface data's compacted vertices and triangles are in one live render section. The stored RenderVertexIndices /
 * TriangleIds are one producer's skeletal-mesh build order; another DDC producer may order the same content differently, so the order
 * is resolved at runtime from UV0 and topology, never from positions (sculpted meshes keep the binding).
 */
struct FCharacterTattooBuilderRenderBinding
{
	/** Per surface-data vertex: render vertex of the live LOD. */
	TArray<int32> RenderVertexOfVertex;
	/** Per surface-data triangle: live index-buffer triangle (index-buffer offset / 3, as TriangleIds). */
	TArray<int32> RenderTriangleOfTriangle;
	/** The live order equals the stored RenderVertexIndices and TriangleIds. */
	bool bIdentity = false;
	/** Surface-data vertices whose render vertex differs from the stored RenderVertexIndices (0 when bIdentity). */
	int32 NumRemappedVertices = 0;
	/**
	 * The live section splits vertices the data has as one (same position and UV0, e.g. a hard normal edge of a generated mesh), so its
	 * copies were welded: the data's copies share a render vertex and capture averages the copies' normals. The cache re-checks the
	 * welded index buffer.
	 */
	bool bWeldedCopies = false;
	/** Hash of both arrays (picker / cache keys). */
	uint64 Key = 0;
};

namespace UE::CharacterEditTools::Tattoo
{
	/**
	 * Core of ResolveRenderBinding over plain arrays (unit tests). InRenderUV0s: UV0 of every render vertex of the LOD. InCorners: the
	 * corners of the live section's triangles (render vertices, the index buffer of every render section drawn with the data's material,
	 * in order), InRenderTriangleIds: per live triangle its index-buffer offset / 3.
	 * Fast path: the section uses as many vertices as the data has, Data.Indices through RenderVertexIndices equals InCorners corner for
	 * corner and UV0 is within 1e-3 -> identity. Otherwise UV0 candidates within 5e-4 (hash grid), ambiguous candidates are resolved
	 * by oriented triangle constraints, then a bounded number of seeds from the least-ambiguous vertex; each result is checked for an
	 * injective match of every surface triangle (rotation-invariant, winding kept) in the live section. When the section uses fewer
	 * vertices than the data, the data's copies (same position and UV0) are bound as one vertex, for InCorners whose split
	 * copies are welded. False with "... The topology differs." in OutError otherwise. Any thread.
	 */
	bool ResolveRenderBinding(TConstArrayView<FVector2f> InRenderUV0s, TConstArrayView<int32> InCorners, TConstArrayView<int32> InRenderTriangleIds,
		TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, const FText& InMeshName, FCharacterTattooBuilderRenderBinding& OutBinding, FText& OutError);

	/**
	 * Binding of InData on InMesh's LOD InData.LOD, material InData.MaterialSection. Needs CPU vertex and index data (editor, or cooked
	 * with CPU access); without CPU indices only the stored order can be checked (UV0 within 1e-3: identity). A section that doesn't
	 * bind as drawn is retried with its split render copies welded (bWeldedCopies). Game thread.
	 */
	bool ResolveRenderBinding(TNotNull<const USkeletalMesh*> InMesh, TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, FCharacterTattooBuilderRenderBinding& OutBinding,
		FText& OutError);

	/**
	 * ResolveRenderBinding through a cache keyed by (weak mesh, FSkeletalMeshRenderData*, surface data, TopologyRevision); a hit is
	 * re-checked against the live index buffer (O(triangles)) so a rebuilt mesh is never served a stale order. The tool resolves its
	 * surfaces here (SetSurfaceMesh / the stamp-runtime build) and the pickers find the same entries. Null with OutError. Game thread.
	 */
	TSharedPtr<const FCharacterTattooBuilderRenderBinding> FindOrResolveRenderBinding(TNotNull<const USkeletalMesh*> InMesh,
		TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, FText& OutError);

	/** Drops the cached bindings of InMesh (null: every mesh, and entries whose mesh or data is gone). Game thread. */
	void ForgetRenderBindings(const USkeletalMesh* InMesh);

	/**
	 * Live capture: bind-pose positions/normals of InMesh's LOD InData.LOD in the data's compacted vertex order, gathered through
	 * InBinding.RenderVertexOfVertex (never through the stored RenderVertexIndices). Without CPU vertex data (cooked meshes
	 * without bAllowCPUAccess) false with "No CPU geometry for live capture". Game thread.
	 */
	bool CaptureLiveGeometry(TNotNull<const USkeletalMesh*> InMesh, TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, const FCharacterTattooBuilderRenderBinding& InBinding,
		TArray<FVector3f>& OutPositions, TArray<FVector3f>& OutNormals, FText& OutError);

	/** FindOrResolveRenderBinding, then CaptureLiveGeometry through it; false with the binding's error when the topology differs. */
	bool CaptureLiveGeometry(TNotNull<const USkeletalMesh*> InMesh, TNotNull<const UCharacterTattooBuilderSurfaceData*> InData, TArray<FVector3f>& OutPositions,
		TArray<FVector3f>& OutNormals, FText& OutError);
}

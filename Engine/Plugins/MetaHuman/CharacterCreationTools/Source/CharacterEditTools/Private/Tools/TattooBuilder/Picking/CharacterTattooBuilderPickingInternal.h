// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Internationalization/Text.h"
#include "Math/Matrix.h"
#include "Math/Ray.h"
#include "Math/Vector.h"
#include "Templates/SharedPointer.h"
#include "Tools/TattooBuilder/CharacterTattooBuilderConfig.h"
#include "Tools/TattooBuilder/Picking/ICharacterTattooBuilderPicker.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"

class UCharacterTattooBuilderSurfaceData;
class UMorphTarget;
class USkinnedAsset;
class USkinnedMeshComponent;
struct FCharacterTattooBuilderPosedSurface;

/**
 * Internals shared by the posed positions and both picker backends (not a contract header): the CPU skin binding of a
 * surface's vertices (gathered from the LOD0 render data through the runtime render binding, never through the stored
 * RenderVertexIndices), bone matrices of the current pose, morph deltas, and the hit assembly of the picker hit contract.
 */
namespace UE::CharacterEditTools::Tattoo::Picking
{
	/** Surface topology copied from the surface data once (thread-safe reads). */
	struct FPickTopology
	{
		/** 3 per triangle into the compacted vertices. */
		TArray<int32> Indices;
		/** Per compacted vertex. */
		TArray<FVector2f> UV0s;
		/**
		 * Per compacted vertex: LOD0 render vertex of the host mesh, from FCharacterTattooBuilderRenderBinding (BindToMesh). Empty until
		 * bound, or when the host mesh's render order can't be matched to the data (then the surface is picked on its reference pose).
		 */
		TArray<int32> RenderVertexIndices;
		/** Reference (bind) positions of the compacted vertices (snapshot BindPose or the data's Positions). */
		TArray<FVector3f> ReferencePositions;
		/**
		 * +1 when Cross(B - A, C - A) of the data's triangles points along the data's (outward) reference normals, -1 when the winding is
		 * the other way (UE render meshes): posed vertex normals are multiplied by it so GetPosedPoint returns outward normals.
		 */
		float WindingSign = 1.f;

		int32 NumVertices() const { return UV0s.Num(); }
		int32 NumTriangles() const { return Indices.Num() / 3; }

		/** Null with OutError when the data has no geometry or inconsistent arrays. Not bound to a mesh (RenderVertexIndices empty). */
		static TSharedPtr<const FPickTopology> Create(TNotNull<const UCharacterTattooBuilderSurfaceData*> InData,
			TConstArrayView<FVector3d> InBindPositions, FText& OutError);

		/**
		 * Copy of InTopology whose RenderVertexIndices come from the render binding of InData on InComponent's skeletal mesh (cached by
		 * FindOrResolveRenderBinding). On failure the copy keeps no render vertices and OutError says why. Game thread.
		 */
		static TSharedPtr<const FPickTopology> BindToMesh(const FPickTopology& InTopology, TNotNull<const UCharacterTattooBuilderSurfaceData*> InData,
			TNotNull<const USkinnedMeshComponent*> InComponent, FText& OutError);
	};

	/** CPU skin binding of a surface's vertices on one skinned asset (LOD0 render data), immutable. */
	struct FPickSkinBinding
	{
		TWeakObjectPtr<const USkinnedAsset> Asset;
		/** Per surface vertex: render-data bind position (component space of the reference pose). */
		TArray<FVector3f> BindPositions;
		/** NumInfluences per vertex: mesh bone index (RefSkeleton), weight (sum 1). */
		TArray<uint32> Bones;
		TArray<float> Weights;
		int32 NumInfluences = 0;
		/** Number of mesh bones (RefToLocal matrices). */
		int32 NumBones = 0;
		/** Render vertex -> first surface vertex (INDEX_NONE when not on the surface), NextSameRender chains duplicates. */
		TArray<int32> SurfaceOfRender;
		TArray<int32> NextSameRender;

		/** Game thread. Null with OutError when the component can't be CPU-skinned or the surface doesn't match its LOD0. */
		static TSharedPtr<const FPickSkinBinding> Create(TNotNull<const USkinnedMeshComponent*> InComponent, const FPickTopology& InTopology,
			FText& OutError);
	};

	/** Sparse morph deltas of one morph target on the surface vertices. */
	using FPickMorphDeltas = TArray<TPair<int32, FVector3f>>;

	/** One active morph of a pose: deltas (cached per binding and morph) and weight. */
	struct FPickActiveMorph
	{
		TSharedPtr<const FPickMorphDeltas> Deltas;
		float Weight = 0.f;
	};

	/** Returns why CPU pose reconstruction cannot represent an active GPU-only deformation, if any. */
	bool GetUnsupportedCPUDeformationReason(TNotNull<const USkinnedMeshComponent*> InComponent, FText& OutReason);

	/**
	 * Current pose of a component (game thread): ref-to-local matrices per mesh bone (leader pose through the leader bone map, as the
	 * renderer does), the component transform and the active morphs (deltas cached in InOutMorphCache). False when the pose is unusable.
	 */
	bool CapturePose(TNotNull<const USkinnedMeshComponent*> InComponent, const FPickSkinBinding& InBinding,
		TMap<TWeakObjectPtr<const UMorphTarget>, TSharedPtr<const FPickMorphDeltas>>& InOutMorphCache,
		TArray<FMatrix44f>& OutRefToLocals, FTransform& OutComponentTransform, TArray<FPickActiveMorph>& OutMorphs, FText* OutError = nullptr);

	/** Linear blend skinning of the binding's vertices (morphs applied to the bind positions first), then through InComponentTransform. */
	void SkinPositions(const FPickSkinBinding& InBinding, TConstArrayView<FMatrix44f> InRefToLocals, TConstArrayView<FPickActiveMorph> InMorphs,
		const FTransform& InComponentTransform, TArray<FVector3f>& OutPositions);

	/** Area-weighted vertex normals of the triangles (unit, zero for unused vertices), times InWindingSign (FPickTopology::WindingSign). */
	void ComputeVertexNormals(TConstArrayView<FVector3f> InPositions, TConstArrayView<int32> InIndices, TArray<FVector3f>& OutNormals, float InWindingSign = 1.f);

	/** Fills the posed surface's triangle index from its positions (bounds expanded by 1e-7, prototype BuildPickingIndex). */
	void BuildTriangleIndex(TConstArrayView<int32> InIndices, FCharacterTattooBuilderPosedSurface& InOutSurface);

	/**
	 * Contract hit of InTriangle at (u, v) on the posed surface: world position from the corners, the face normal turned towards the ray
	 * origin (prototype FTattooSurfaceGeometry::Pick), UV0 at the barycentric, bPosed from the positions.
	 */
	FCharacterTattooBuilderSurfaceHit MakeHit(FName InSurface, const FPickTopology& InTopology, TConstArrayView<FVector3f> InPositions, bool bInPosed,
		int32 InTriangle, double InU, double InV, const FRay& InRay);

	/** Whether CanSkinOnCPU failed for this component already (one-time warning per component). */
	void WarnReferencePoseOnce(const USkinnedMeshComponent* InComponent, FName InSurface, const FText& InReason);
}

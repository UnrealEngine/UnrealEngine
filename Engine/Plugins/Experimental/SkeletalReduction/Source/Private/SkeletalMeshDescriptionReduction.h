// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "BoneWeights.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/MathFwd.h"
#include "MeshBuild.h"
#include "MeshTypes.h"
#include "SkeletalMeshReductionSkinnedMesh.h"
#include "SkeletalSimplifierCollapseLog.h"
#include "UObject/NameTypes.h"

struct FMeshDescription;

namespace SkeletalSimplifier
{
	/** Controls how a mesh description is turned into the mesh the simplifier works on. */
	struct FMeshDescriptionConversionSettings
	{
		/**
		* Optional per-bone matrices, relative to the reference pose and indexed by bone index, that the mesh is
		* posed with before it is simplified. Leave empty to simplify the mesh in its reference pose. They are matrices
		* and not transforms so that a pose with non-uniform scale, which shears the bones below it, is kept as it is.
		*/
		TConstArrayView<FMatrix> BoneTransforms;

		/** Triangles in these polygon groups are left out of the mesh to simplify. */
		TConstArrayView<FPolygonGroupID> ExcludedPolygonGroups;

		/**
		* How close the normals, tangents and UVs of two vertex instances of a vertex have to be for them to share a simplifier vertex.
		* With the thresholds of the mesh build, the simplifier has the vertices that the built mesh has.
		*/
		FOverlappingThresholds OverlappingThresholds;

		/**
		* Whether a mesh description that has vertex instances with invalid normals or tangents gets them computed first.
		* Otherwise the simplifier is given the normals and tangents as they are, with a zero one left as zero.
		*/
		bool bRepairInvalidNormalsAndTangents = true;
	};

	/**
	* Relates the mesh given to the simplifier back to the mesh description it was made from.
	* Every array but TriangleIDs and UVChannelScales has one entry per simplifier vertex.
	*/
	struct FMeshDescriptionVertexMap
	{
		TArray<FVertexID> VertexIDs;

		/**
		* The vertex instance the simplifier vertex took its attributes from. Other vertex instances of the same
		* vertex share the simplifier vertex when their normals, tangents, colors and UVs are within the overlapping thresholds of it.
		*/
		TArray<FVertexInstanceID> VertexInstanceIDs;

		/** The polygon group of the triangles using the simplifier vertex, as the value of its FPolygonGroupID. */
		TArray<int32> PolygonGroupIndices;

		/** The triangle that each triangle given to the simplifier was made from. Triangles of the polygon groups left out have no entry. */
		TArray<FTriangleID> TriangleIDs;

		/**
		* For each UV channel given to the simplifier, what its UVs were divided by to keep extreme UVs from dominating the collapse cost.
		* The UVs of the simplified mesh are in the same scale. 1 for a channel that needed no scaling.
		*/
		TArray<float> UVChannelScales;

		void Reset()
		{
			VertexIDs.Reset();
			VertexInstanceIDs.Reset();
			PolygonGroupIndices.Reset();
			TriangleIDs.Reset();
			UVChannelScales.Reset();
		}
	};

	/** A simplified mesh description, with what is needed to transfer the remaining data of the source mesh description onto it. */
	struct FSimplifiedMeshDescription
	{
		/** The simplified mesh. */
		FSkinnedSkeletalMesh Mesh;

		/** Where each vertex of the mesh given to the simplifier came from in the source mesh description. */
		FMeshDescriptionVertexMap SourceVertexMap;

		/** For each vertex of Mesh, the vertex of the mesh given to the simplifier that it was simplified from. Indexes SourceVertexMap. */
		TArray<int32> SourceVertIndices;

		/** For each triangle of Mesh, the triangle of the mesh given to the simplifier that it is what is left of. Indexes SourceVertexMap.TriangleIDs. */
		TArray<int32> SourceTriIndices;

		/** The collapses that were performed, in terms of the vertices of the mesh given to the simplifier. */
		FCollapseLog CollapseLog;

		/** False when the reduction settings asked for no fewer vertices or triangles than the mesh given to the simplifier had. Mesh is then that mesh. */
		bool bGeometryWasSimplified = false;
	};

	/**
	* Generate the posed, per-vertex attributed mesh the simplifier works on from a skeletal mesh description.
	*
	* Vertex instances that have invalid normals or tangents get them computed first, without changing the given mesh description,
	* unless the settings say not to.
	*
	* @param MeshDescription - the source mesh. Must have the default skin weights attribute.
	* @param Settings        - the pose to simplify in and the parts of the mesh to leave out.
	* @param MeshName        - name of the mesh, used when reporting problems with the source.
	* @param OutSkinnedMesh  - the mesh to give to the simplifier.
	* @param OutVertexMap    - where each vertex of OutSkinnedMesh came from in MeshDescription.
	* @return false if the mesh description has no skin weights or no triangles are left to simplify.
	*/
	bool ConvertMeshDescriptionToSkinnedSkeletalMesh(
		const FMeshDescription& MeshDescription,
		const FMeshDescriptionConversionSettings& Settings,
		const FString& MeshName,
		FSkinnedSkeletalMesh& OutSkinnedMesh,
		FMeshDescriptionVertexMap& OutVertexMap);

	/** Controls how the data of the source mesh description is carried onto the simplified mesh. */
	struct FMeshDescriptionOutputSettings
	{
		/**
		* Whether skin weights, of the default and every other profile, are interpolated between the source vertices that were
		* collapsed into a vertex. When false they are copied from the nearest of those source vertices instead.
		*/
		bool bInterpolateInfluences = false;

		/** The most bones a vertex is allowed to be weighted to, in any skin weight profile. */
		int32 MaxBonesPerVertex = UE::AnimationCore::MaxInlineBoneWeightCount;

		/** The bone matrices the mesh was posed with for simplification, if any. Morph target deltas are brought into the same pose. */
		TConstArrayView<FMatrix> BoneTransforms;

		/** UV channels to copy from the nearest of the source vertices that were collapsed into a vertex, instead of interpolating them. */
		TConstArrayView<int32> NearestVertexUVChannels;

		/** Bones to unbind the result from, along with their children. Their weights move to the closest remaining parent. The bones themselves are kept. */
		TConstArrayView<FName> BonesToRemove;
	};

	/**
	* Make a mesh description out of a simplified mesh, carrying over what the simplifier did not see from the source:
	* morph targets, skin weight profiles, the remaining vertex and vertex instance attributes, polygons, polygon groups and bones.
	* Morph target deltas and other float or vector attributes are always interpolated, apart from the UV channels the settings name.
	*
	* A triangle keeps the attributes of the source triangle that it is what is left of. Triangles that were one polygon in the source
	* are one polygon again, with the attributes of that polygon, as far as the ones left still have a single perimeter between them.
	* The rest of them are polygons of their own, each with the attributes of the source polygon as well.
	*
	* @param SourceMeshDescription - the mesh description SimplifiedMesh was made from.
	* @param SimplifiedMesh        - the simplified mesh and how it relates to SourceMeshDescription.
	* @param Settings              - how to carry the source data over.
	* @param OutMeshDescription    - the result. Must not be SourceMeshDescription.
	*/
	void BuildSimplifiedMeshDescription(
		const FMeshDescription& SourceMeshDescription,
		const FSimplifiedMeshDescription& SimplifiedMesh,
		const FMeshDescriptionOutputSettings& Settings,
		FMeshDescription& OutMeshDescription);
}

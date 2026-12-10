// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GLTFAccessor.h"
#include "CoreMinimal.h"
#include "Misc/SecureHash.h"

class FMD5;
struct FMD5Hash;

namespace GLTF
{
	// for storing triangle indices as a unit
	struct FTriangle
	{
		uint32 A, B, C;

		FTriangle()
		    : A(0)
		    , B(0)
		    , C(0)
		{
		}
	};

	struct FJointInfluence
	{
		FVector4 Weight;
		uint16   ID[4];

		FJointInfluence(const FVector4& InWeight)
		    : Weight(InWeight)
		    , ID {0, 0, 0, 0}
		{
		}
	};

	// One JOINTS_n/WEIGHTS_n accessor pair.
	struct FJointWeightSet
	{
		const FAccessor& Joints;
		const FAccessor& Weights;

		FJointWeightSet(const FAccessor& InJoints, const FAccessor& InWeights)
		    : Joints(InJoints)
		    , Weights(InWeights)
		{
		}
	};

	struct FVariantMapping
	{
		int32 MaterialIndex;
		TArray<int32> VariantIndices;
	};

	struct FAttributeAccessors
	{
		//Expects elements in the exact same order as the EMeshAttributeType.
		GLTFCORE_API FAttributeAccessors(const TArray<TPair<EMeshAttributeType, FAccessor&>>& InAttributeAccessors, bool bInMorphTarget);

	protected:
		GLTFCORE_API bool HasAttributeAccessor(const EMeshAttributeType& Type) const;
		GLTFCORE_API const FAccessor& GetAttributeAccessor(const EMeshAttributeType& Type) const;
		
		GLTFCORE_API bool AreAttributeAccessorsValid(bool& bHasData, uint32 ExpectedElementCount) const;

		GLTFCORE_API void HashAttributes(FMD5& MD5) const;

		/**
		 * Feeds which accessors the attributes point at into a running hash, rather than the data those accessors
		 * hold. Absent attributes contribute nothing at all, so an owner that has an attribute never hashes the
		 * same as one that lacks it, and the attribute type is hashed along with the index, so accessor 5 used as
		 * positions is told apart from accessor 5 used as normals.
		 * @see FMesh::GetSignatureHash.
		 */
		GLTFCORE_API void HashAttributeIndices(FMD5& MD5) const;

	private:
		TArray<TPair<EMeshAttributeType, FAccessor&>> AttributeAccessors;
		bool bMorphTarget;
	};

	struct FMorphTarget : FAttributeAccessors
	{
		GLTFCORE_API FMorphTarget(const TArray<TPair<EMeshAttributeType, FAccessor&>>& InAttributeAccessors /*Displacements and Deltas*/);

		GLTFCORE_API bool IsValid(uint32 ExpectedElementCount) const;
		GLTFCORE_API FMD5Hash GetHash() const;

		/**
		 * Hash of which accessors this morph target displaces from, no displacement data is read.
		 * @see FMesh::GetSignatureHash.
		 */
		GLTFCORE_API FMD5Hash GetSignatureHash() const;

		bool HasPositionDisplacements() const { return HasAttributeAccessor(EMeshAttributeType::POSITION); };
		GLTFCORE_API void GetPositionDisplacements(TArray<FVector3f>& Buffer) const;
		GLTFCORE_API int32 GetNumberOfPositionDisplacements() const;

		bool HasNormalDisplacements() const { return HasAttributeAccessor(EMeshAttributeType::NORMAL); };
		GLTFCORE_API void GetNormalDisplacements(TArray<FVector3f>& Buffer) const;
		GLTFCORE_API int32 GetNumberOfNormalDisplacements() const;

		bool HasTangentDisplacements() const { return HasAttributeAccessor(EMeshAttributeType::TANGENT); };
		GLTFCORE_API void GetTangentDisplacements(TArray<FVector4f>& Buffer) const;
		GLTFCORE_API int32 GetNumberOfTangentDisplacements() const;

		GLTFCORE_API bool HasTexCoordDisplacements(uint32 Index) const;
		GLTFCORE_API void GetTexCoordDisplacements(uint32 Index, TArray<FVector2f>& Buffer) const;
		GLTFCORE_API int32 GetNumberOfTexCoordDisplacements(uint32 Index) const;

		bool HasColorDeltas() const { return HasAttributeAccessor(EMeshAttributeType::COLOR_0); };
		GLTFCORE_API void GetColorDeltas(TArray<FVector4f>& Buffer) const;
		GLTFCORE_API int32 GetNumberOfColorDeltas() const;
	};

	struct FPrimitive : FAttributeAccessors
	{
		enum class EMode
		{
			// valid but unsupported
			Points    = 0,
			Lines     = 1,
			LineLoop  = 2,
			LineStrip = 3,
			// initially supported
			Triangles = 4,
			TriangleStrip = 5,
			TriangleFan   = 6,

			//
			Unknown = 7
		};

		static GLTFCORE_API const TArray<EMode> SupportedModes;
		static GLTFCORE_API FString ToString(const EMode& Mode);

		const EMode Mode;
		const int32 MaterialIndex;
		TArray<FVariantMapping>	VariantMappings;

		TMap<FString, FString> Extras;

		// Set when KHR_draco_mesh_compression data is unusable and there is no uncompressed fallback; the primitive is then invalid.
		bool bDracoDecodeFailed = false;

		GLTFCORE_API FPrimitive(EMode InMode, int32 InMaterial, const FAccessor& InIndices, const TArray<TPair<EMeshAttributeType, FAccessor&>>& InAttributeAccessors);

		GLTFCORE_API void GenerateIsValidCache();
		GLTFCORE_API bool IsValid() const;
		GLTFCORE_API FMD5Hash GetHash() const;

		/**
		 * Hash of everything that makes this primitive's geometry what it is, including its morph targets, except
		 * for its material assignment. Accessor indices only, no vertex data is read: two primitives that hash the
		 * same are taken to point at the very same buffers, so the only difference left is the material they use.
		 * @see FMesh::GetSignatureHash.
		 */
		GLTFCORE_API FMD5Hash GetSignatureHash() const;

		bool HasPositions() const { return HasAttributeAccessor(EMeshAttributeType::POSITION); }
		bool HasNormals() const { return HasAttributeAccessor(EMeshAttributeType::NORMAL); }
		bool HasTangents() const { return HasAttributeAccessor(EMeshAttributeType::TANGENT); }
		GLTFCORE_API bool HasTexCoords(uint32 Index) const;
		bool HasColors() const { return HasAttributeAccessor(EMeshAttributeType::COLOR_0); }
		bool HasJointWeights() const { return GetNumberOfJointWeightSets() > 0; }

		GLTFCORE_API void GetPositions(TArray<FVector3f>& Buffer) const;
		GLTFCORE_API void GetNormals(TArray<FVector3f>& Buffer) const;
		GLTFCORE_API void GetTangents(TArray<FVector4f>& Buffer) const;
		GLTFCORE_API void GetTexCoords(uint32 Index, TArray<FVector2f>& Buffer) const;
		GLTFCORE_API void GetColors(TArray<FVector4f>& Buffer) const;
		GLTFCORE_API void GetJointInfluences(TArray<FJointInfluence>& Buffer) const;

		// The leading JointWeightSets whose accessors are both valid.
		GLTFCORE_API uint32 GetNumberOfJointWeightSets() const;
		GLTFCORE_API void GetJointInfluences(uint32 Index, TArray<FJointInfluence>& Buffer) const;

		GLTFCORE_API FTriangle TriangleVerts(uint32 T) const;
		GLTFCORE_API void      GetTriangleIndices(TArray<uint32>& Buffer) const;

		GLTFCORE_API uint32 VertexCount() const;
		GLTFCORE_API uint32 TriangleCount() const;

		//
		TArray<FMorphTarget> MorphTargets;

		// JOINTS_n/WEIGHTS_n, indexed by n. glTF doesn't limit the number of sets.
		TArray<FJointWeightSet> JointWeightSets;

		//
		uint32 GetIndicesAccessorIndex() { return Indices.AccessorIndex; }
		uint32 GetAttributeAccessorIndex(const EMeshAttributeType& Type) { return GetAttributeAccessor(Type).AccessorIndex; }

	private:
		bool IsValidPrivate() const;

		// index buffer
		const FAccessor& Indices;

		//Validity cache:
		TOptional<bool> bIsValidCache;
	};


	struct FMesh
	{
		FString				Name;
		TArray<FPrimitive>	Primitives;

		TArray<float>		MorphTargetWeights;
		TArray<FString>		MorphTargetNames;

		// Morph target names exactly as the file authored them, empty when it named none. MorphTargetNames starts
		// out holding these as well, until FAsset::GenerateNames replaces or completes them with names that are
		// unique across meshes by construction - which is why an identity test has to read these instead.
		// @see GetSignatureHash.
		TArray<FString>		AuthoredMorphTargetNames;

		TMap<FString, FString> Extras;

		FString				UniqueId; //will be generated in FAsset::GenerateNames

		// Index of the mesh whose geometry this one shares, or INDEX_NONE when this mesh's geometry is not shared
		// with any other mesh. Set on every member of a sharing group, including the group's source mesh (where it
		// equals that mesh's own index), so IsSharedGeometry() answers both "is this shared" and "which mesh is
		// the source". Meshes only ever end up in a group if the sole difference between them is which materials
		// their primitives use, and only if a material override per slot of the source can express that difference:
		// a member may use fewer materials than the source, never more finely placed ones.
		int32				SourceMeshIndex = INDEX_NONE; //will be generated in FAsset::GenerateNames

		bool IsSharedGeometry() const { return SourceMeshIndex != INDEX_NONE; }

		/**
		 * Hash of everything that makes this mesh what it is, except for which materials its primitives use, so
		 * that two meshes differing only in their materials hash the same. Unlike GetHash() no vertex data is
		 * read, it is the accessor indices the primitives point at that are hashed.
		 * Primitive order is part of it, as it decides both the vertex order of the mesh description and the
		 * material slot ordinals: two meshes holding the same primitives in a different order do not hash the
		 * same and are not shared.
		 *
		 * Morph targets are covered by which accessors they displace from and by AuthoredMorphTargetNames, as an
		 * instantiation addresses them by name.
		 *
		 * @note MorphTargetWeights are not covered: a node is free to override them, so two meshes that disagree
		 *       on them are still interchangeable. @see FAsset::ResolveSharedMeshGeometry.
		 * @note Two meshes hashing the same are candidates for sharing, not necessarily shareable: their material
		 *       slots still have to let one of them stand in for the other, which is a question this hash
		 *       deliberately has no answer to. @see FAsset::ResolveSharedMeshGeometry.
		 */
		GLTFCORE_API FMD5Hash GetSignatureHash() const;

		/**
		 * The material index each of this mesh's material slots uses, indexed by slot ordinal: the primitives'
		 * material indices deduplicated, in the order the primitives first ask for them. Skips primitives that
		 * fail IsValid() and keeps an INDEX_NONE entry if there is one, so there is exactly one entry here per
		 * polygon group FMeshFactory::FillMeshDescription creates for this mesh. IndexOfByKey() therefore answers
		 * "which slot does this primitive draw into".
		 *
		 * @note First appearance order is load bearing, do not sort. Resolving each mesh's primitives against its
		 *       own slot list is what makes two meshes' slots comparable at all, whatever their material indices
		 *       happen to be: primitive materials [0, 1, 0] and [3, 2, 3] both hand out slots [0, 1, 0]. Ranking
		 *       the slots by material index instead would turn the second into [1, 0, 1] and read a difference
		 *       into two meshes that have none. @see FAsset::ResolveSharedMeshGeometry.
		 */
		GLTFCORE_API void GetSlotOrderedMaterialIndices(TArray<int32>& OutSlotMaterialIndices) const;

		bool HasNormals() const;
		bool HasTangents() const;
		bool HasTexCoords(uint32 Index) const;
		bool HasColors() const;
		bool HasJointWeights() const;

		void GenerateIsValidCache(bool GenerateIsValidCacheForPrimitives = true);
		bool IsValid() const;
		GLTFCORE_API FMD5Hash GetHash() const;

		GLTFCORE_API int32 NumberOfMorphTargetsPerPrimitive() const;

	private:
		bool IsValidPrivate() const;
		//Validity cache:
		TOptional<bool> bIsValidCache;
	};

	//

	inline bool FMesh::HasNormals() const
	{
		return Primitives.FindByPredicate([](const FPrimitive& Prim) { return Prim.HasNormals(); }) != nullptr;
	}

	inline bool FMesh::HasTangents() const
	{
		return Primitives.FindByPredicate([](const FPrimitive& Prim) { return Prim.HasTangents(); }) != nullptr;
	}

	inline bool FMesh::HasTexCoords(uint32 Index) const
	{
		return Primitives.FindByPredicate([Index](const FPrimitive& Prim) { return Prim.HasTexCoords(Index); }) != nullptr;
	}

	inline bool FMesh::HasColors() const
	{
		return Primitives.FindByPredicate([](const FPrimitive& Prim) { return Prim.HasColors(); }) != nullptr;
	}

	inline bool FMesh::HasJointWeights() const
	{
		const bool Result = Primitives.FindByPredicate([](const auto& Prim) { return Prim.HasJointWeights(); }) != nullptr;

		if (Result)
		{
			// According to spec, *all* primitives of a skinned mesh must have joint weights.
			int32 Count = 0;
			for (const FPrimitive& Prim : Primitives)
			{
				Count += Prim.HasJointWeights();
			}
			ensure(Primitives.Num() == Count);
		}

		return Result;
	}

	inline void FMesh::GenerateIsValidCache(bool GenerateIsValidCacheForPrimitives)
	{
		if (GenerateIsValidCacheForPrimitives)
		{
			for (FPrimitive& Primitive : Primitives)
			{
				Primitive.GenerateIsValidCache();
			}
		}

		bIsValidCache = IsValidPrivate();
	}
	inline bool FMesh::IsValid() const
	{
		if (bIsValidCache.IsSet())
		{
			return bIsValidCache.GetValue();
		}
		else
		{
			return IsValidPrivate();
		}
	}

	inline bool FMesh::IsValidPrivate() const
	{
		//Validate Primitives:
		bool bIsValid = Primitives.FindByPredicate([](const FPrimitive& Prim) { return !Prim.IsValid(); }) == nullptr;

		//if MorphTargetNames are not set, but mesh has morph targets (which is likely), this will generate isValid false;
		//IsValidCache will have to be (re-)generated post FAsset::GenerateNames (which is called at the end of GLTF::FReader) to overcome this issue.

		//Validate Morph Target Names and Morph Target Weights:
		if ((MorphTargetNames.Num() > 0) && (MorphTargetWeights.Num() > 0))
		{
			if (MorphTargetNames.Num() != MorphTargetWeights.Num())
			{
				bIsValid = false;
			}
		}

		//Validate Morph Target (and Morph Target Names) Counts:
		int32 MorphTargetCounter = MorphTargetNames.Num();

		for (const FPrimitive& Primitive : Primitives)
		{
			if (MorphTargetCounter != Primitive.MorphTargets.Num())
			{
				bIsValid = false;
				break;
			}
		}

		return bIsValid;
	}

}  // namespace GLTF

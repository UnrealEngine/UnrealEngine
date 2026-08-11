// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BoneWeights.h"
#include "IndexTypes.h"

#include "Containers/StaticArray.h"

#include "UObject/SoftObjectPath.h"

namespace UE::Geometry
{
	class FDynamicMesh3;
}

class UMaterialInterface;
class FGeometryCollection;
class USkeletalMesh;
class UStaticMesh;

struct FMeshDescription;

namespace PV::Export
{
	using TBoneNameType = TCHAR;
	constexpr int32 BoneNameLen = 14;
	constexpr int32 MaxNumUVChannels = 3;

	// Change to PLATFORM_CACHE_LINE_SIZE if performance gain is considerable.
	// This would eliminate cross thread cache invalidations. But would also waste memory space as bytes would be padded to make structs multiple of 64
	constexpr auto StructAlignment = 32;

	struct alignas(StructAlignment) FPVMeshVertex
	{
		// Position of the Vertex
		FVector3d Position;

		// Count of the Weights Array
		int32 NumWeights;

		// Bone Weights for the vertex. Max of 8
		TStaticArray<UE::AnimationCore::FBoneWeight, 8> Weights;
	};

	struct alignas(StructAlignment) FPVMeshVertexInstance
	{
		// Original Vertex Index for this Vertex Instance
		int32 ParentVertex;

		// Normal for the Vertex Instance
		FVector3d Normal;

		// Tangent for the Vertex Instance 
		FVector4d Tangent;
	};

	struct alignas(StructAlignment) FPVMeshTriangle
	{
		// Vertex Indices for the Triangle
		UE::Geometry::FIndex3i Indices;

		// Vertex Instance Indices for the Triangle
		UE::Geometry::FIndex3i VertexInstanceIndices;

		// UV Indices for the Triangle
		UE::Geometry::FIndex3i UVIndices[MaxNumUVChannels] = {};

		// Material for the Triangle
		int32 MaterialID;
	};

	struct alignas(StructAlignment) FPVMeshBone
	{
		// Bone Name
		FName BoneName;

		// Parent Index for the current bone
		int32 BoneParent = INDEX_NONE;

		// World-space Bone Transform
		FTransform BoneTransform = FTransform::Identity;
	};

	struct FCopyToMeshOptions
	{
		// Copy bones to the output Mesh
		bool bCopyBones = true;

		// Force Empty the Mesh before copying
		bool bForceEmpty = false;
	};

	enum class EBoneParentCopyBehavior
	{
		CreateRootBones,
		UseRootBoneAsParent,
		UseClosestBoneAsParent,
		UseBoneParents,
	};

	struct FAppendFromMeshOptions
	{
		// Transform for each source data entry
		TArray<FTransform> InstanceTransforms;

		// Copy all bones from source data
		bool bCopyBones = true;

		// Create a default root point at the origin of the mesh in case bone hierarchy is not available in source data or bCopyBones is false
		bool bCreateDefaultBoneHierarchy = true;

		// How root bones from source data(s) are parented to the available bones
		EBoneParentCopyBehavior BoneParentCopyBehavior = EBoneParentCopyBehavior::UseRootBoneAsParent;

		// Bone parents for each root bone in each source data entry.
		// Only works when BoneParentCopyBehavior is set to EBoneParentCopyBehavior::UseBoneParents
		TArray<int32> BoneParents;

		// Materials for each source data entry
		TArray<TArray<FSoftObjectPath>> InstanceMaterials;

		// Prefix to append to bone names
		FString BoneNamePrefix = "Bone";

		void SetTransform(const FTransform& InTransform, const int32 Index = 0)
		{
			if (!InstanceTransforms.IsValidIndex(Index))
			{
				InstanceTransforms.SetNum(Index + 1);
			}
			InstanceTransforms[Index] = InTransform;
		}

		const FTransform& GetTransform(const int32 Index = 0) const
		{
			return InstanceTransforms.IsValidIndex(Index) ? InstanceTransforms[Index] : FTransform::Identity;
		}

		void SetParentBone(const int32 ParentBoneIndex, const int32 Index = 0)
		{
			if (!BoneParents.IsValidIndex(Index))
			{
				BoneParents.SetNum(Index + 1);
			}
			BoneParents[Index] = ParentBoneIndex;
		}

		int32 GetParentBone(const int32 Index = 0) const
		{
			return BoneParents.IsValidIndex(Index) ? BoneParents[Index] : INDEX_NONE;
		}

		void SetMaterials(const TArray<FSoftObjectPath>& Materials, const int32 Index = 0)
		{
			if (!InstanceMaterials.IsValidIndex(Index))
			{
				InstanceMaterials.SetNum(Index + 1);
			}
			InstanceMaterials[Index] = Materials;
		}

		const TArray<FSoftObjectPath>& GetMaterials(const int32 Index = 0) const
		{
			static TArray<FSoftObjectPath> DefaultEmptyMaterials;
			return InstanceMaterials.IsValidIndex(Index) ? InstanceMaterials[Index] : DefaultEmptyMaterials;
		}
	};

	class FPVMeshBuffer
	{
	public:
		FPVMeshBuffer() = default;
		FPVMeshBuffer(FPVMeshBuffer const&) = default;
		FPVMeshBuffer(FPVMeshBuffer&&) = default;
		FPVMeshBuffer& operator=(FPVMeshBuffer const&) = default;
		FPVMeshBuffer& operator=(FPVMeshBuffer&&) = default;
		~FPVMeshBuffer() = default;

		void CopyToStaticMesh(TObjectPtr<UStaticMesh> InStaticMesh, int32 LODIndex = 0);
		void CopyToSkeletalMesh(TObjectPtr<USkeletalMesh> InSkeletalMesh, int32 LODIndex = 0);

		void CopyToMeshDescription(FMeshDescription* InMeshDescription, const FCopyToMeshOptions Options = {});

		void AppendFromMeshDescription(
			FMeshDescription* const InMeshDescription,
			const FAppendFromMeshOptions& Options
		);
		void AppendFromMeshDescriptions(
			const TArray<TSharedPtr<FMeshDescription>>& InMeshDescriptions,
			const FAppendFromMeshOptions& Options
		);
		void AppendFromGeometryCollection(
			const FGeometryCollection& InCollection,
			const FAppendFromMeshOptions& Options
		);

		void SetNumVertices(const int32 NumVertices);
		void SetNumTriangles(const int32 NumTriangles);
		void SetNumVertexInstances(const int32 NumVertexInstances);
		void SetNumBones(const int32 NumBones);

		void SetBufferSizes(
			const int32 NumVertices,
			const int32 NumTriangles,
			const int32 NumVertexInstances,
			const int32 NumBones = 0
		);

		const TArray<FPVMeshVertex>& GetVertices();
		const TArray<FPVMeshVertexInstance>& GetVertexInstances();
		const TArray<FPVMeshTriangle>& GetTriangles();
		const TArray<FPVMeshBone>& GetBones();

		int32 NumVertices() const;
		int32 NumTriangles() const;
		int32 NumVertexInstances() const;
		int32 NumBones() const;
		int32 NumMaterials() const;

		const TArray<FSoftObjectPath>& GetUniqueMaterials() const;
		int32 AddUniqueMaterial(const FSoftObjectPath& Material);

		int32 GetNumUVChannels();
		void SetNumUVChannels(const int32 InNumUVChannels);
		TArray<FVector2d>& GetUVs(int32 Index = 0);

		void SetVertexPosition(const int32 Index, const FVector3d& Position);
		void SetVertexBoneWeights(const int32 Index, const TArrayView<const UE::AnimationCore::FBoneWeight> InWeights);
		void SetVertex(const int32 Index, const FPVMeshVertex& Vertex);

		void SetVertexInstanceNormal(const int32 Index, const FVector3d& Normal);
		void SetVertexInstanceParent(const int32 Index, const int32 ParentVertexIndex);
		void SetVertexInstance(const int32 Index, const FPVMeshVertexInstance& Instance);

		void SetTriangleVertexInstances(const int32 Index, const UE::Geometry::FIndex3i& VertexInstanceIndices);
		void SetTriangleVertices(const int32 Index, const UE::Geometry::FIndex3i& VertexIndices);
		void SetTriangleMaterialID(const int32 Index, const int32 MaterialID);
		void SetTriangle(const int32 Index, const FPVMeshTriangle& Triangle);

		void SetBoneName(const int32 Index, const FStringView Name);
		void SetBoneParent(const int32 Index, int32 ParentBoneIndex);
		void SetBoneTransform(const int32 Index, const FTransform& Transform);
		void SetBone(const int32 Index, const FPVMeshBone& Bone);

		void EnableBones(const bool bCreateDefaultRootBone = false);
		void DisableBones();

	protected:
		int32 GetRootBoneIndex();

	private:
		TArray<FPVMeshVertex> Vertices;
		TArray<FPVMeshVertexInstance> VertexInstances;
		TArray<FPVMeshTriangle> Triangles;
		TArray<FVector2d> UVs[MaxNumUVChannels];
		TArray<FPVMeshBone> Bones;

		int32 NumUVChannels = 0;

		TArray<FSoftObjectPath> UniqueMaterials;

		bool bHasBones = false;
	};
}

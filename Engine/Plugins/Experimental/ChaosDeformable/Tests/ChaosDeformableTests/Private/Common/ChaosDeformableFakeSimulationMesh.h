// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "ChaosCloth/ChaosClothingSimulationAccessoryMesh.h"
#include "ChaosCloth/ChaosClothingSimulationMesh.h"
#include "ClothVertBoneData.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Math/Transform.h"
#include "SkeletalMeshTypes.h"
#include "Templates/SharedPointer.h"
#include "Templates/Tuple.h"
#include "Templates/UniquePtr.h"

namespace ChaosDeformableTests
{
	/** Hand-authored data for one LOD of a FFakeSimulationMesh. */
	struct FFakeMeshLOD
	{
		TArray<FVector3f> Positions;
		TArray<FVector3f> Normals;
		TArray<uint32> Indices;

		TArray<FName> WeightMapNames;
		TArray<TArray<float>> WeightMaps;
		TMap<FString, TSet<int32>> VertexSets;
		TMap<FString, TSet<int32>> FaceSets;

		// One batch per inner array, as returned by GetTethers
		TArray<TArray<TTuple<int32, int32, float>>> Tethers;

		TArray<FString> MorphTargetNames;
		TArray<TArray<FVector3f>> MorphTargetPositionDeltas;
		TArray<TArray<FVector3f>> MorphTargetTangentZDeltas;
		TArray<TArray<int32>> MorphTargetIndices;

		// Indexed by this LOD's points; must have Positions.Num() entries to allow wrap deforming
		TArray<FMeshToMeshVertData> TransitionUpSkinData;
		TArray<FMeshToMeshVertData> TransitionDownSkinData;

		// Accessory meshes share this LOD's topology and skinning, one position and normal array per name
		TArray<FName> AccessoryMeshNames;
		TArray<TArray<FVector3f>> AccessoryMeshPositions;
		TArray<TArray<FVector3f>> AccessoryMeshNormals;

		// Cloth asset collection of this LOD, e.g. carrying the in-asset embedded springs; null when the cloth has none
		TSharedPtr<const FManagedArrayCollection> ManagedArrayCollection;

		int32 AddWeightMap(const FName& Name, TArray<float>&& Values)
		{
			WeightMapNames.Add(Name);
			return WeightMaps.Add(MoveTemp(Values));
		}

		int32 AddMorphTarget(const FString& Name, TArray<int32>&& InIndices, TArray<FVector3f>&& PositionDeltas)
		{
			MorphTargetTangentZDeltas.Emplace_GetRef().SetNumZeroed(PositionDeltas.Num());
			MorphTargetIndices.Add(MoveTemp(InIndices));
			MorphTargetPositionDeltas.Add(MoveTemp(PositionDeltas));
			return MorphTargetNames.Add(Name);
		}

		int32 AddAccessoryMesh(FName Name, TArray<FVector3f>&& InPositions, TArray<FVector3f>&& InNormals)
		{
			check(InPositions.Num() == Positions.Num() && InNormals.Num() == Positions.Num());
			AccessoryMeshPositions.Add(MoveTemp(InPositions));
			AccessoryMeshNormals.Add(MoveTemp(InNormals));
			return AccessoryMeshNames.Add(Name);
		}
	};

	/** Accessory mesh over one FFakeMeshLOD accessory entry, skinned with the owning mesh's bones like the LOD itself. */
	class FFakeAccessoryMesh final : public Chaos::FClothingSimulationAccessoryMesh
	{
	public:
		FFakeAccessoryMesh(const Chaos::FClothingSimulationMesh& InMesh, FName InName, TConstArrayView<FVector3f> InPositions, TConstArrayView<FVector3f> InNormals, TConstArrayView<FClothVertBoneData> InBoneData)
			: FClothingSimulationAccessoryMesh(InMesh, InName)
			, Positions(InPositions)
			, Normals(InNormals)
			, BoneData(InBoneData)
		{
		}

		virtual int32 GetNumPoints() const override { return Positions.Num(); }
		virtual int32 GetNumPatternPoints() const override { return 0; }
		virtual TConstArrayView<FVector3f> GetPositions() const override { return Positions; }
		virtual TConstArrayView<FVector2f> GetPatternPositions() const override { return TConstArrayView<FVector2f>(); }
		virtual TConstArrayView<FVector3f> GetNormals() const override { return Normals; }
		virtual TConstArrayView<FClothVertBoneData> GetBoneData() const override { return BoneData; }

	private:
		TConstArrayView<FVector3f> Positions;
		TConstArrayView<FVector3f> Normals;
		TConstArrayView<FClothVertBoneData> BoneData;
	};

	/**
	 * Regular grid on the XY plane, normals along +Z. Point (X, Y) has index Y * NumX + X.
	 * Two triangles per quad, wound so the face normals point along +Z.
	 */
	inline FFakeMeshLOD MakeGridLOD(int32 NumX, int32 NumY, float Spacing = 1.f, const FVector3f& Origin = FVector3f::ZeroVector)
	{
		check(NumX >= 2 && NumY >= 2);
		FFakeMeshLOD LOD;
		LOD.Positions.Reserve(NumX * NumY);
		for (int32 Y = 0; Y < NumY; ++Y)
		{
			for (int32 X = 0; X < NumX; ++X)
			{
				LOD.Positions.Add(Origin + FVector3f((float)X * Spacing, (float)Y * Spacing, 0.f));
			}
		}
		LOD.Normals.Init(FVector3f::UnitZ(), LOD.Positions.Num());
		for (int32 Y = 0; Y < NumY - 1; ++Y)
		{
			for (int32 X = 0; X < NumX - 1; ++X)
			{
				const uint32 Index0 = Y * NumX + X;
				const uint32 Index1 = Index0 + 1;
				const uint32 Index2 = Index0 + NumX + 1;
				const uint32 Index3 = Index0 + NumX;
				LOD.Indices.Append({ Index0, Index1, Index2 });
				LOD.Indices.Append({ Index0, Index2, Index3 });
			}
		}
		return LOD;
	}

	/** Mesh-to-mesh skin data mapping each point of the target LOD onto the source vertex of the same index (identity wrap). */
	inline TArray<FMeshToMeshVertData> MakeIdentityTransitionSkinData(int32 NumPoints)
	{
		TArray<FMeshToMeshVertData> SkinData;
		SkinData.SetNum(NumPoints);
		for (int32 Index = 0; Index < NumPoints; ++Index)
		{
			FMeshToMeshVertData& VertData = SkinData[Index];
			VertData.PositionBaryCoordsAndDist = FVector4f(1.f, 0.f, 0.f, 0.f);
			VertData.NormalBaryCoordsAndDist = FVector4f(1.f, 0.f, 0.f, 0.f);
			VertData.TangentBaryCoordsAndDist = FVector4f(1.f, 0.f, 0.f, 0.f);
			VertData.SourceMeshVertIndices[0] = (uint16)Index;
			VertData.SourceMeshVertIndices[1] = (uint16)Index;
			VertData.SourceMeshVertIndices[2] = (uint16)Index;
			VertData.SourceMeshVertIndices[3] = 0;
			VertData.Weight = 1.f;
		}
		return SkinData;
	}

	/**
	 * Test-only FClothingSimulationMesh backed by in-memory LODs. Every point is fully skinned to a single identity bone,
	 * so the skinned pose is the bind pose with only the component transform applied. LOD index and transforms are
	 * settable between solver updates.
	 */
	class FFakeSimulationMesh final : public Chaos::FClothingSimulationMesh
	{
	public:
		explicit FFakeSimulationMesh(TArray<FFakeMeshLOD>&& InLODs, const FString& InDebugName = TEXT("FakeSimulationMesh"))
			: FClothingSimulationMesh(InDebugName)
			, LODs(MoveTemp(InLODs))
		{
			// ChaosCloth skinning has no empty bone map fallback, so bind everything to one identity bone
			BoneMap.Add(0);
			BoneTransforms.Add(FTransform::Identity);
			RefToLocalMatrices.Add(FMatrix44f::Identity);
			BoneData.SetNum(LODs.Num());
			for (int32 LODIndexToBind = 0; LODIndexToBind < LODs.Num(); ++LODIndexToBind)
			{
				BoneData[LODIndexToBind].SetNum(LODs[LODIndexToBind].Positions.Num());
				for (FClothVertBoneData& VertBoneData : BoneData[LODIndexToBind])
				{
					VertBoneData.NumInfluences = 1;
					VertBoneData.BoneIndices[0] = 0;
					VertBoneData.BoneWeights[0] = 1.f;
				}
			}
			AccessoryMeshes.SetNum(LODs.Num());
			for (int32 LODIndexToBind = 0; LODIndexToBind < LODs.Num(); ++LODIndexToBind)
			{
				const FFakeMeshLOD& LOD = LODs[LODIndexToBind];
				for (int32 AccessoryIndex = 0; AccessoryIndex < LOD.AccessoryMeshNames.Num(); ++AccessoryIndex)
				{
					AccessoryMeshes[LODIndexToBind].Add(MakeUnique<FFakeAccessoryMesh>(*this, LOD.AccessoryMeshNames[AccessoryIndex],
						LOD.AccessoryMeshPositions[AccessoryIndex], LOD.AccessoryMeshNormals[AccessoryIndex], BoneData[LODIndexToBind]));
				}
			}
		}

		virtual ~FFakeSimulationMesh() override = default;

		void SetLODIndex(int32 InLODIndex) { LODIndex = InLODIndex; }
		void SetComponentToWorldTransform(const FTransform& InTransform) { ComponentToWorldTransform = InTransform; }
		void SetReferenceBoneTransform(const FTransform& InTransform) { ReferenceBoneTransform = InTransform; }
		/** Use a separate bone for the reference space rotation, as a cloth asset with a rotation reference bone does. INDEX_NONE uses the reference bone. */
		void SetRotationReferenceBone(int32 InBoneIndex, const FTransform& InTransform)
		{
			RotationReferenceBoneIndex = InBoneIndex;
			RotationReferenceBoneTransform = InTransform;
		}
		FFakeMeshLOD& GetLOD(int32 InLODIndex) { return LODs[InLODIndex]; }

		virtual int32 GetNumLODs() const override { return LODs.Num(); }
		virtual int32 GetLODIndex() const override { return LODIndex; }
		virtual int32 GetOwnerLODIndex(int32 InLODIndex) const override { return InLODIndex; }
		virtual bool IsValidLODIndex(int32 InLODIndex) const override { return LODs.IsValidIndex(InLODIndex); }
		virtual int32 GetNumPoints(int32 InLODIndex) const override { return IsValidLODIndex(InLODIndex) ? LODs[InLODIndex].Positions.Num() : 0; }
		virtual int32 GetNumPatternPoints(int32 InLODIndex) const override { return 0; }

		virtual TConstArrayView<FVector3f> GetPositions(int32 InLODIndex) const override
		{
			return IsValidLODIndex(InLODIndex) ? TConstArrayView<FVector3f>(LODs[InLODIndex].Positions) : TConstArrayView<FVector3f>();
		}

		virtual TConstArrayView<FVector2f> GetPatternPositions(int32 InLODIndex) const override { return TConstArrayView<FVector2f>(); }

		virtual TConstArrayView<FVector3f> GetNormals(int32 InLODIndex) const override
		{
			return IsValidLODIndex(InLODIndex) ? TConstArrayView<FVector3f>(LODs[InLODIndex].Normals) : TConstArrayView<FVector3f>();
		}

		virtual TConstArrayView<uint32> GetIndices(int32 InLODIndex) const override
		{
			return IsValidLODIndex(InLODIndex) ? TConstArrayView<uint32>(LODs[InLODIndex].Indices) : TConstArrayView<uint32>();
		}

		virtual TConstArrayView<uint32> GetPatternIndices(int32 InLODIndex) const override { return TConstArrayView<uint32>(); }
		virtual TConstArrayView<uint32> GetPatternToWeldedIndices(int32 InLODIndex) const override { return TConstArrayView<uint32>(); }

		virtual TArray<FName> GetWeightMapNames(int32 InLODIndex) const override
		{
			return IsValidLODIndex(InLODIndex) ? LODs[InLODIndex].WeightMapNames : TArray<FName>();
		}

		virtual TMap<FString, int32> GetWeightMapIndices(int32 InLODIndex) const override
		{
			TMap<FString, int32> Indices;
			if (IsValidLODIndex(InLODIndex))
			{
				for (int32 Index = 0; Index < LODs[InLODIndex].WeightMapNames.Num(); ++Index)
				{
					Indices.Add(LODs[InLODIndex].WeightMapNames[Index].ToString(), Index);
				}
			}
			return Indices;
		}

		virtual TArray<TConstArrayView<Chaos::FRealSingle>> GetWeightMaps(int32 InLODIndex) const override
		{
			TArray<TConstArrayView<Chaos::FRealSingle>> Views;
			if (IsValidLODIndex(InLODIndex))
			{
				for (const TArray<float>& WeightMap : LODs[InLODIndex].WeightMaps)
				{
					Views.Add(WeightMap);
				}
			}
			return Views;
		}

		virtual TMap<FString, const TSet<int32>*> GetVertexSets(int32 InLODIndex) const override
		{
			return IsValidLODIndex(InLODIndex) ? MakeSetPointerMap(LODs[InLODIndex].VertexSets) : TMap<FString, const TSet<int32>*>();
		}

		virtual TMap<FString, const TSet<int32>*> GetFaceSets(int32 InLODIndex) const override
		{
			return IsValidLODIndex(InLODIndex) ? MakeSetPointerMap(LODs[InLODIndex].FaceSets) : TMap<FString, const TSet<int32>*>();
		}

		virtual TMap<FString, TConstArrayView<int32>> GetFaceIntMaps(int32 InLODIndex) const override { return TMap<FString, TConstArrayView<int32>>(); }

		virtual TArray<TConstArrayView<TTuple<int32, int32, float>>> GetTethers(int32 InLODIndex, bool bUseGeodesicTethers) const override
		{
			TArray<TConstArrayView<TTuple<int32, int32, float>>> Batches;
			if (IsValidLODIndex(InLODIndex))
			{
				for (const TArray<TTuple<int32, int32, float>>& Batch : LODs[InLODIndex].Tethers)
				{
					Batches.Add(Batch);
				}
			}
			return Batches;
		}

		virtual int32 GetReferenceBoneIndex() const override { return INDEX_NONE; }
		virtual FTransform GetReferenceBoneTransform() const override { return ReferenceBoneTransform; }
		virtual int32 GetRotationReferenceBoneIndex() const override { return RotationReferenceBoneIndex; }
		virtual FTransform GetRotationReferenceBoneTransform() const override { return RotationReferenceBoneIndex != INDEX_NONE ? RotationReferenceBoneTransform : ReferenceBoneTransform; }
		virtual const TArray<FTransform>& GetBoneTransforms() const override { return BoneTransforms; }
		virtual const FTransform& GetComponentToWorldTransform() const override { return ComponentToWorldTransform; }
		virtual const TArray<FMatrix44f>& GetRefToLocalMatrices() const override { return RefToLocalMatrices; }
		virtual TConstArrayView<int32> GetBoneMap() const override { return BoneMap; }

		virtual TConstArrayView<FClothVertBoneData> GetBoneData(int32 InLODIndex) const override
		{
			return BoneData.IsValidIndex(InLODIndex) ? TConstArrayView<FClothVertBoneData>(BoneData[InLODIndex]) : TConstArrayView<FClothVertBoneData>();
		}

		virtual TConstArrayView<FMeshToMeshVertData> GetTransitionUpSkinData(int32 InLODIndex) const override
		{
			return IsValidLODIndex(InLODIndex) ? TConstArrayView<FMeshToMeshVertData>(LODs[InLODIndex].TransitionUpSkinData) : TConstArrayView<FMeshToMeshVertData>();
		}

		virtual TConstArrayView<FMeshToMeshVertData> GetTransitionDownSkinData(int32 InLODIndex) const override
		{
			return IsValidLODIndex(InLODIndex) ? TConstArrayView<FMeshToMeshVertData>(LODs[InLODIndex].TransitionDownSkinData) : TConstArrayView<FMeshToMeshVertData>();
		}

		virtual int32 FindMorphTargetByName(int32 InLODIndex, const FString& Name) const override
		{
			return IsValidLODIndex(InLODIndex) ? LODs[InLODIndex].MorphTargetNames.Find(Name) : INDEX_NONE;
		}

		virtual TConstArrayView<FString> GetAllMorphTargetNames(int32 InLODIndex) const override
		{
			return IsValidLODIndex(InLODIndex) ? TConstArrayView<FString>(LODs[InLODIndex].MorphTargetNames) : TConstArrayView<FString>();
		}

		virtual TConstArrayView<FVector3f> GetMorphTargetPositionDeltas(int32 InLODIndex, int32 MorphTargetIndex) const override
		{
			return IsValidMorphTarget(InLODIndex, MorphTargetIndex) ? TConstArrayView<FVector3f>(LODs[InLODIndex].MorphTargetPositionDeltas[MorphTargetIndex]) : TConstArrayView<FVector3f>();
		}

		virtual TConstArrayView<FVector3f> GetMorphTargetTangentZDeltas(int32 InLODIndex, int32 MorphTargetIndex) const override
		{
			return IsValidMorphTarget(InLODIndex, MorphTargetIndex) ? TConstArrayView<FVector3f>(LODs[InLODIndex].MorphTargetTangentZDeltas[MorphTargetIndex]) : TConstArrayView<FVector3f>();
		}

		virtual TConstArrayView<int32> GetMorphTargetIndices(int32 InLODIndex, int32 MorphTargetIndex) const override
		{
			return IsValidMorphTarget(InLODIndex, MorphTargetIndex) ? TConstArrayView<int32>(LODs[InLODIndex].MorphTargetIndices[MorphTargetIndex]) : TConstArrayView<int32>();
		}

		virtual TConstArrayView<FName> GetAllAccessoryMeshNames(int32 InLODIndex) const override
		{
			return IsValidLODIndex(InLODIndex) ? TConstArrayView<FName>(LODs[InLODIndex].AccessoryMeshNames) : TConstArrayView<FName>();
		}

		virtual TSharedPtr<const FManagedArrayCollection> GetManagedArrayCollection(int32 InLODIndex) const override
		{
			return IsValidLODIndex(InLODIndex) ? LODs[InLODIndex].ManagedArrayCollection : TSharedPtr<const FManagedArrayCollection>();
		}

		virtual const Chaos::FClothingSimulationAccessoryMesh* GetAccessoryMesh(int32 InLODIndex, const FName& AccessoryMeshName) const override
		{
			const int32 AccessoryIndex = IsValidLODIndex(InLODIndex) ? LODs[InLODIndex].AccessoryMeshNames.Find(AccessoryMeshName) : INDEX_NONE;
			return AccessoryIndex != INDEX_NONE ? AccessoryMeshes[InLODIndex][AccessoryIndex].Get() : nullptr;
		}

	private:
		static TMap<FString, const TSet<int32>*> MakeSetPointerMap(const TMap<FString, TSet<int32>>& Sets)
		{
			TMap<FString, const TSet<int32>*> Pointers;
			for (const TPair<FString, TSet<int32>>& Set : Sets)
			{
				Pointers.Add(Set.Key, &Set.Value);
			}
			return Pointers;
		}

		bool IsValidMorphTarget(int32 InLODIndex, int32 MorphTargetIndex) const
		{
			return IsValidLODIndex(InLODIndex) && LODs[InLODIndex].MorphTargetNames.IsValidIndex(MorphTargetIndex);
		}

		TArray<FFakeMeshLOD> LODs;
		int32 LODIndex = 0;
		FTransform ComponentToWorldTransform = FTransform::Identity;
		FTransform ReferenceBoneTransform = FTransform::Identity;
		int32 RotationReferenceBoneIndex = INDEX_NONE;
		FTransform RotationReferenceBoneTransform = FTransform::Identity;
		TArray<int32> BoneMap;
		TArray<FTransform> BoneTransforms;
		TArray<FMatrix44f> RefToLocalMatrices;
		TArray<TArray<FClothVertBoneData>> BoneData;
		TArray<TArray<TUniquePtr<FFakeAccessoryMesh>>> AccessoryMeshes;
	};
}

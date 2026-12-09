// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "ChaosCloth/ChaosClothingSimulationMesh.h"

#define UE_API CHAOSCLOTHASSETENGINE_API

class UChaosClothAsset;
struct FChaosDeformableSimulationModelBase;

namespace UE::Chaos::ClothAsset
{
	struct FClothSimulationContext;
	class FCollectionClothConstFacade;
	class FClothSimulationAccessoryMesh;

	class FClothSimulationMesh : public ::Chaos::FClothingSimulationMesh
	{
	public:
		UE_API FClothSimulationMesh(
			const FChaosDeformableSimulationModelBase& InClothSimulationModel,
			const FClothSimulationContext& InClothSimulationContext,
			const TArray<TSharedRef<const FManagedArrayCollection>>& InManagedArrayCollections,
			const FString& DebugName);

		UE_API virtual ~FClothSimulationMesh() override;

		FClothSimulationMesh(const FClothSimulationMesh&) = delete;
		FClothSimulationMesh(FClothSimulationMesh&&) = delete;
		FClothSimulationMesh& operator=(const FClothSimulationMesh&) = delete;
		FClothSimulationMesh& operator=(FClothSimulationMesh&&) = delete;

		//~ Begin FClothingSimulationMesh Interface
		UE_API virtual int32 GetNumLODs() const override;
		UE_API virtual int32 GetLODIndex() const override;
		UE_API virtual int32 GetOwnerLODIndex(int32 LODIndex) const override;
		UE_API virtual bool IsValidLODIndex(int32 LODIndex) const override;
		UE_API virtual int32 GetNumPoints(int32 LODIndex) const override;
		UE_API virtual int32 GetNumPatternPoints(int32 LODIndex) const override;
		UE_API virtual TConstArrayView<FVector3f> GetPositions(int32 LODIndex) const override;
		UE_API virtual TConstArrayView<FVector2f> GetPatternPositions(int32 LODIndex) const override;
		UE_API virtual TConstArrayView<FVector3f> GetNormals(int32 LODIndex) const override;
		UE_API virtual TConstArrayView<uint32> GetIndices(int32 LODIndex) const override;
		UE_API virtual TConstArrayView<uint32> GetPatternIndices(int32 LODIndex) const override;
		UE_API virtual TConstArrayView<uint32> GetPatternToWeldedIndices(int32 LODIndex) const override;
		UE_API virtual TArray<FName> GetWeightMapNames(int32 LODIndex) const override;
		UE_API virtual TMap<FString, int32> GetWeightMapIndices(int32 LODIndex) const override;
		UE_API virtual TArray<TConstArrayView<::Chaos::FRealSingle>> GetWeightMaps(int32 LODIndex) const override;
		UE_API virtual TMap<FString, const TSet<int32>*> GetVertexSets(int32 LODIndex) const override;
		UE_API virtual TMap<FString, const TSet<int32>*> GetFaceSets(int32 LODIndex) const override;
		UE_API virtual TMap<FString, TConstArrayView<int32>> GetFaceIntMaps(int32 LODIndex) const override;
		// Note: there is only one set of tethers stored on ClothSimulationMesh assets
		UE_API virtual TArray<TConstArrayView<TTuple<int32, int32, float>>> GetTethers(int32 LODIndex, bool /*bUseGeodesicTethers*/) const override;
		UE_API virtual int32 GetReferenceBoneIndex() const override;
		UE_API virtual int32 GetRotationReferenceBoneIndex() const override;
		UE_API virtual FTransform GetReferenceBoneTransform() const override;
		UE_API virtual FTransform GetRotationReferenceBoneTransform() const override;
		UE_API virtual const TArray<FTransform>& GetBoneTransforms() const override;
		UE_API virtual const FTransform& GetComponentToWorldTransform() const override;
		UE_API virtual const TArray<FMatrix44f>& GetRefToLocalMatrices() const override;
		UE_API virtual TConstArrayView<int32> GetBoneMap() const override;
		UE_API virtual TConstArrayView<FClothVertBoneData> GetBoneData(int32 LODIndex) const override;
		UE_API virtual TConstArrayView<FMeshToMeshVertData> GetTransitionUpSkinData(int32 LODIndex) const override;
		UE_API virtual TConstArrayView<FMeshToMeshVertData> GetTransitionDownSkinData(int32 LODIndex) const override;
		UE_API virtual TSharedPtr<const FManagedArrayCollection> GetManagedArrayCollection(int32 LODIndex) const override;
		UE_API virtual int32 FindMorphTargetByName(int32 LODIndex, const FString& Name) const override;
		UE_API virtual TConstArrayView<FString> GetAllMorphTargetNames(int32 LODIndex) const override;
		UE_API virtual TConstArrayView<FVector3f> GetMorphTargetPositionDeltas(int32 LODIndex, int32 MorphTargetIndex) const override;
		UE_API virtual TConstArrayView<FVector3f> GetMorphTargetTangentZDeltas(int32 LODIndex, int32 MorphTargetIndex) const override;
		UE_API virtual TConstArrayView<int32> GetMorphTargetIndices(int32 LODIndex, int32 MorphTargetIndex) const override;
		UE_API virtual TConstArrayView<FName> GetAllAccessoryMeshNames(int32 LODIndex) const override;
		UE_API virtual const ::Chaos::FClothingSimulationAccessoryMesh* GetAccessoryMesh(int32 LODIndex, const FName& AccessoryMeshName) const override;
		//~ End FClothingSimulationMesh Interface

	protected:
		/** For subclasses providing their own frame inputs by overriding GetLODIndex, GetBoneTransforms, GetComponentToWorldTransform and GetRefToLocalMatrices. */
		UE_API FClothSimulationMesh(
			const FChaosDeformableSimulationModelBase& InClothSimulationModel,
			const TArray<TSharedRef<const FManagedArrayCollection>>& InManagedArrayCollections,
			const FString& DebugName);

	private:
		FClothSimulationMesh(
			const FChaosDeformableSimulationModelBase& InClothSimulationModel,
			const FClothSimulationContext* InClothSimulationContext,
			const TArray<TSharedRef<const FManagedArrayCollection>>& InManagedArrayCollections,
			const FString& DebugName);

		const FChaosDeformableSimulationModelBase& ClothSimulationModel;
		const FClothSimulationContext* const ClothSimulationContext = nullptr;
		const TArray<TSharedRef<const FManagedArrayCollection>>& ManagedArrayCollections;
		TArray<TSharedRef<FCollectionClothConstFacade>> ClothFacades;
		TArray<TMap<FName,TUniquePtr<FClothSimulationAccessoryMesh>>> AccessoryMeshes;
	};
}

#undef UE_API

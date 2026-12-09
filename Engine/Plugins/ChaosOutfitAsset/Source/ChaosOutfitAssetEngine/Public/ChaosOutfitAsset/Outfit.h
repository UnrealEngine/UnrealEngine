// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ChaosDeformableBase/DeformablePieceBase.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "ReferenceSkeleton.h"

#include "Outfit.generated.h"

#define UE_API CHAOSOUTFITASSETENGINE_API

class FSkeletalMeshRenderData;
class UChaosClothAssetBase;
class UPhysicsAsset;
class USkeletalMesh;
struct FChaosClothSimulationModel;
struct FChaosSizedOutfitSource;
struct FManagedArrayCollection;
struct FSkeletalMaterial;

USTRUCT()
struct FChaosOutfitPiece final : public FChaosDeformablePieceBase
{
	GENERATED_BODY()

	TSharedRef<FChaosClothSimulationModel> ClothSimulationModel;

	UE_API FChaosOutfitPiece();
	UE_API ~FChaosOutfitPiece();
	UE_API FChaosOutfitPiece(
		FName InName, 
		FGuid InAssetGuid, 
		const UPhysicsAsset* InPhysicsAsset, 
		const FChaosClothSimulationModel& InClothSimulationModel, 
		const TArray<TSharedRef<const FManagedArrayCollection>>& InCollections);

	UE_API FChaosOutfitPiece(const UChaosClothAssetBase& ClothAssetBase, int32 ModelIndex);
	FChaosOutfitPiece(const TArray<FChaosOutfitPiece>& Pieces, int32 ModelIndex) : FChaosOutfitPiece(Pieces[ModelIndex]) {}

	UE_API FChaosOutfitPiece(const FChaosOutfitPiece& Other);

	UE_API FChaosOutfitPiece(FChaosOutfitPiece&& Other);

	UE_API FChaosOutfitPiece& operator=(const FChaosOutfitPiece& Other);
	UE_API FChaosOutfitPiece& operator=(FChaosOutfitPiece&& Other);

	UE_API bool Serialize(FArchive& Ar);

	/** Remap the piece's simulation bone indices onto a merged skeleton, called by the shared render data merge. */
	void RemapBoneIndices(const TArray<int32>& BoneMap);
};

namespace UE::Chaos::OutfitAsset
{
	/**
	 * Serialize the per-LOD collections of a piece, shared by the assets assembled from pieces (outfit and deformable assets).
	 * @param PieceName Name used in the cook trim logs.
	 * @param bTrimOnCook Whether to only cook the cloth data needed at runtime, see FClothEngineTools::TrimClothCollectionOnCook. Only valid for cloth collections.
	 */
	UE_API void SerializePieceCollections(FArchive& Ar, TArray<TSharedRef<const FManagedArrayCollection>>& Collections, const FString& PieceName, bool bTrimOnCook);

	/** Serialize the per-LOD collections of the data spanning several pieces (e.g. the springs between pieces). */
	UE_API void SerializeCrossPieceCollections(FArchive& Ar, TArray<TSharedRef<const FManagedArrayCollection>>& Collections);
}

template<>
struct TStructOpsTypeTraits<FChaosOutfitPiece> : public TStructOpsTypeTraitsBase2<FChaosOutfitPiece>
{
	enum
	{
		WithSerializer = true,
	};
};

/**
 * Outfit class to handle the assembly of an outfit asset.
 */
UCLASS(MinimalAPI, BlueprintType)
class UChaosOutfit final : public UObject
{
	GENERATED_BODY()

public:
	UE_API UChaosOutfit(const FObjectInitializer& ObjectInitializer);
	UE_API UChaosOutfit(FVTableHelper& Helper);  // This is declared so we can use TUniquePtr<FClothSimulationModel> with just a forward declare of that class
	UE_API virtual ~UChaosOutfit() override;

	UE_API void Append(const UChaosOutfit& Other, const FString& BodySizeNameFilter = {});

	UE_API void Add(const UChaosClothAssetBase& ClothAssetBase);
	UE_API void Add(const FChaosSizedOutfitSource& SizedOutfitSource, const FGuid& OutfitGuid = FGuid::NewGuid());

	UE_API void CopyTo(
		TArray<FChaosOutfitPiece>& OutPieces,
		FReferenceSkeleton& OutReferenceSkeleton,
		TUniquePtr<FSkeletalMeshRenderData>& OutSkeletalMeshRenderData,
		TArray<FSkeletalMaterial>& OutMaterials,
		FManagedArrayCollection& OutOutfitCollection,
		TArray<TSharedRef<const FManagedArrayCollection>>& OutCrossClothCollections) const;

	UE_DEPRECATED(6.0, "Use the CopyTo overload taking OutCrossClothCollections, this one drops the cross cloth collections.")
	void CopyTo(
		TArray<FChaosOutfitPiece>& OutPieces,
		FReferenceSkeleton& OutReferenceSkeleton,
		TUniquePtr<FSkeletalMeshRenderData>& OutSkeletalMeshRenderData,
		TArray<FSkeletalMaterial>& OutMaterials,
		FManagedArrayCollection& OutOutfitCollection) const
	{
		TArray<TSharedRef<const FManagedArrayCollection>> DroppedCrossClothCollections;
		CopyTo(OutPieces, OutReferenceSkeleton, OutSkeletalMeshRenderData, OutMaterials, OutOutfitCollection, DroppedCrossClothCollections);
	}

	const TArray<FChaosOutfitPiece>& GetPieces() const
	{
		return Pieces;
	}

	TArrayView<FChaosOutfitPiece> GetPieces()
	{
		return Pieces;
	}

	/** Return the collections holding the data spanning pieces (e.g. springs, see FOutfitCrossClothSprings), one per LOD. */
	TArray<TSharedRef<const FManagedArrayCollection>>& GetCrossClothCollections()
	{
		return CrossClothCollections;
	}

	const TArray<FSkeletalMaterial>& GetMaterials() const
	{
		return Materials;
	}

	TArray<FSkeletalMaterial>& GetMaterials()
	{
		return Materials;
	}

	const FManagedArrayCollection& GetOutfitCollection() const
	{
		return OutfitCollection;
	}
	FManagedArrayCollection& GetOutfitCollection()
	{
		return OutfitCollection;
	}

	/** Return the number of LODs (max LOD contained in any piece). */
	UE_API int32 GetNumLods() const;

	/** Return the outfit pieces cloth collections for all LODs. */
	UE_API TArray<TSharedRef<const FManagedArrayCollection>> GetClothCollections(int32 LodIndex) const;

	const FReferenceSkeleton& GetReferenceSkeleton() const
	{
		return ReferenceSkeleton;
	}

	UE_API bool HasBodySize(const FString& SizeName) const;

	/** Serialize a cross cloth collections array, guarded by FFortniteReleaseBranchCustomObjectVersion::ChaosOutfitCrossClothCollections so older assets load without it. */
	static void SerializeCrossClothCollections(FArchive& Ar, TArray<TSharedRef<const FManagedArrayCollection>>& InOutCrossClothCollections);

	//~ Begin UObject interface
	UE_API virtual void Serialize(FArchive& Ar) override;
	//~ End UObject interface

	struct FLODRenderData;
	struct FRenderData;

	template<typename RenderDataType UE_REQUIRES(std::is_same_v<RenderDataType, FSkeletalMeshRenderData> || std::is_same_v<RenderDataType, UChaosOutfit::FRenderData>)>
	static void Init(
		TArray<FChaosOutfitPiece>& OutPieces,
		FReferenceSkeleton& OutReferenceSkeleton,
		TUniquePtr<RenderDataType>& OutSkeletalMeshRenderData,
		TArray<FSkeletalMaterial>& OutMaterials,
		FManagedArrayCollection& OutOutfitCollection,
		TArray<TSharedRef<const FManagedArrayCollection>>& OutCrossClothCollections);

	template<typename RenderDataType UE_REQUIRES(std::is_same_v<RenderDataType, FSkeletalMeshRenderData> || std::is_same_v<RenderDataType, UChaosOutfit::FRenderData>)>
	UE_DEPRECATED(6.0, "Use the Init overload taking OutCrossClothCollections, this one leaves them empty.")
	static void Init(
		TArray<FChaosOutfitPiece>& OutPieces,
		FReferenceSkeleton& OutReferenceSkeleton,
		TUniquePtr<RenderDataType>& OutSkeletalMeshRenderData,
		TArray<FSkeletalMaterial>& OutMaterials,
		FManagedArrayCollection& OutOutfitCollection)
	{
		TArray<TSharedRef<const FManagedArrayCollection>> EmptyCrossClothCollections;
		Init(OutPieces, OutReferenceSkeleton, OutSkeletalMeshRenderData, OutMaterials, OutOutfitCollection, EmptyCrossClothCollections);
	}
private:
	template<typename InRenderDataType, typename OutRenderDataType, typename PiecesType>
	static void Merge(
		const FReferenceSkeleton& InReferenceSkeleton,
		const InRenderDataType* const InRenderData,
		const TArray<FSkeletalMaterial>& InMaterials,
		const FManagedArrayCollection& InOutfitCollection,
		const PiecesType& Pieces,
		const int32 NumPieces,
		TConstArrayView<TSharedRef<const FManagedArrayCollection>> InCrossClothCollections,
		const FString& BodySizeNameFilter,
		TArray<FChaosOutfitPiece>& OutPieces,
		FReferenceSkeleton& OutReferenceSkeleton,
		OutRenderDataType* const OutRenderData,
		TArray<FSkeletalMaterial>& OutMaterials,
		FManagedArrayCollection& OutOutfitCollection,
		TArray<TSharedRef<const FManagedArrayCollection>>& OutCrossClothCollections);

	UPROPERTY()
	TArray<FChaosOutfitPiece> Pieces;

	UPROPERTY()
	TArray<FSkeletalMaterial> Materials;

	UPROPERTY()
	FManagedArrayCollection OutfitCollection;

	FReferenceSkeleton ReferenceSkeleton;

	TUniquePtr<FRenderData> RenderData;

	TArray<TSharedRef<const FManagedArrayCollection>> CrossClothCollections;  // One per LOD, see FOutfitCrossClothSprings
};

#undef UE_API

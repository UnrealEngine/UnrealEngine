// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "GeometryCollection/ManagedArrayCollection.h"
#include "Templates/SharedPointerFwd.h"
#include "UObject/Object.h"
#include "ReferenceSkeleton.h"

#include "Outfit.generated.h"

class FSkeletalMeshRenderData;
class UChaosClothAssetBase;
class UPhysicsAsset;
class USkeletalMesh;
struct FChaosClothSimulationModel;
struct FChaosSizedOutfitSource;
struct FManagedArrayCollection;
struct FSkeletalMaterial;

USTRUCT()
struct CHAOSOUTFITASSETENGINE_API FChaosOutfitPiece final
{
	GENERATED_BODY()

	UPROPERTY()
	FName Name;

	UPROPERTY()
	FGuid AssetGuid;

	UPROPERTY()
	TObjectPtr<const UPhysicsAsset> PhysicsAsset;

	TSharedRef<FChaosClothSimulationModel> ClothSimulationModel;

	TArray<TSharedRef<const FManagedArrayCollection>> Collections;

	FChaosOutfitPiece();
	~FChaosOutfitPiece();
	FChaosOutfitPiece(
		FName InName, 
		FGuid InAssetGuid, 
		const UPhysicsAsset* InPhysicsAsset, 
		const FChaosClothSimulationModel& InClothSimulationModel, 
		const TArray<TSharedRef<const FManagedArrayCollection>>& InCollections);

	FChaosOutfitPiece(const UChaosClothAssetBase& ClothAssetBase, int32 ModelIndex);
	FChaosOutfitPiece(const TArray<FChaosOutfitPiece>& Pieces, int32 ModelIndex) : FChaosOutfitPiece(Pieces[ModelIndex]) {}

	FChaosOutfitPiece(const FChaosOutfitPiece& Other);

	FChaosOutfitPiece(FChaosOutfitPiece&& Other);

	FChaosOutfitPiece& operator=(const FChaosOutfitPiece& Other);
	FChaosOutfitPiece& operator=(FChaosOutfitPiece&& Other);

	bool Serialize(FArchive& Ar);

private:
	friend UChaosOutfit;

	void DeepCopyCollections(const TArray<TSharedRef<const FManagedArrayCollection>>& Other);

	void RemapBoneIndices(const TArray<int32>& BoneMap);
};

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
UCLASS(Experimental, BlueprintType)
class CHAOSOUTFITASSETENGINE_API UChaosOutfit final : public UObject
{
	GENERATED_BODY()

public:
	UChaosOutfit(const FObjectInitializer& ObjectInitializer);
	UChaosOutfit(FVTableHelper& Helper);  // This is declared so we can use TUniquePtr<FClothSimulationModel> with just a forward declare of that class
	virtual ~UChaosOutfit() override;

	void Append(const UChaosOutfit& Other, const FString& BodySizeNameFilter = {});

	void Add(const UChaosClothAssetBase& ClothAssetBase);
	void Add(const FChaosSizedOutfitSource& SizedOutfitSource, const FGuid& OutfitGuid = FGuid::NewGuid());

	void CopyTo(
		TArray<FChaosOutfitPiece>& OutPieces,
		FReferenceSkeleton& OutReferenceSkeleton,
		TUniquePtr<FSkeletalMeshRenderData>& OutSkeletalMeshRenderData,
		TArray<FSkeletalMaterial>& OutMaterials,
		FManagedArrayCollection& OutOutfitCollection) const;

	const TArray<FChaosOutfitPiece>& GetPieces() const
	{
		return Pieces;
	}

	TArray<FChaosOutfitPiece>& GetPieces()
	{
		return Pieces;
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
	int32 GetNumLods() const;

	/** Return the outfit pieces cloth collections for all LODs. */
	TArray<TSharedRef<const FManagedArrayCollection>> GetClothCollections(int32 LodIndex) const;

	const FReferenceSkeleton& GetReferenceSkeleton() const
	{
		return ReferenceSkeleton;
	}

	bool HasBodySize(const FString& SizeName) const;

	//~ Begin UObject interface
	virtual void Serialize(FArchive& Ar) override;
	//~ End UObject interface

	struct FLODRenderData;
	struct FRenderData;

	template<typename RenderDataType UE_REQUIRES(std::is_same_v<RenderDataType, FSkeletalMeshRenderData> || std::is_same_v<RenderDataType, UChaosOutfit::FRenderData>)>
	static void Init(
		TArray<FChaosOutfitPiece>& OutPieces,
		FReferenceSkeleton& OutReferenceSkeleton,
		TUniquePtr<RenderDataType>& OutSkeletalMeshRenderData,
		TArray<FSkeletalMaterial>& OutMaterials,
		FManagedArrayCollection& OutOutfitCollection);
private:
	template<typename InLODRenderDataType, typename OutLODRenderDataType>
	static void MergeLODRenderDatas(
		const InLODRenderDataType& LODRenderData,
		const TArray<FGuid>& AssetGuids,
		const int32 MaterialOffset,
		const FReferenceSkeleton& ReferenceSkeleton,
		const TArray<int32>& BoneMap,
		OutLODRenderDataType& OutLODRenderData);

	template<typename InRenderDataType, typename OutRenderDataType, typename PiecesType>
	static void Merge(
		const FReferenceSkeleton& InReferenceSkeleton,
		const InRenderDataType* const InRenderData,
		const TArray<FSkeletalMaterial>& InMaterials,
		const FManagedArrayCollection& InOutfitCollection,
		const PiecesType& Pieces,
		const int32 NumPieces,
		const FString& BodySizeNameFilter,
		TArray<FChaosOutfitPiece>& OutPieces,
		FReferenceSkeleton& OutReferenceSkeleton,
		OutRenderDataType* const OutRenderData,
		TArray<FSkeletalMaterial>& OutMaterials,
		FManagedArrayCollection& OutOutfitCollection);

	UPROPERTY()
	TArray<FChaosOutfitPiece> Pieces;

	UPROPERTY()
	TArray<FSkeletalMaterial> Materials;

	UPROPERTY()
	FManagedArrayCollection OutfitCollection;

	FReferenceSkeleton ReferenceSkeleton;

	TUniquePtr<FRenderData> RenderData;
};

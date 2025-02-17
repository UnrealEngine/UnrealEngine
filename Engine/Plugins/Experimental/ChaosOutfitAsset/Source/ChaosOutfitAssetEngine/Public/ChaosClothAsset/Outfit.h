// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Templates/SharedPointerFwd.h"
#include "UObject/Object.h"
#include "ReferenceSkeleton.h"

#include "Outfit.generated.h"

class UChaosClothAssetBase;
class UPhysicsAsset;
struct FChaosClothSimulationModel;
struct FManagedArrayCollection;

USTRUCT()
struct CHAOSOUTFITASSETENGINE_API FChaosOutfitPiece final
{
	GENERATED_BODY()

	UPROPERTY()
	FName Name;

	UPROPERTY()
	TObjectPtr<const UPhysicsAsset> PhysicsAsset;

	TSharedRef<FChaosClothSimulationModel> ClothSimulationModel;

	TArray<TSharedRef<const FManagedArrayCollection>> Collections;

	FChaosOutfitPiece();
	~FChaosOutfitPiece();
	FChaosOutfitPiece(const UChaosClothAssetBase& ClothAssetBase, int32 ModelIndex);

	FChaosOutfitPiece(const FChaosOutfitPiece& Other);
	FChaosOutfitPiece(FChaosOutfitPiece&& Other);

	FChaosOutfitPiece& operator=(const FChaosOutfitPiece& Other);
	FChaosOutfitPiece& operator=(FChaosOutfitPiece&& Other);

	// Custom serialize for TSharedRef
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
UCLASS(Experimental)
class CHAOSOUTFITASSETENGINE_API UChaosOutfit final : public UObject
{
	GENERATED_BODY()

public:
	UChaosOutfit(const FObjectInitializer& ObjectInitializer);
	UChaosOutfit(FVTableHelper& Helper);  // This is declared so we can use TUniquePtr<FClothSimulationModel> with just a forward declare of that class
	virtual ~UChaosOutfit() override;

	void Append(const UChaosOutfit& Other);
	void Add(const UChaosClothAssetBase& ClothAssetBase);

	const TArray<FChaosOutfitPiece>& GetPieces() const
	{
		return Pieces;
	}

	const FReferenceSkeleton& GetReferenceSkeleton() const
	{
		return ReferenceSkeleton;
	}

	//~ Begin UObject interface
	virtual void Serialize(FArchive& Ar) override;
	//~ End UObject interface

private:
	UPROPERTY()
	TArray<FChaosOutfitPiece> Pieces;

	FReferenceSkeleton ReferenceSkeleton;
};

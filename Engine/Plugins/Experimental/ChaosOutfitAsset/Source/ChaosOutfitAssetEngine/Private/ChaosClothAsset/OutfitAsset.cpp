// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/OutfitAsset.h"
#include "ChaosClothAsset/ClothSimulationModel.h"
#if WITH_EDITOR
#include "DerivedDataCacheInterface.h"
#endif
#include "Rendering/SkeletalMeshRenderData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(OutfitAsset)

// If Chaos outfit asset derived data needs to be rebuilt (new format, serialization differences, etc.) replace the version GUID below with a new one.
// In case of merge conflicts with DDC versions, you MUST generate a new GUID and set this new GUID as the version.
#define UE_CHAOS_OUTFIT_ASSET_DERIVED_DATA_VERSION TEXT("DD1C25C90FDE4287881A8759CD3646A6")

UChaosOutfitAsset::UChaosOutfitAsset(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
PRAGMA_DISABLE_DEPRECATION_WARNINGS
	DataflowInstance.SetDataflowTerminal(TEXT("OutfitAssetTerminal"));
PRAGMA_ENABLE_DEPRECATION_WARNINGS
}

UChaosOutfitAsset::UChaosOutfitAsset(FVTableHelper& Helper)
	: Super(Helper)
{
}

UChaosOutfitAsset::~UChaosOutfitAsset() = default;

bool UChaosOutfitAsset::HasValidClothSimulationModels() const
{
	for (const FChaosOutfitPiece& Piece : Pieces)
	{
		if (Piece.ClothSimulationModel->GetNumLods())
		{
			return true;
		}
	}
	return false;
}

FName UChaosOutfitAsset::GetClothSimulationModelName(int32 ModelIndex) const
{
	return Pieces[ModelIndex].Name;
}

TSharedPtr<const FChaosClothSimulationModel> UChaosOutfitAsset::GetClothSimulationModel(int32 ModelIndex) const
{
	return Pieces[ModelIndex].ClothSimulationModel;
}

const TArray<TSharedRef<const FManagedArrayCollection>>& UChaosOutfitAsset::GetCollections(int32 ModelIndex) const
{
	return Pieces[ModelIndex].Collections;
}

const UPhysicsAsset* UChaosOutfitAsset::GetPhysicsAssetForModel(int32 ModelIndex) const
{
	return Pieces[ModelIndex].PhysicsAsset;
}

#if WITH_EDITOR
void UChaosOutfitAsset::BuildLODModel(FSkeletalMeshRenderData& RenderData, const ITargetPlatform* /*TargetPlatform*/, int32 /*LODIndex*/)
{
}

FString UChaosOutfitAsset::BuildDerivedDataKey(const ITargetPlatform* TargetPlatform)
{
	const FString KeySuffix;
	return FDerivedDataCacheInterface::BuildCacheKey(
		TEXT("CHAOSOUTFIT"),
		UE_CHAOS_OUTFIT_ASSET_DERIVED_DATA_VERSION,
		*KeySuffix
	);
}

bool UChaosOutfitAsset::IsInitialBuildDone() const
{
	return true;
}
#endif // #if WITH_EDITOR

void UChaosOutfitAsset::Build(const TObjectPtr<const UChaosOutfit> Outfit)
{
	// Copy pieces across
	const TArray<FChaosOutfitPiece>& InPieces = Outfit->GetPieces();
	Pieces.Reset(InPieces.Num());
	Pieces.Append(InPieces);

	// Copy reference skeleton
	SetReferenceSkeleton(&Outfit->GetReferenceSkeleton());

	// Create dummy skm render data
	SetResourceForRendering(MakeUnique<FSkeletalMeshRenderData>());

	// Re-register any components using this asset to restart the simulation and update the leader bone map
	ReregisterComponents();
}

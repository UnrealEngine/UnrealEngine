// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosOutfitAsset/MakeSizedOutfitNode.h"
#include "ChaosOutfitAsset/CollectionOutfitFacade.h"
#include "ChaosOutfitAsset/ClothAssetAnyType.h"
#include "ChaosOutfitAsset/Outfit.h"
#include "ChaosOutfitAsset/BodyUserData.h"
#include "Engine/SkeletalMesh.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MakeSizedOutfitNode)

#define LOCTEXT_NAMESPACE "ChaosOutfitAssetMakeSizedOutfitNode"

FChaosOutfitAssetMakeSizedOutfitNode::FChaosOutfitAssetMakeSizedOutfitNode(const UE::Dataflow::FNodeParameters& InParam, FGuid InGuid)
	: FDataflowNode(InParam, InGuid)
{
	RegisterOutputConnection(&Outfit);
	RegisterOutputConnection(&OutfitCollection);

	for (int32 Index = 0; Index < NumInitialSizedOutfitSources; ++Index)
	{
		AddPins();
	}
	check(GetNumInputs() == NumRequiredInputs + NumInitialSizedOutfitSources);  // Update NumRequiredInputs when adding inputs (used by Serialize)
}

void FChaosOutfitAssetMakeSizedOutfitNode::Evaluate(UE::Dataflow::FContext& Context, const FDataflowOutput* Out) const
{
	if (Out->IsA(&Outfit) || Out->IsA(&OutfitCollection))
	{
		TObjectPtr<UChaosOutfit> OutOutfit = NewObject<UChaosOutfit>();
		UE::Chaos::OutfitAsset::FCollectionOutfitFacade OutfitFacade(OutOutfit->GetOutfitCollection());

		auto GetValidBodyPart = [](const FChaosSizedOutfitSource& SizedOutfitSource) -> const USkeletalMesh*
			{
				for (const TObjectPtr<const USkeletalMesh>& SourceBodyPart : SizedOutfitSource.SourceBodyParts)
				{
					if (SourceBodyPart)
					{
						return SourceBodyPart.Get();
					}
				}
				return nullptr;
			};

		// Make a new GUID for this sized outfit asset
		const FGuid OutfitGuid = FGuid::NewGuid();

		for (int32 SourceIndex = 0; SourceIndex < SizedOutfitSources.Num(); ++SourceIndex)
		{
			const FChaosSizedOutfitSourceOrArrayType& SizedOutfitSourceOrArray = GetValue(Context, &SizedOutfitSources[SourceIndex]);

			for (const FChaosSizedOutfitSource& SizedOutfitSource : SizedOutfitSourceOrArray.Array)
			{
				// Check size, only display a warning for empty sizes when not empty of cloth assets, otherwise skip
				FString BodySizeName = SizedOutfitSource.SizeName;
				if (BodySizeName.IsEmpty())
				{
					// Use the skeletal mesh name if the size name is empty
					if (const USkeletalMesh* SkeletalMesh = GetValidBodyPart(SizedOutfitSource))
					{
						BodySizeName = SkeletalMesh->GetName();
					}
					else if (SizedOutfitSource.SourceAsset && SizedOutfitSource.SourceAsset->GetNumClothSimulationModels())
					{
						BodySizeName = TEXT("Default");
					}
					else
					{
						continue;  // Empty size, skip
					}
				}

				// Add body size
				if (OutfitFacade.HasBodySize(BodySizeName))
				{
					Context.Warning(FString::Printf(TEXT("The body size [%s] already exist and has now been replaced."), *BodySizeName), this, Out);
				}

				TArray<FString> BodyPartsSkeletalMeshes;
				BodyPartsSkeletalMeshes.Reserve(SizedOutfitSource.SourceBodyParts.Num());
				TMap<FString, float> Measurements;
				for (const TObjectPtr<const USkeletalMesh>& SourceBodyPart : SizedOutfitSource.SourceBodyParts)
				{
					if (SourceBodyPart)
					{
						if (SourceBodyPart->GetAssetUserDataArray())
						{
							for (const UAssetUserData* const AssetUserData : *SourceBodyPart->GetAssetUserDataArray())
							{
								if (const UChaosOutfitAssetBodyUserData* const BodyAssetUserData =
									Cast<const UChaosOutfitAssetBodyUserData>(AssetUserData))
								{
									Measurements.Append(BodyAssetUserData->Measurements);
									break;
								}
							}
						}
						BodyPartsSkeletalMeshes.Emplace(SourceBodyPart->GetPathName());
					}
				}
				const int32 BodySize = OutfitFacade.AddBodySize(BodySizeName, BodyPartsSkeletalMeshes, Measurements);

				if (const TObjectPtr<const UChaosClothAssetBase> ClothAsset = SizedOutfitSource.SourceAsset)
				{
					const int32 NumPieces = ClothAsset->GetNumClothSimulationModels();
					if (!NumPieces)
					{
						Context.Warning(FString::Printf(TEXT("Empty source asset [%s] specified for size [%s]."), *ClothAsset->GetName(), *BodySizeName), this, Out);
						continue;
					}
					TMap<FGuid, FString> Pieces;
					Pieces.Reserve(NumPieces);
					for (int32 Index = 0; Index < NumPieces; ++Index)
					{
						Pieces.Emplace(
							ClothAsset->GetAssetGuid(Index),
							ClothAsset->GetClothSimulationModelName(Index).ToString());
					}

					// Add size metadata
					OutfitFacade.AddOutfit(
						OutfitGuid,
						BodySize,
						ClothAsset->GetName(),
						Pieces);

					// Add asset
					OutOutfit->Add(*ClothAsset);
				}
			}
		}

		SetValue<TObjectPtr<const UChaosOutfit>>(Context, OutOutfit, &Outfit);
		SetValue(Context, OutOutfit->GetOutfitCollection(), &OutfitCollection);
	}
}

TArray<UE::Dataflow::FPin> FChaosOutfitAssetMakeSizedOutfitNode::AddPins()
{
	const int32 Index = SizedOutfitSources.AddDefaulted();
	const FDataflowInput& Input = RegisterInputArrayConnection(GetConnectionReference(Index));
	return { { UE::Dataflow::FPin::EDirection::INPUT, Input.GetType(), Input.GetName() } };
}

TArray<UE::Dataflow::FPin> FChaosOutfitAssetMakeSizedOutfitNode::GetPinsToRemove() const
{
	const int32 Index = SizedOutfitSources.Num() - 1;
	check(SizedOutfitSources.IsValidIndex(Index));
	if (const FDataflowInput* const Input = FindInput(GetConnectionReference(Index)))
	{
		return { { UE::Dataflow::FPin::EDirection::INPUT, Input->GetType(), Input->GetName() } };
	}
	return Super::GetPinsToRemove();
}

void FChaosOutfitAssetMakeSizedOutfitNode::OnPinRemoved(const UE::Dataflow::FPin& Pin)
{
	const int32 Index = SizedOutfitSources.Num() - 1;
	check(SizedOutfitSources.IsValidIndex(Index));
#if DO_CHECK
	const FDataflowInput* const Input = FindInput(GetConnectionReference(Index));
	check(Input);
	check(Input->GetName() == Pin.Name);
	check(Input->GetType() == Pin.Type);
#endif
	SizedOutfitSources.SetNum(Index);

	return Super::OnPinRemoved(Pin);
}

void FChaosOutfitAssetMakeSizedOutfitNode::PostSerialize(const FArchive& Ar)
{
	// Added pins need to be restored when loading to make sure they get reconnected
	if (Ar.IsLoading())
	{
		for (int32 Index = 0; Index < NumInitialSizedOutfitSources; ++Index)
		{
			check(FindInput(GetConnectionReference(Index)));
		}

		for (int32 Index = NumInitialSizedOutfitSources; Index < SizedOutfitSources.Num(); ++Index)
		{
			FindOrRegisterInputArrayConnection(GetConnectionReference(Index));
		}
		if (Ar.IsTransacting())
		{
			const int32 OrigNumRegisteredInputs = GetNumInputs();
			check(OrigNumRegisteredInputs >= NumRequiredInputs + NumInitialSizedOutfitSources);
			const int32 OrigNumSizedOutfitSources = SizedOutfitSources.Num();
			const int32 OrigNumRegisteredSizedOutfitSources = (OrigNumRegisteredInputs - NumRequiredInputs);
			if (OrigNumRegisteredSizedOutfitSources > OrigNumSizedOutfitSources)
			{
				// Inputs have been removed, temporarily expand SizedOutfitInputs so we can get connection references
				SizedOutfitSources.SetNum(OrigNumRegisteredSizedOutfitSources);
				for (int32 Index = OrigNumSizedOutfitSources; Index < SizedOutfitSources.Num(); ++Index)
				{
					UnregisterInputConnection(GetConnectionReference(Index));
				}
				SizedOutfitSources.SetNum(OrigNumSizedOutfitSources);
			}
		}
		else
		{
			ensureAlways(SizedOutfitSources.Num() + NumRequiredInputs == GetNumInputs());
		}
	}
}

UE::Dataflow::TConnectionReference<FChaosSizedOutfitSourceOrArrayAnyType> FChaosOutfitAssetMakeSizedOutfitNode::GetConnectionReference(int32 Index) const
{
	return { &SizedOutfitSources[Index], Index, &SizedOutfitSources };
}

#undef LOCTEXT_NAMESPACE

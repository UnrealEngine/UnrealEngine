// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosClothAsset/ClothAssetSKMClothingSimulation.h"
#include "ChaosClothAsset/ClothAssetSKMClothingSimulationInteractor.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "ChaosClothAsset/ClothAssetBase.h"
#include "ChaosClothAsset/ClothAssetSKMClothingAsset.h"
#include "ChaosClothAsset/ClothComponent.h"  // For FChaosClothSimulationProperties  TODO: Move FChaosClothSimulationProperties to its own header file?
#include "ChaosClothAsset/ClothSimulationModel.h"
#include "ChaosClothAsset/ClothSimulationProxy.h"
#include "Components/SkeletalMeshComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetSKMClothingSimulation)

namespace UE::Chaos::ClothAsset
{
	FSKMClothingSimulation::FSKMClothingSimulation() = default;
	FSKMClothingSimulation::~FSKMClothingSimulation() = default;

	void FSKMClothingSimulation::ResetConfigProperties()
	{
		check(IsInGameThread());
		ResetModelConfigProperties();
	}

	TSharedRef<UE::Chaos::Deformable::FDeformableSimulationProxyBase> FSKMClothingSimulation::CreateSimulationProxy()
	{
		return MakeShared<FClothSimulationProxy>(*this);
	}

	void FSKMClothingSimulation::ResetModelProperties(int32 SimDataIndex, int32 NumAssetModels)
	{
		if (ModelProperties.Num() <= SimDataIndex)
		{
			ModelProperties.SetNum(SimDataIndex + 1);
		}
		ModelProperties[SimDataIndex].Reset(NumAssetModels);
		ModelProperties[SimDataIndex].SetNum(NumAssetModels);
	}

	FChaosDeformableSimulationPropertiesBase* FSKMClothingSimulation::GetModelProperties(int32 SimDataIndex, int32 AssetModelIndex)
	{
		return ModelProperties.IsValidIndex(SimDataIndex) && ModelProperties[SimDataIndex].IsValidIndex(AssetModelIndex) ? &ModelProperties[SimDataIndex][AssetModelIndex] : nullptr;
	}

	void FSKMClothingSimulation::InitializeModelProperties(int32 SimDataIndex, int32 AssetModelIndex, const TArray<TSharedRef<const FManagedArrayCollection>>& AssetCollections)
	{
		if (ModelProperties.IsValidIndex(SimDataIndex) && ModelProperties[SimDataIndex].IsValidIndex(AssetModelIndex))
		{
			ModelProperties[SimDataIndex][AssetModelIndex].Initialize(AssetCollections);  // Creates the owner's property interactor once, then rebinds it to the new facades
		}
	}

	void FSKMClothingSimulation::PrepareTick_GameThread(float DeltaTime)
	{
		FSKMDeformableSimulationBase::PrepareTick_GameThread(DeltaTime);

		// Reset the bNeedsResetRestLengths at every pass
		bNeedsResetRestLengths = false;
	}

	const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>>& FSKMClothingSimulation::GetModelPropertyFacades(const UChaosClothAssetBase* Asset, int32 ModelIndex) const
	{
		return FSKMDeformableSimulationBase::GetModelPropertyFacades(Asset, ModelIndex);
	}

	const TArray<TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>>& FSKMClothingSimulation::GetModelAssetPropertyFacades(const UChaosClothAssetBase* Asset, int32 ModelIndex) const
	{
		return FSKMDeformableSimulationBase::GetModelAssetPropertyFacades(Asset, ModelIndex);
	}

	UChaosClothAssetInteractor* FSKMClothingSimulation::GetPropertyInteractor(const UChaosClothAssetBase* Asset, int32 ModelIndex) const
	{
		const FAssetModelLocation Owner = FindAssetModel(Asset, ModelIndex);
		checkf(Owner.IsValid(), TEXT("Invalid arguments"));
		return ModelProperties.IsValidIndex(Owner.SimDataIndex) && ModelProperties[Owner.SimDataIndex].IsValidIndex(Owner.AssetModelIndex) ?
			ModelProperties[Owner.SimDataIndex][Owner.AssetModelIndex].ClothOutfitInteractor.Get() : nullptr;
	}

	void FSKMClothingSimulation::CreateActor(USkeletalMeshComponent* InOwnerComponent, const UClothingAssetBase* ClothingAsset, int32 SimDataIndex)
	{
		check(InOwnerComponent);
		if (const UChaosClothAssetSKMClothingAsset* const ClothAssetSKMClothingAsset = Cast<UChaosClothAssetSKMClothingAsset>(ClothingAsset))
		{
			AddClothingData(InOwnerComponent, *ClothAssetSKMClothingAsset, SimDataIndex);
		}
	}

	void FSKMClothingSimulation::DestroyActors()
	{
		FSKMDeformableSimulationBase::DestroyActors();
		ModelProperties.Reset();
	}

	TArray<const UChaosClothAssetBase*> FSKMClothingSimulation::GetAssets() const
	{
		return GatherClothingDataAssets<UChaosClothAssetBase>();
	}

	TSharedPtr<const FChaosClothSimulationModel> FSKMClothingSimulation::GetActiveClothSimulationModel(const UChaosClothAssetBase* Asset, int32 ModelIndex) const
	{
		const FAssetModelLocation Location = FindAssetModel(Asset, ModelIndex);
		if (Location.IsValid())
		{
			if (const UChaosClothAssetSKMClothingAsset* const ClothingData = Cast<const UChaosClothAssetSKMClothingAsset>(GetSimulationGroupClothingAsset(Location.SimDataIndex)))
			{
				if (TSharedPtr<const FChaosClothSimulationModel> TransientModel = ClothingData->GetAssetModelTransientSimulationModel(Location.AssetModelIndex))
				{
					return TransientModel;
				}
			}
		}

		// If no transient model found, fallback to the default behaviour.
		return IClothComponentAdapter::GetActiveClothSimulationModel(Asset, ModelIndex);
	}

	int32 FSKMClothingSimulation::GetSimulationGroupId(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const
	{
		return FindAssetModel(Asset, ModelIndex).SimDataIndex;
	}

	int32 FSKMClothingSimulation::GetNextLinkedSimulationGroupId(int32 PrevSimulationGroupId) const
	{
		return FindNextLinkedSimulationGroupId(PrevSimulationGroupId);
	}

	void FSKMClothingSimulation::GatherSimulationGroups(TArray<FSimulationGroupDescriptor>& OutSimulationGroups) const
	{
		GatherClothingDataSimulationGroups<UChaosClothAssetBase>(OutSimulationGroups);
	}

	const TArray<TSharedPtr<const FManagedArrayCollection>>& FSKMClothingSimulation::GetPropertyCollections(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const
	{
		return GetModelPropertyCollections(Asset, ModelIndex);
	}

	const TArray<TSharedPtr<const FManagedArrayCollection>>& FSKMClothingSimulation::GetSolverPropertyCollections() const
	{
		if (const FChaosClothSimulationProperties* const SolverProperties = FSKMClothingSimulation::GetSolverProperties())
		{
			return SolverProperties->PropertyCollections;
		}
		static const TArray<TSharedPtr<const FManagedArrayCollection>> EmptyManagedArrayCollectionArray;
		return EmptyManagedArrayCollectionArray;
	}

	void FSKMClothingSimulation::ClearPropertyCollectionsDirtyFlags(int32 LodIndex) const
	{
		ClearModelPropertiesDirtyFlags(LodIndex);
	}

	void FSKMClothingSimulation::AddReferencedObjects(FReferenceCollector& Collector)
	{
		FSKMDeformableSimulationBase::AddReferencedObjects(Collector);
		for (TArray<FChaosClothSimulationProperties>& GroupProperties : ModelProperties)
		{
			for (FChaosClothSimulationProperties& Properties : GroupProperties)
			{
				if (Properties.ClothOutfitInteractor)
				{
					Collector.AddReferencedObject(Properties.ClothOutfitInteractor);
				}
			}
		}
	}

	FString FSKMClothingSimulation::GetReferencerName() const
	{
		return TEXT("UE::Chaos::ClothAsset::FSKMClothingSimulation");
	}

	const FChaosClothSimulationProperties* FSKMClothingSimulation::GetSolverProperties() const
	{
		for (int32 SimDataIndex = 0; SimDataIndex < GetNumSimulationGroups(); ++SimDataIndex)
		{
			const UDeformableSKMClothingAssetBase* const ClothingData = GetSimulationGroupClothingAsset(SimDataIndex);
			const int32 NumAssetModels = ClothingData && ModelProperties.IsValidIndex(SimDataIndex) ? FMath::Min(ClothingData->GetNumAssetModels(), ModelProperties[SimDataIndex].Num()) : 0;
			for (int32 AssetModelIndex = 0; AssetModelIndex < NumAssetModels; ++AssetModelIndex)
			{
				const UChaosDeformableAssetBase* const Asset = ClothingData->GetAssetModelAsset(AssetModelIndex);
				const int32 ModelIndex = ClothingData->GetSimulationModelIndex(AssetModelIndex);
				if (Asset && ModelIndex != INDEX_NONE && ModelIndex < Asset->GetNumSimulationModels())
				{
					// The first valid asset model's properties hold the solver properties shared by every Clothing Data in this simulation.
					// It is its own first occurrence, so CreateActor initialized it.
					return &ModelProperties[SimDataIndex][AssetModelIndex];
				}
			}
		}
		return nullptr;
	}

	const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>>& FSKMClothingSimulation::GetSolverPropertyFacades() const
	{
		if (const FChaosClothSimulationProperties* const SolverProperties = FSKMClothingSimulation::GetSolverProperties())
		{
			return SolverProperties->CollectionPropertyFacades;
		}
		static const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>> EmptyManagedArrayCollectionArray;
		return EmptyManagedArrayCollectionArray;
	}
}  // namespace UE::Chaos::ClothAsset

UChaosClothAssetSKMClothingSimulationFactory::UChaosClothAssetSKMClothingSimulationFactory() = default;
UChaosClothAssetSKMClothingSimulationFactory::~UChaosClothAssetSKMClothingSimulationFactory() = default;

bool UChaosClothAssetSKMClothingSimulationFactory::SupportsAsset(const UClothingAssetBase* Asset) const
{
	return Cast<UChaosClothAssetSKMClothingAsset>(Asset) != nullptr;
}

UClothingSimulationInteractor* UChaosClothAssetSKMClothingSimulationFactory::CreateInteractor()
{
	return NewObject<UChaosClothAssetSKMClothingSimulationInteractor>(GetTransientPackage());
}

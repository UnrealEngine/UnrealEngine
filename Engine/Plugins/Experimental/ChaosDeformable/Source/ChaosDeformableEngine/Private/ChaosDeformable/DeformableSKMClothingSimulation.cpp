// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformable/DeformableSKMClothingSimulation.h"

#include "ChaosDeformable/DeformableSimulationProxy.h"
#include "ChaosDeformable/DeformableAsset.h"
#include "ChaosDeformable/DeformableAssetPrivate.h"
#include "ChaosDeformable/DeformableSKMClothingAsset.h"
#include "ChaosDeformable/DeformableSKMClothingSimulationInteractor.h"
#include "ChaosDeformableBase/DeformableSimulationModelBase.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "Components/SkeletalMeshComponent.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeformableSKMClothingSimulation)

namespace UE::Chaos::Deformable
{
	FSKMDeformableSimulation::FSKMDeformableSimulation() = default;
	FSKMDeformableSimulation::~FSKMDeformableSimulation() = default;

	void FSKMDeformableSimulation::ResetConfigProperties()
	{
		check(IsInGameThread());

		ResetModelConfigProperties();

		// Solver-level properties come from the solver-config asset; every asset shares the one solver
		if (const UDeformableAsset* const SolverConfigAsset = GetSolverConfigAsset())
		{
			SolverProperties.Initialize(SolverConfigAsset->GetSolverPropertyCollections());
		}
		else
		{
			SolverProperties = FChaosDeformableSimulationPropertiesBase();
		}
		++PropertyFacadesRevision;  // The aggregate clothing interactors refresh their facades on their next Sync
	}

	void FSKMDeformableSimulation::ResetModelProperties(int32 SimDataIndex, int32 NumAssetModels)
	{
		if (ModelProperties.Num() <= SimDataIndex)
		{
			ModelProperties.SetNum(SimDataIndex + 1);
		}
		ModelProperties[SimDataIndex].Reset(NumAssetModels);
		ModelProperties[SimDataIndex].SetNum(NumAssetModels);
	}

	FChaosDeformableSimulationPropertiesBase* FSKMDeformableSimulation::GetModelProperties(int32 SimDataIndex, int32 AssetModelIndex)
	{
		return ModelProperties.IsValidIndex(SimDataIndex) && ModelProperties[SimDataIndex].IsValidIndex(AssetModelIndex) ? &ModelProperties[SimDataIndex][AssetModelIndex] : nullptr;
	}

	FDeformableSimulationProxy& FSKMDeformableSimulation::GetDeformableSimulationProxy() const
	{
		return static_cast<FDeformableSimulationProxy&>(*Proxy);
	}

	TSharedRef<FDeformableSimulationProxyBase> FSKMDeformableSimulation::CreateSimulationProxy()
	{
		return MakeShared<FDeformableSimulationProxy>(*this);
	}

	void FSKMDeformableSimulation::CreateActor(USkeletalMeshComponent* InOwnerComponent, const UClothingAssetBase* ClothingAsset, int32 SimDataIndex)
	{
		check(InOwnerComponent);
		if (const UDeformableSKMClothingAsset* const SKMClothingAsset = Cast<UDeformableSKMClothingAsset>(ClothingAsset))
		{
			AddClothingData(InOwnerComponent, *SKMClothingAsset, SimDataIndex);
		}
	}

	void FSKMDeformableSimulation::EndCreateActor()
	{
		// Initialize the solver-level properties before the proxy queries them in PostConstructor
		ResetConfigProperties();

		FSKMDeformableSimulationBase::EndCreateActor();
	}

	void FSKMDeformableSimulation::DestroyActors()
	{
		FSKMDeformableSimulationBase::DestroyActors();
		SolverProperties = FChaosDeformableSimulationPropertiesBase();
		ModelProperties.Reset();
	}

	int32 FSKMDeformableSimulation::GetNumCloths() const
	{
		return Proxy.IsValid() ? GetDeformableSimulationProxy().GetNumDeformables() : 0;
	}

	TArray<const UDeformableAsset*> FSKMDeformableSimulation::GetAssets() const
	{
		return GatherClothingDataAssets<UDeformableAsset>();
	}

	TSharedPtr<const FChaosDeformableSimulationModelBase> FSKMDeformableSimulation::GetActiveDeformableSimulationModel(const UDeformableAsset* Asset, int32 ModelIndex) const
	{
		const FAssetModelLocation Location = FindAssetModel(Asset, ModelIndex);
		if (Location.IsValid())
		{
			if (const UDeformableSKMClothingAssetBase* const ClothingData = GetSimulationGroupClothingAsset(Location.SimDataIndex))
			{
				if (TSharedPtr<const FChaosDeformableSimulationModelBase> TransientModel = ClothingData->GetAssetModelTransientSimulationModel(Location.AssetModelIndex))
				{
					return TransientModel;
				}
			}
		}

		// If no transient model found, fallback to the default behaviour.
		return IDeformableComponentAdapter::GetActiveDeformableSimulationModel(Asset, ModelIndex);
	}

	int32 FSKMDeformableSimulation::GetSimulationGroupId(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const
	{
		return FindAssetModel(Asset, ModelIndex).SimDataIndex;
	}

	int32 FSKMDeformableSimulation::GetNextLinkedSimulationGroupId(int32 PrevSimulationGroupId) const
	{
		return FindNextLinkedSimulationGroupId(PrevSimulationGroupId);
	}

	void FSKMDeformableSimulation::GatherSimulationGroups(TArray<FSimulationGroupDescriptor>& OutSimulationGroups) const
	{
		GatherClothingDataSimulationGroups<UDeformableAsset>(OutSimulationGroups);
	}

	const FString& FSKMDeformableSimulation::GetRestLengthsMorphTargetName() const
	{
		static const FString EmptyMorphTargetName;
		return EmptyMorphTargetName;
	}

	const TArray<TSharedPtr<const FManagedArrayCollection>>& FSKMDeformableSimulation::GetPropertyCollections(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const
	{
		return GetModelPropertyCollections(Asset, ModelIndex);
	}

	const TArray<TSharedPtr<const FManagedArrayCollection>>& FSKMDeformableSimulation::GetSolverPropertyCollections() const
	{
		return SolverProperties.PropertyCollections;
	}

	void FSKMDeformableSimulation::ClearPropertyCollectionsDirtyFlags(int32 LodIndex) const
	{
		// One proxy consumes the dirty flags, so the whole roster clears together
		ClearModelPropertiesDirtyFlags(LodIndex);
		if (SolverProperties.CollectionPropertyFacades.IsValidIndex(LodIndex) && SolverProperties.CollectionPropertyFacades[LodIndex].IsValid())
		{
			SolverProperties.CollectionPropertyFacades[LodIndex]->ClearDirtyFlags();
		}
	}

	TArray<TPair<FName, float>> FSKMDeformableSimulation::GetAnimationCurveValues() const
	{
		TArray<TPair<FName, float>> CurveValues;
#if WITH_EDITOR // GetAnimationCurves() (the lockstep curve buffer) is editor-only, matching the flesh curve-override path.
		// The host skeletal mesh component owns the anim instance driving the muscle curves.
		if (OwnerComponent)
		{
			const FBlendedHeapCurve& AnimCurves = OwnerComponent->GetAnimationCurves();
			CurveValues.Reserve(AnimCurves.Num());
			AnimCurves.ForEachElement(
				[&CurveValues](const UE::Anim::FCurveElement& CurveElement)
				{
					CurveValues.Emplace(CurveElement.Name, CurveElement.Value);
				});
		}
#endif // WITH_EDITOR
		return CurveValues;
	}

	FString FSKMDeformableSimulation::GetReferencerName() const
	{
		return TEXT("UE::Chaos::Deformable::FSKMDeformableSimulation");
	}
}  // namespace UE::Chaos::Deformable

UDeformableSKMClothingSimulationFactory::UDeformableSKMClothingSimulationFactory() = default;
UDeformableSKMClothingSimulationFactory::~UDeformableSKMClothingSimulationFactory() = default;

bool UDeformableSKMClothingSimulationFactory::SupportsAsset(const UClothingAssetBase* Asset) const
{
	return Cast<UDeformableSKMClothingAsset>(Asset) != nullptr;
}

UClothingSimulationInteractor* UDeformableSKMClothingSimulationFactory::CreateInteractor()
{
	return NewObject<UDeformableSKMClothingSimulationInteractor>(GetTransientPackage());
}

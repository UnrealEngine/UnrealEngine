// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothAssetSKMClothingSimulationInteractor.h"
#include "ChaosClothAsset/ClothAssetInteractor.h"
#include "ChaosClothAsset/ClothAssetSKMClothingAsset.h"
#include "ChaosClothAsset/ClothAssetSKMClothingSimulation.h"
#include "ChaosClothAsset/ClothAssetPrivate.h"
#include "Chaos/PBDAnimDriveConstraint.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetSKMClothingSimulationInteractor)

void UChaosClothAssetSKMClothingInteractor::Initialize(const UChaosClothAssetSKMClothingAsset* InClothingAsset, int32 InClothingId)
{
	ClothingId = InClothingId;
	ClothingAsset = InClothingAsset;
}

void UChaosClothAssetSKMClothingSimulationInteractor::Sync(IClothingSimulationInterface* Simulation, const IClothingSimulationContext* Context)
{
	using namespace UE::Chaos::ClothAsset;

	check(Simulation);
	check(Context);

	FSKMClothingSimulation* const SKMClothingSimulation = static_cast<FSKMClothingSimulation*>(Simulation);

	// Execute commands first: a queued config update recreates the property facades, so the interactors must refresh afterwards
	for (FCommand& Command : Commands)
	{
		Command.Execute(SKMClothingSimulation);
	}
	Commands.Reset();

	// Refresh the Clothing Data interactors with the property facades of all their bound models, but only when the simulation recreated them.
	// Every child compares against the same simulation-wide revision, so the compare lives here once rather than on each child.
	const uint32 PropertyFacadesRevision = SKMClothingSimulation->GetPropertyFacadesRevision();
	if (LastPropertyFacadesRevision != PropertyFacadesRevision)
	{
		for (TPair<FName, TObjectPtr<UClothingInteractor>>& ClothingInteractor : ClothingInteractors)
		{
			UChaosClothAssetSKMClothingInteractor* const SKMClothingInteractor = Cast<UChaosClothAssetSKMClothingInteractor>(ClothingInteractor.Value);
			const UChaosClothAssetSKMClothingAsset* const ClothingAsset = SKMClothingInteractor ? SKMClothingInteractor->ClothingAsset.Get() : nullptr;
			if (!ClothingAsset)
			{
				continue;
			}
			TArray<TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>>> ModelPropertyFacades;
			ModelPropertyFacades.Reserve(ClothingAsset->GetNumAssetModels());
			TArray<TPair<const UChaosClothAssetBase*, int32>, TInlineAllocator<4>> UniqueAssetModels;
			for (int32 AssetModelIndex = 0; AssetModelIndex < ClothingAsset->GetNumAssetModels(); ++AssetModelIndex)
			{
				const UChaosClothAssetBase* const Asset = ClothingAsset->GetAssetModelAsset(AssetModelIndex);
				const int32 ModelIndex = ClothingAsset->GetSimulationModelIndex(AssetModelIndex);
				// Repeated (asset, model) pairs share one facade set, so store the first occurrence only
				if (!Asset || ModelIndex == INDEX_NONE ||
					UniqueAssetModels.Contains(TPair<const UChaosClothAssetBase*, int32>(Asset, ModelIndex)))
				{
					continue;
				}
				UniqueAssetModels.Emplace(Asset, ModelIndex);
				ModelPropertyFacades.Emplace(SKMClothingSimulation->GetModelPropertyFacades(Asset, ModelIndex));
			}
			SKMClothingInteractor->SetModelProperties(ModelPropertyFacades);
		}
		LastPropertyFacadesRevision = PropertyFacadesRevision;
	}

	// Call base class' sync 
	UClothingSimulationInteractor::Sync(Simulation, Context);
}

void UChaosClothAssetSKMClothingSimulationInteractor::PhysicsAssetUpdated()
{
	using namespace UE::Chaos::ClothAsset;
	Commands.Add(FCommand::CreateLambda([](FSKMClothingSimulation* SKMClothingSimulation)
		{
			SKMClothingSimulation->RecreateClothSimulationProxy();
		}));
}

void UChaosClothAssetSKMClothingSimulationInteractor::ClothConfigUpdated()
{
	using namespace UE::Chaos::ClothAsset;
	Commands.Add(FCommand::CreateLambda([](FSKMClothingSimulation* SKMClothingSimulation)
		{
			SKMClothingSimulation->ResetConfigProperties();
		}));
}

void UChaosClothAssetSKMClothingSimulationInteractor::SetAnimDriveSpringStiffness(float Stiffness)
{
	for (TPair<FName, TObjectPtr<UClothingInteractor>>& ClothingInteractor : ClothingInteractors)
	{
		if (UChaosClothAssetInteractor* const ClothAssetInteractor = Cast<UChaosClothAssetInteractor>(ClothingInteractor.Value))
		{
			constexpr int32 AllLODIndices = -1;
			ClothAssetInteractor->SetFloatPropertyValue(::Chaos::Softs::FPBDAnimDriveConstraint::AnimDriveStiffnessName, AllLODIndices, Stiffness);
		}
	}
}

void UChaosClothAssetSKMClothingSimulationInteractor::EnableGravityOverride(const FVector& Gravity)
{
	UE_LOGF(LogChaosClothAsset, Warning, "EnableGravityOverride is not implemented for the Cloth Asset Clothing Simulation Interactor.");
}

void UChaosClothAssetSKMClothingSimulationInteractor::DisableGravityOverride()
{
	UE_LOGF(LogChaosClothAsset, Warning, "DisableGravityOverride is not implemented for the Cloth Asset Clothing Simulation Interactor.");
}

void UChaosClothAssetSKMClothingSimulationInteractor::SetNumIterations(int32 NumIterations)
{
	using namespace UE::Chaos::ClothAsset;
	Commands.Add(FCommand::CreateLambda([NumIterations](FSKMClothingSimulation* SKMClothingSimulation)
		{
			if (SKMClothingSimulation)
			{
				SKMClothingSimulation->SetNumIterations(NumIterations);
			}
		}));
}

void UChaosClothAssetSKMClothingSimulationInteractor::SetMaxNumIterations(int32 MaxNumIterations)
{
	using namespace UE::Chaos::ClothAsset;
	Commands.Add(FCommand::CreateLambda([MaxNumIterations](FSKMClothingSimulation* SKMClothingSimulation)
		{
			if (SKMClothingSimulation)
			{
				SKMClothingSimulation->SetMaxNumIterations(MaxNumIterations);
			}
		}));
}

void UChaosClothAssetSKMClothingSimulationInteractor::SetNumSubsteps(int32 NumSubsteps)
{
	using namespace UE::Chaos::ClothAsset;
	Commands.Add(FCommand::CreateLambda([NumSubsteps](FSKMClothingSimulation* SKMClothingSimulation)
		{
			if (SKMClothingSimulation)
			{
				SKMClothingSimulation->SetNumSubsteps(NumSubsteps);
			}
		}));
}

void UChaosClothAssetSKMClothingSimulationInteractor::CreateClothingInteractor(const UClothingAssetBase* ClothingAsset, int32 ClothingId)
{
	if (const UChaosClothAssetSKMClothingAsset* const SKMClothingAsset = Cast<const UChaosClothAssetSKMClothingAsset>(ClothingAsset))
	{
		UChaosClothAssetSKMClothingInteractor* const ClothingInteractor = NewObject<UChaosClothAssetSKMClothingInteractor>(this);
		check(ClothingInteractor);
		ClothingInteractor->Initialize(SKMClothingAsset, ClothingId);

		ClothingInteractors.Emplace(ClothingAsset->GetName(), ClothingInteractor);  // The actual interactors will be populated during the Sync call since it needs the simulation pointer
		LastPropertyFacadesRevision = 0;  // Force the next Sync to refresh so the new child gets its facades even if the simulation revision is unchanged
	}
}

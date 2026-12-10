// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformableBase/DeformableSKMClothingSimulationInteractorBase.h"
#include "ChaosDeformableBase/DeformableAssetInteractorBase.h"
#include "ChaosDeformableBase/DeformableSKMClothingAssetBase.h"
#include "ChaosDeformableBase/DeformableSKMClothingSimulationBase.h"
#include "Chaos/PBDAnimDriveConstraint.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(DeformableSKMClothingSimulationInteractorBase)

DEFINE_LOG_CATEGORY_STATIC(LogChaosDeformableSKMClothingInteractor, Log, All);

namespace UE::Chaos::Deformable::Private
{
	// Solver property names shared by the cloth and deformable solvers
	static const FName NumIterationsName(TEXT("NumIterations"));
	static const FName MaxNumIterationsName(TEXT("MaxNumIterations"));
	static const FName NumSubstepsName(TEXT("NumSubsteps"));
}

UChaosDeformableAssetInteractorBase* UDeformableSKMClothingSimulationInteractorBase::GetModelInteractor(const FName ClothingAssetName, int32 AssetModelIndex) const
{
	const TObjectPtr<UClothingInteractor>* const ClothingInteractor = ClothingInteractors.Find(ClothingAssetName);
	const UChaosDeformableAssetInteractorBase* const PropertyInteractor = ClothingInteractor ? Cast<UChaosDeformableAssetInteractorBase>(*ClothingInteractor) : nullptr;
	return PropertyInteractor && PropertyInteractor->ChildModelInteractors.IsValidIndex(AssetModelIndex) ?
		PropertyInteractor->ChildModelInteractors[AssetModelIndex] :
		nullptr;
}

int32 UDeformableSKMClothingSimulationInteractorBase::GetNumModelInteractors(const FName ClothingAssetName) const
{
	const TObjectPtr<UClothingInteractor>* const ClothingInteractor = ClothingInteractors.Find(ClothingAssetName);
	const UChaosDeformableAssetInteractorBase* const PropertyInteractor = ClothingInteractor ? Cast<UChaosDeformableAssetInteractorBase>(*ClothingInteractor) : nullptr;
	return PropertyInteractor ? PropertyInteractor->ChildModelInteractors.Num() : 0;
}

void UDeformableSKMClothingSimulationInteractorBase::CreateClothingInteractor(const UClothingAssetBase* ClothingAsset, int32 ClothingId)
{
	const UDeformableSKMClothingAssetBase* const SKMClothingAsset = Cast<const UDeformableSKMClothingAssetBase>(ClothingAsset);
	if (UChaosDeformableAssetInteractorBase* const ClothingInteractor = SKMClothingAsset ? NewClothingInteractor(SKMClothingAsset) : nullptr)
	{
		ClothingInteractor->SetClothingData(ClothingId, SKMClothingAsset);

		// One child per asset model, their property facades are set during Sync
		ClothingInteractor->ChildModelInteractors.Reset(SKMClothingAsset->GetNumAssetModels());
		for (int32 AssetModelIndex = 0; AssetModelIndex < SKMClothingAsset->GetNumAssetModels(); ++AssetModelIndex)
		{
			ClothingInteractor->ChildModelInteractors.Emplace(NewModelInteractor(ClothingInteractor));
		}

		ClothingInteractors.Emplace(ClothingAsset->GetName(), ClothingInteractor);  // The property facades will be set during the Sync call since it needs the simulation pointer
		LastPropertyFacadesRevision = 0;  // Force the next Sync to refresh so the new property interactor gets its facades even if the simulation revision is unchanged
	}
}

void UDeformableSKMClothingSimulationInteractorBase::Sync(IClothingSimulationInterface* Simulation, const IClothingSimulationContext* Context)
{
	using namespace UE::Chaos::Deformable;

	check(Simulation);
	check(Context);

	FSKMDeformableSimulationBase* const SKMSimulation = static_cast<FSKMDeformableSimulationBase*>(Simulation);

	// Execute commands first: a queued config update recreates the property facades, so the interactors must refresh afterwards
	for (FCommand& Command : Commands)
	{
		Command.Execute(SKMSimulation);
	}
	Commands.Reset();

	// Refresh the child interactors with the property facades of their asset model, but only when the simulation recreated them.
	// Every child compares against the same simulation-wide revision, so the compare lives here once rather than on each child.
	const uint32 PropertyFacadesRevision = SKMSimulation->GetPropertyFacadesRevision();
	if (LastPropertyFacadesRevision != PropertyFacadesRevision)
	{
		for (TPair<FName, TObjectPtr<UClothingInteractor>>& ClothingInteractor : ClothingInteractors)
		{
			UChaosDeformableAssetInteractorBase* const PropertyInteractor = Cast<UChaosDeformableAssetInteractorBase>(ClothingInteractor.Value);
			if (!PropertyInteractor || !PropertyInteractor->ClothingAsset)
			{
				continue;
			}
			// Repeated (asset, model) pairs resolve to the same facades, so their children drive the same model.
			// An unassigned asset model gets no facades and drives nothing.
			const UDeformableSKMClothingAssetBase& ClothingAsset = *PropertyInteractor->ClothingAsset;
			for (int32 AssetModelIndex = 0; AssetModelIndex < PropertyInteractor->ChildModelInteractors.Num(); ++AssetModelIndex)
			{
				if (UChaosDeformableAssetInteractorBase* const ChildModelInteractor = PropertyInteractor->ChildModelInteractors[AssetModelIndex])
				{
					const UChaosDeformableAssetBase* const Asset = ClothingAsset.GetAssetModelAsset(AssetModelIndex);
					const int32 ModelIndex = ClothingAsset.GetSimulationModelIndex(AssetModelIndex);
					ChildModelInteractor->SetProperties(
						SKMSimulation->GetModelPropertyFacades(Asset, ModelIndex),
						SKMSimulation->GetModelAssetPropertyFacades(Asset, ModelIndex));
				}
			}
		}
		LastPropertyFacadesRevision = PropertyFacadesRevision;
	}

	// Call base class' sync
	UClothingSimulationInteractor::Sync(Simulation, Context);
}

void UDeformableSKMClothingSimulationInteractorBase::PhysicsAssetUpdated()
{
	using namespace UE::Chaos::Deformable;
	Commands.Add(FCommand::CreateLambda([](FSKMDeformableSimulationBase* SKMSimulation)
		{
			SKMSimulation->RecreateSimulationProxy();
		}));
}

void UDeformableSKMClothingSimulationInteractorBase::ClothConfigUpdated()
{
	using namespace UE::Chaos::Deformable;
	Commands.Add(FCommand::CreateLambda([](FSKMDeformableSimulationBase* SKMSimulation)
		{
			SKMSimulation->ResetConfigProperties();
		}));
}

void UDeformableSKMClothingSimulationInteractorBase::SetAnimDriveSpringStiffness(float Stiffness)
{
	for (TPair<FName, TObjectPtr<UClothingInteractor>>& ClothingInteractor : ClothingInteractors)
	{
		if (UChaosDeformableAssetInteractorBase* const PropertyInteractor = Cast<UChaosDeformableAssetInteractorBase>(ClothingInteractor.Value))
		{
			constexpr int32 AllLODIndices = -1;
			PropertyInteractor->SetFloatPropertyValue(::Chaos::Softs::FPBDAnimDriveConstraint::AnimDriveStiffnessName, AllLODIndices, Stiffness);
		}
	}
}

void UDeformableSKMClothingSimulationInteractorBase::EnableGravityOverride(const FVector& Gravity)
{
	UE_LOGF(LogChaosDeformableSKMClothingInteractor, Warning, "EnableGravityOverride is not implemented for the [%ls] Clothing Simulation Interactor.", *GetClass()->GetName());
}

void UDeformableSKMClothingSimulationInteractorBase::DisableGravityOverride()
{
	UE_LOGF(LogChaosDeformableSKMClothingInteractor, Warning, "DisableGravityOverride is not implemented for the [%ls] Clothing Simulation Interactor.", *GetClass()->GetName());
}

void UDeformableSKMClothingSimulationInteractorBase::SetNumIterations(int32 NumIterations)
{
	using namespace UE::Chaos::Deformable;
	Commands.Add(FCommand::CreateLambda([NumIterations](FSKMDeformableSimulationBase* SKMSimulation)
		{
			SKMSimulation->SetSolverPropertyValue(Private::NumIterationsName, NumIterations);
		}));
}

void UDeformableSKMClothingSimulationInteractorBase::SetMaxNumIterations(int32 MaxNumIterations)
{
	using namespace UE::Chaos::Deformable;
	Commands.Add(FCommand::CreateLambda([MaxNumIterations](FSKMDeformableSimulationBase* SKMSimulation)
		{
			SKMSimulation->SetSolverPropertyValue(Private::MaxNumIterationsName, MaxNumIterations);
		}));
}

void UDeformableSKMClothingSimulationInteractorBase::SetNumSubsteps(int32 NumSubsteps)
{
	using namespace UE::Chaos::Deformable;
	Commands.Add(FCommand::CreateLambda([NumSubsteps](FSKMDeformableSimulationBase* SKMSimulation)
		{
			SKMSimulation->SetSolverPropertyValue(Private::NumSubstepsName, NumSubsteps);
		}));
}

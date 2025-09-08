// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothAssetSKMClothingSimulation.h"
#include "ChaosClothAsset/ClothAssetSKMClothingSimulationInteractor.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "ChaosCloth/ChaosClothingSimulationSolver.h"
#include "ChaosClothAsset/ClothAssetBase.h"
#include "ChaosClothAsset/ClothAssetSKMClothingAsset.h"
#include "ChaosClothAsset/ClothComponent.h"  // For FChaosClothSimulationProperties  TODO: Move FChaosClothSimulationProperties to its own header file?
#include "ChaosClothAsset/ClothSimulationProxy.h"
#include "ChaosClothAsset/CollisionSources.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/IConsoleManager.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "ClothCollisionData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ClothAssetSKMClothingSimulation)

namespace UE::Chaos::ClothAsset
{
	FSKMClothingSimulation::FSKMClothingSimulation() = default;
	FSKMClothingSimulation::~FSKMClothingSimulation() = default;

	void FSKMClothingSimulation::ResetConfigProperties()
	{
		check(IsInGameThread());

		// Update collection, facade and outfit interactor
		for (FAssetClothSimulationProperties& Properties : AssetClothSimulationProperties)
		{
			if (const UChaosClothAssetSKMClothingAsset* const ClothAssetSKMClothingAsset = Properties.Key)
			{
				if (const int32 ClothSimulationModelIndex = ClothAssetSKMClothingAsset->GetClothSimulationModelIndex(); ClothSimulationModelIndex != INDEX_NONE)
				{
					if (const UChaosClothAssetBase* const Asset = ClothAssetSKMClothingAsset->GetAsset(); ensure(Asset))  // ClothSimulationModelIndex has already been checked, so the ClothAsset can't be null
					{
						Properties.Value.Initialize(Asset->GetCollections(ClothSimulationModelIndex));
					}
				}
			}
		}
	}

	void FSKMClothingSimulation::RecreateClothSimulationProxy()
	{
		ClothSimulationProxy = MakeShared<FClothSimulationProxy>(*this);
		if (ClothSimulationProxy.IsValid())
		{
			// Re-add all assets to the proxy
			ClothSimulationProxy->PostConstructor();
		}
	}

	UChaosClothAssetInteractor* FSKMClothingSimulation::GetPropertyInteractor(const UChaosClothAssetBase* Asset, int32 ModelIndex) const
	{
		const int32 SimulationGroupId = GetSimulationGroupId(Asset, ModelIndex);
		checkf(SimulationGroupId != INDEX_NONE, TEXT("Invalid arguments"));
		return AssetClothSimulationProperties[SimulationGroupId].Value.ClothOutfitInteractor;
	}

	void FSKMClothingSimulation::Initialize()
	{
		Shutdown();
		CollisionSources = MakeUnique<FCollisionSources>();
		ClothSimulationProxy = MakeShared<FClothSimulationProxy>(*this);
	}

	void FSKMClothingSimulation::Shutdown()
	{
		DestroyActors();
		OwnerComponent = nullptr;
		CollisionSources = nullptr;
		ClothSimulationProxy = nullptr;
	}

	void FSKMClothingSimulation::FillContext(const USkeletalMeshComponent* /*InComponent*/, float InDeltaTime, IClothingSimulationContext* InOutContext, bool /*bIsInitialization*/) const
	{
		if (FSKMClothingSimulationContext* const Context = static_cast<FSKMClothingSimulationContext*>(InOutContext))
		{
			Context->DeltaTime = InDeltaTime;
		}
	}

	void FSKMClothingSimulation::CreateActor(USkeletalMeshComponent* InOwnerComponent, const UClothingAssetBase* ClothingAsset, int32 SimDataIndex)
	{
		check(InOwnerComponent);
		if (const UChaosClothAssetSKMClothingAsset* const ClothAssetSKMClothingAsset = Cast<UChaosClothAssetSKMClothingAsset>(ClothingAsset))
		{
			if (const int32 ClothSimulationModelIndex = ClothAssetSKMClothingAsset->GetClothSimulationModelIndex(); ClothSimulationModelIndex != INDEX_NONE)
			{
				const UChaosClothAssetBase* const ClothAsset = ClothAssetSKMClothingAsset->GetAsset();
				check(ClothAsset);

				const int32 NumClothSimulationModels = ClothAsset->GetNumClothSimulationModels();
				check(ClothSimulationModelIndex < NumClothSimulationModels);

				// Keep track of the component
				if (!OwnerComponent || OwnerComponent != InOwnerComponent)
				{
					checkf(!OwnerComponent, TEXT("IClothingSimulation::CreateActor() can't be called from multiple components."));
					OwnerComponent = InOwnerComponent;

					// Set the collision sources when CreateActor is setting the component
					checkf(CollisionSources, TEXT("IClothingSimulation::Initialize() must be called before calling IClothingSimulation::CreateActor()."));
					CollisionSources->SetOwnerComponent(OwnerComponent);
					CollisionSources->SetCollideWithEnvironment(OwnerComponent->bCollideWithEnvironment);
				}

				// Add this asset to the asset list, matching its SimDataIndex position in the array
				const int32 PrevNum = AssetClothSimulationProperties.Num();
				AssetClothSimulationProperties.Reserve(SimDataIndex + 1);
				for (int32 Index = PrevNum; Index <= SimDataIndex; ++Index)
				{
					AssetClothSimulationProperties.Emplace(nullptr, FChaosClothSimulationProperties());
				}

				// Set the properties for this SimDataIndex, but only if the ClothAsset/OutfitPiece isn't already used (the same cloth asset can be used in multiple render sections)
				auto ClothAssetPredicate = [ClothAsset, ClothSimulationModelIndex](const FAssetClothSimulationProperties& Properties)
					{
						return Properties.Key &&
							Properties.Key->GetAsset() == ClothAsset &&
							Properties.Key->GetClothSimulationModelIndex() == ClothSimulationModelIndex;
					};

				const int32 FirstSimDataIndex = AssetClothSimulationProperties.IndexOfByPredicate(ClothAssetPredicate);
				if (FirstSimDataIndex == INDEX_NONE)
				{
					FChaosClothSimulationProperties& ClothSimulationProperties = AssetClothSimulationProperties[SimDataIndex].Value;

					ClothSimulationProperties.Initialize(ClothAsset->GetCollections(ClothSimulationModelIndex));
				}
				else if (!ensureMsgf(SimDataIndex > FirstSimDataIndex, TEXT("CreateActor should be called with ascending SimDataIndex")))
				{
					Swap(AssetClothSimulationProperties[SimDataIndex].Value, AssetClothSimulationProperties[FirstSimDataIndex].Value);  // Otherwise the properties must be swapped
				}

				AssetClothSimulationProperties[SimDataIndex].Key = ClothAssetSKMClothingAsset;
			}
		}
	}

	void FSKMClothingSimulation::EndCreateActor()
	{
		if (ClothSimulationProxy.IsValid())
		{
			// Add all assets to the proxy
			ClothSimulationProxy->PostConstructor();
		}
	}

	void FSKMClothingSimulation::DestroyActors()
	{
		AssetClothSimulationProperties.Reset();
	}

	bool FSKMClothingSimulation::ShouldSimulate() const
	{
		if (!OwnerComponent)
		{
			return false;
		}
		for (const FAssetClothSimulationProperties& Properties : AssetClothSimulationProperties)
		{
			if (const UChaosClothAssetSKMClothingAsset* const ClothAssetSKMClothingAsset = Properties.Key)
			{
				if (ClothAssetSKMClothingAsset->GetClothSimulationModelIndex() != INDEX_NONE)
				{
					return true;
				}
			}
		}
		return false;
	}

	void FSKMClothingSimulation::Simulate(const IClothingSimulationContext* Context)
	{
		if (const FSKMClothingSimulationContext* const SKMClothingSimulationContext = static_cast<const FSKMClothingSimulationContext*>(Context))
		{
			if (ClothSimulationProxy.IsValid())
			{
				constexpr bool bUseParallelTask = false;  // The SKM component already deals with calling Simulate() in its own parallel task
				ClothSimulationProxy->Tick_GameThread(SKMClothingSimulationContext->DeltaTime, bUseParallelTask);
			}
		}
		// Reset the bNeedsResetRestLengths at every pass
		bNeedsResetRestLengths = false;
	}

	void FSKMClothingSimulation::GetSimulationData(TMap<int32, FClothSimulData>& OutData, const USkeletalMeshComponent* /*InOwnerComponent*/, const USkinnedMeshComponent* /*OverrideComponent*/) const
	{
		if (ClothSimulationProxy.IsValid())
		{
			OutData = ClothSimulationProxy->GetCurrentSimulationData_AnyThread();  // TODO: Add a way to get the simulationdata without the unnecessary copy: GetCurrentSimulationData_GameThread(TMap<int32, FClothSimulData>& OutData)?
		}
		else
		{
			OutData.Reset();
		}
	}

	FBoxSphereBounds FSKMClothingSimulation::GetBounds(const USkeletalMeshComponent* /*InOwnerComponent*/) const
	{
		if (ClothSimulationProxy.IsValid())
		{
			return ClothSimulationProxy->CalculateBounds_AnyThread();
		}
		return FBoxSphereBounds(ForceInit);
	}

	void FSKMClothingSimulation::AddExternalCollisions(const FClothCollisionData& Data)
	{
		if (CollisionSources)
		{
			CollisionSources->AddExternalCollisions(Data);
		}
	}

	void FSKMClothingSimulation::ClearExternalCollisions()
	{
		if (CollisionSources)
		{
			CollisionSources->ClearExternalCollisions();
		}
	}

	void FSKMClothingSimulation::GetCollisions(FClothCollisionData& OutCollisions, bool bIncludeExternal) const
	{
		OutCollisions.Reset();
	}

	void FSKMClothingSimulation::SetNumIterations(int32 NumIterations)
	{
		for (const TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>& SolverPropertyFacade : GetSolverPropertyFacades())
		{
			if (SolverPropertyFacade)
			{
				SolverPropertyFacade->SetValue(::Chaos::FClothingSimulationSolver::NumIterationsName, NumIterations);
			}
		}
	}

	void FSKMClothingSimulation::SetMaxNumIterations(int32 MaxNumIterations)
	{
		for (const TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>& SolverPropertyFacade : GetSolverPropertyFacades())
		{
			if (SolverPropertyFacade)
			{
				SolverPropertyFacade->SetValue(::Chaos::FClothingSimulationSolver::MaxNumIterationsName, MaxNumIterations);
			}
		}
	}

	void FSKMClothingSimulation::SetNumSubsteps(int32 NumSubsteps)
	{
		for (const TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>& SolverPropertyFacade : GetSolverPropertyFacades())
		{
			if (SolverPropertyFacade)
			{
				SolverPropertyFacade->SetValue(::Chaos::FClothingSimulationSolver::NumSubstepsName, NumSubsteps);
			}
		}
	}

	const USkinnedMeshComponent& FSKMClothingSimulation::GetOwnerComponent() const
	{
		checkf(OwnerComponent, TEXT("No actors, owner component not set. Call CreateActor first."));
		return *Cast<USkinnedMeshComponent>(OwnerComponent);
	}

	TArray<const UChaosClothAssetBase*> FSKMClothingSimulation::GetAssets() const
	{
		TArray<const UChaosClothAssetBase*> Assets;
		Assets.Reserve(AssetClothSimulationProperties.Num());
		for (const FAssetClothSimulationProperties& Properties : AssetClothSimulationProperties)
		{
			if (const UChaosClothAssetSKMClothingAsset* const ClothAssetSKMClothingAsset = Properties.Key)
			{
				if (const UChaosClothAssetBase* const Asset = ClothAssetSKMClothingAsset->GetAsset())
				{
					Assets.AddUnique(Asset);
				}
			}
		}
		return Assets;
	}

	int32 FSKMClothingSimulation::GetSimulationGroupId(const UChaosClothAssetBase* Asset, int32 ModelIndex) const
	{
		for (int32 Index = 0; Index < AssetClothSimulationProperties.Num(); ++Index)
		{
			const FAssetClothSimulationProperties& Properties = AssetClothSimulationProperties[Index];
			if (const UChaosClothAssetSKMClothingAsset* const ClothAssetSKMClothingAsset = Properties.Key)
			{
				if (ClothAssetSKMClothingAsset->GetAsset() == Asset &&
					ClothAssetSKMClothingAsset->GetClothSimulationModelIndex() == ModelIndex)
				{
					return Index;
				}
			}
		}
		return INDEX_NONE;
	}

	const FReferenceSkeleton* FSKMClothingSimulation::GetReferenceSkeleton() const
	{
		checkf(OwnerComponent, TEXT("No actors, owner component not set. Call CreateActor first."));
		return OwnerComponent->GetSkinnedAsset() ? &OwnerComponent->GetSkinnedAsset()->GetRefSkeleton() : nullptr;
	}

	EClothingTeleportMode FSKMClothingSimulation::GetClothTeleportMode() const
	{
		checkf(OwnerComponent, TEXT("No actors, owner component not set. Call CreateActor first."));
		return OwnerComponent->ClothTeleportMode;
	}

	bool FSKMClothingSimulation::IsSimulationEnabled() const
	{
		return OwnerComponent->CanSimulateClothing();
	}

	bool FSKMClothingSimulation::IsSimulationSuspended() const
	{
		return OwnerComponent->IsClothingSimulationSuspended();
	}

	float FSKMClothingSimulation::GetClothGeometryScale() const
	{
		return OwnerComponent->ClothGeometryScale;
	}

	const TArray<TSharedPtr<const FManagedArrayCollection>>& FSKMClothingSimulation::GetPropertyCollections(const UChaosClothAssetBase* Asset, int32 ModelIndex) const
	{
		const int32 SimulationGroupId = GetSimulationGroupId(Asset, ModelIndex);
		checkf(SimulationGroupId != INDEX_NONE, TEXT("Invalid arguments"));
		return AssetClothSimulationProperties[SimulationGroupId].Value.PropertyCollections;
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

	bool FSKMClothingSimulation::HasAnyRenderClothMappingData(int32 LodIndex) const
	{
		if (const USkeletalMesh* const SkeletalMesh = OwnerComponent->GetSkeletalMeshAsset())
		{
			if (const FSkeletalMeshRenderData* const SkeletalMeshRenderData = SkeletalMesh->GetResourceForRendering())
			{
				if (SkeletalMeshRenderData->LODRenderData.IsValidIndex(LodIndex))
				{
					for (const FSkelMeshRenderSection& SkelMeshRenderSection : SkeletalMeshRenderData->LODRenderData[LodIndex].RenderSections)
					{
						if (SkelMeshRenderSection.HasClothingData() &&
							AssetClothSimulationProperties.IsValidIndex(SkelMeshRenderSection.CorrespondClothAssetIndex))
						{
							if (const UChaosClothAssetSKMClothingAsset* const ClothAssetSKMClothingAsset = AssetClothSimulationProperties[SkelMeshRenderSection.CorrespondClothAssetIndex].Key)
							{
								if (SkelMeshRenderSection.ClothingData.AssetGuid == ClothAssetSKMClothingAsset->GetAssetGuid() &&
									SkelMeshRenderSection.ClothingData.AssetLodIndex == LodIndex)
								{
									return true;
								}
							}
						}
					}
				}
			}
		}
		return false;
	}

	void FSKMClothingSimulation::AddReferencedObjects(FReferenceCollector& Collector)
	{
		for (FAssetClothSimulationProperties& Properties : AssetClothSimulationProperties)
		{
			if (Properties.Key && Properties.Value.ClothOutfitInteractor)
			{
				Collector.AddReferencedObject(Properties.Value.ClothOutfitInteractor);
			}
		}
	}

	FString FSKMClothingSimulation::GetReferencerName() const
	{
		return TEXT("UE::Chaos::ClothAsset::FSKMClothingSimulation");
	}

	const FChaosClothSimulationProperties* FSKMClothingSimulation::GetSolverProperties() const
	{
		for (const FAssetClothSimulationProperties& Properties : AssetClothSimulationProperties)
		{
			if (const UChaosClothAssetSKMClothingAsset* const ClothAssetSKMClothingAsset = Properties.Key)
			{
				if (ClothAssetSKMClothingAsset->GetAsset())
				{
					return &Properties.Value;  // Return the properties for the first valid asset for now, there might be way to improve this in the future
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

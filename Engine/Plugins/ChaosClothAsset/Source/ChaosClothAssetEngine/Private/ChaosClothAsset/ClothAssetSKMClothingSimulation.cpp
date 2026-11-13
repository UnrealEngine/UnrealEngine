// Copyright Epic Games, Inc. All Rights Reserved.

#include "ChaosClothAsset/ClothAssetSKMClothingSimulation.h"
#include "ChaosClothAsset/ClothAssetSKMClothingSimulationInteractor.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "ChaosCloth/ChaosClothingSimulationSolver.h"
#include "ChaosClothAsset/ClothAssetBase.h"
#include "ChaosClothAsset/ClothAssetSKMClothingAsset.h"
#include "ChaosClothAsset/ClothComponent.h"  // For FChaosClothSimulationProperties  TODO: Move FChaosClothSimulationProperties to its own header file?
#include "ChaosClothAsset/ClothSimulationModel.h"
#include "ChaosClothAsset/ClothSimulationProxy.h"
#include "ChaosDeformableBase/CollisionSources.h"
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

	FSKMClothingSimulation::FAssetModelLocation FSKMClothingSimulation::FindAssetModel(const UChaosClothAssetBase* Asset, int32 ModelIndex) const
	{
		if (!Asset || ModelIndex == INDEX_NONE)
		{
			return {};  // Never match an unassigned asset model entry
		}
		for (int32 SimDataIndex = 0; SimDataIndex < AssetClothSimulationProperties.Num(); ++SimDataIndex)
		{
			const UChaosClothAssetSKMClothingAsset* const ClothingData = AssetClothSimulationProperties[SimDataIndex].Key;
			if (!ClothingData)
			{
				continue;
			}
			for (int32 AssetModelIndex = 0; AssetModelIndex < ClothingData->GetNumAssetModels(); ++AssetModelIndex)
			{
				if (ClothingData->GetAssetModelAsset(AssetModelIndex) == Asset && ClothingData->GetSimulationModelIndex(AssetModelIndex) == ModelIndex)
				{
					return { SimDataIndex, AssetModelIndex };
				}
			}
		}
		return {};
	}

	void FSKMClothingSimulation::ResetConfigProperties()
	{
		check(IsInGameThread());

		// Re-initialize each owning asset model's properties from its asset. Duplicate pairs share the owner's properties.
		for (int32 SimDataIndex = 0; SimDataIndex < AssetClothSimulationProperties.Num(); ++SimDataIndex)
		{
			FAssetClothSimulationProperties& GroupProperties = AssetClothSimulationProperties[SimDataIndex];
			const UChaosClothAssetSKMClothingAsset* const ClothingData = GroupProperties.Key;
			if (!ClothingData)
			{
				continue;
			}
			const int32 NumAssetModels = FMath::Min(ClothingData->GetNumAssetModels(), GroupProperties.Value.Num());
			for (int32 AssetModelIndex = 0; AssetModelIndex < NumAssetModels; ++AssetModelIndex)
			{
				const UChaosClothAssetBase* const Asset = ClothingData->GetAssetModelAsset(AssetModelIndex);
				const int32 ClothSimulationModelIndex = ClothingData->GetSimulationModelIndex(AssetModelIndex);
				if (Asset && ClothSimulationModelIndex != INDEX_NONE)
				{
					const FAssetModelLocation Owner = FindAssetModel(Asset, ClothSimulationModelIndex);
					if (Owner.SimDataIndex == SimDataIndex && Owner.AssetModelIndex == AssetModelIndex)  // Only the first occurrence owns the properties
					{
						GroupProperties.Value[AssetModelIndex].Initialize(Asset->GetCollections(ClothSimulationModelIndex));  // Keeps the owner's property interactor and rebinds it to the new facades
					}
				}
			}
		}
		++PropertyFacadesRevision;  // The aggregate clothing interactors refresh their facades on their next Sync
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

	const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>>& FSKMClothingSimulation::GetModelPropertyFacades(const UChaosClothAssetBase* Asset, int32 ModelIndex) const
	{
		static const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>> EmptyFacades;
		const FAssetModelLocation Location = FindAssetModel(Asset, ModelIndex);
		if (!Location.IsValid() || !AssetClothSimulationProperties[Location.SimDataIndex].Value.IsValidIndex(Location.AssetModelIndex))
		{
			return EmptyFacades;
		}
		return AssetClothSimulationProperties[Location.SimDataIndex].Value[Location.AssetModelIndex].CollectionPropertyFacades;
	}

	const TArray<TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>>& FSKMClothingSimulation::GetModelAssetPropertyFacades(const UChaosClothAssetBase* Asset, int32 ModelIndex) const
	{
		static const TArray<TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>> EmptyFacades;
		const FAssetModelLocation Location = FindAssetModel(Asset, ModelIndex);
		if (!Location.IsValid() || !AssetClothSimulationProperties[Location.SimDataIndex].Value.IsValidIndex(Location.AssetModelIndex))
		{
			return EmptyFacades;
		}
		return AssetClothSimulationProperties[Location.SimDataIndex].Value[Location.AssetModelIndex].AssetCollectionPropertyFacades;
	}

	UChaosClothAssetInteractor* FSKMClothingSimulation::GetPropertyInteractor(const UChaosClothAssetBase* Asset, int32 ModelIndex) const
	{
		const FAssetModelLocation Owner = FindAssetModel(Asset, ModelIndex);
		checkf(Owner.IsValid(), TEXT("Invalid arguments"));
		const TArray<FChaosClothSimulationProperties>& OwnerProperties = AssetClothSimulationProperties[Owner.SimDataIndex].Value;
		return OwnerProperties.IsValidIndex(Owner.AssetModelIndex) ? OwnerProperties[Owner.AssetModelIndex].ClothOutfitInteractor.Get() : nullptr;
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

	void FSKMClothingSimulation::FillContextAndPrepareTick(const USkeletalMeshComponent* /*InComponent*/, float InDeltaTime, IClothingSimulationContext* InOutContext, bool bIsInitialization, bool bForceTeleportResetOnly)
	{
		if (FSKMClothingSimulationContext* const Context = static_cast<FSKMClothingSimulationContext*>(InOutContext))
		{
			Context->DeltaTime = InDeltaTime;
		}
		if (!bIsInitialization) // Actual context and cloths will be initialized as part of EndCreateActor when initializing
		{
			if (ClothSimulationProxy.IsValid())
			{
				if (bForceTeleportResetOnly)
				{
					ClothSimulationProxy->ForcePendingReset_GameThread();
				}
				else
				{
					ClothSimulationProxy->PreProcess_GameThread(InDeltaTime);
					ClothSimulationProxy->PreSimulate_GameThread(InDeltaTime);

					// Reset the bNeedsResetRestLengths at every pass
					bNeedsResetRestLengths = false;
				}
			}
		}

	}

	void FSKMClothingSimulation::CreateActor(USkeletalMeshComponent* InOwnerComponent, const UClothingAssetBase* ClothingAsset, int32 SimDataIndex)
	{
		check(InOwnerComponent);
		const UChaosClothAssetSKMClothingAsset* const ClothAssetSKMClothingAsset = Cast<UChaosClothAssetSKMClothingAsset>(ClothingAsset);
		if (!ClothAssetSKMClothingAsset)
		{
			return;
		}

		// Keep track of the component
		if (!OwnerComponent || OwnerComponent != InOwnerComponent)
		{
			checkf(!OwnerComponent, TEXT("IClothingSimulationInterface::CreateActor() can't be called from multiple components."));
			OwnerComponent = InOwnerComponent;

			// Set the collision sources when CreateActor is setting the component
			checkf(CollisionSources, TEXT("IClothingSimulationInterface::Initialize() must be called before calling IClothingSimulationInterface::CreateActor()."));
			CollisionSources->SetOwnerComponent(OwnerComponent);
			CollisionSources->SetCollideWithEnvironment(OwnerComponent->bCollideWithEnvironment);
		}

		// Add this Clothing Data to the group list, matching its SimDataIndex position in the array. CreateActor is called with ascending SimDataIndex.
		const int32 PrevNum = AssetClothSimulationProperties.Num();
		ensureMsgf(SimDataIndex >= PrevNum, TEXT("CreateActor should be called with ascending SimDataIndex"));
		AssetClothSimulationProperties.Reserve(SimDataIndex + 1);
		for (int32 Index = PrevNum; Index <= SimDataIndex; ++Index)
		{
			AssetClothSimulationProperties.Emplace(nullptr, TArray<FChaosClothSimulationProperties>());
		}

		FAssetClothSimulationProperties& GroupProperties = AssetClothSimulationProperties[SimDataIndex];
		GroupProperties.Key = ClothAssetSKMClothingAsset;
		const int32 NumAssetModels = ClothAssetSKMClothingAsset->GetNumAssetModels();
		GroupProperties.Value.SetNum(NumAssetModels);

		// Initialize each asset model's properties. The same (Asset, ModelIndex) pair can be used by several asset models or Clothing Data;
		// only its first occurrence is initialized, the others resolve to that owner through FindAssetModel.
		for (int32 AssetModelIndex = 0; AssetModelIndex < NumAssetModels; ++AssetModelIndex)
		{
			const UChaosClothAssetBase* const ClothAsset = ClothAssetSKMClothingAsset->GetAssetModelAsset(AssetModelIndex);
			const int32 ClothSimulationModelIndex = ClothAssetSKMClothingAsset->GetSimulationModelIndex(AssetModelIndex);
			if (!ClothAsset || ClothSimulationModelIndex == INDEX_NONE || ClothSimulationModelIndex >= ClothAsset->GetNumClothSimulationModels())
			{
				continue;
			}

			const FAssetModelLocation Owner = FindAssetModel(ClothAsset, ClothSimulationModelIndex);
			if (Owner.SimDataIndex == SimDataIndex && Owner.AssetModelIndex == AssetModelIndex)  // Only the first occurrence owns the properties
			{
				GroupProperties.Value[AssetModelIndex].Initialize(ClothAsset->GetCollections(ClothSimulationModelIndex));  // Creates the owner's property interactor with its facades
			}
		}
		++PropertyFacadesRevision;  // The aggregate clothing interactors refresh their facades on their next Sync
	}

	void FSKMClothingSimulation::EndCreateActor()
	{
		CalculateLODHasAnyRenderClothMappingData();

		if (ClothSimulationProxy.IsValid())
		{
			// Add all assets to the proxy
			ClothSimulationProxy->PostConstructor();
		}
	}

	void FSKMClothingSimulation::DestroyActors()
	{
		AssetClothSimulationProperties.Reset();
		LODHasAnyRenderClothMappingData.Reset();
	}

	bool FSKMClothingSimulation::ShouldSimulateLOD(int32 OwnerLODIndex) const
	{
		if (!OwnerComponent)
		{
			return false;
		}
		return LODHasAnyRenderClothMappingData.IsValidIndex(OwnerLODIndex) && LODHasAnyRenderClothMappingData[OwnerLODIndex] && HasAnySimulationMeshData(OwnerLODIndex);
	}

	void FSKMClothingSimulation::Simulate_AnyThread(const IClothingSimulationContext* Context)
	{
		if (const FSKMClothingSimulationContext* const SKMClothingSimulationContext = static_cast<const FSKMClothingSimulationContext*>(Context))
		{
			if (ClothSimulationProxy.IsValid())
			{
				ClothSimulationProxy->Tick();
			}
		}
	}
	
	void FSKMClothingSimulation::ForceClothNextUpdateTeleportAndReset_AnyThread()
	{
		// Do nothing here. This is handled in FillContextAndPrepareTick
	}

	void FSKMClothingSimulation::HardResetSimulation(const IClothingSimulationContext* InContext)
	{
		ResetConfigProperties();
		if (ClothSimulationProxy.IsValid())
		{
			ClothSimulationProxy->HardResetSimulation_GameThread();
		}
	}

	void FSKMClothingSimulation::AppendSimulationData(TMap<int32, FClothSimulData>& InOutData, const USkeletalMeshComponent* /*InOwnerComponent*/, const USkinnedMeshComponent* /*OverrideComponent*/) const
	{
		if (ClothSimulationProxy.IsValid())
		{
			ClothSimulationProxy->PostSimulate_GameThread(&InOutData);
			ClothSimulationProxy->PostProcess_GameThread(&InOutData);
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
		Assets.Reserve(AssetClothSimulationProperties.Num());  // At least one asset per Clothing Data
		for (const FAssetClothSimulationProperties& GroupProperties : AssetClothSimulationProperties)
		{
			if (const UChaosClothAssetSKMClothingAsset* const ClothingData = GroupProperties.Key)
			{
				for (int32 AssetModelIndex = 0; AssetModelIndex < ClothingData->GetNumAssetModels(); ++AssetModelIndex)
				{
					if (const UChaosClothAssetBase* const Asset = ClothingData->GetAssetModelAsset(AssetModelIndex))
					{
						Assets.AddUnique(Asset);
					}
				}
			}
		}
		return Assets;
	}

	TSharedPtr<const FChaosClothSimulationModel> FSKMClothingSimulation::GetActiveClothSimulationModel(const UChaosClothAssetBase* Asset, int32 ModelIndex) const
	{
		const FAssetModelLocation Location = FindAssetModel(Asset, ModelIndex);
		if (Location.IsValid())
		{
			if (const UChaosClothAssetSKMClothingAsset* const ClothingData = AssetClothSimulationProperties[Location.SimDataIndex].Key)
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
		return FindAssetModel(Cast<const UChaosClothAssetBase>(Asset), ModelIndex).SimDataIndex;
	}

	int32 FSKMClothingSimulation::GetNextLinkedSimulationGroupId(int32 PrevSimulationGroupId) const
	{
		// Two Clothing Data are linked when they bind the identical ordered asset model composition
		auto HasSameAssetModels = [](const UChaosClothAssetSKMClothingAsset& ClothingData, const UChaosClothAssetSKMClothingAsset& OtherClothingData)
			{
				if (ClothingData.GetNumAssetModels() != OtherClothingData.GetNumAssetModels())
				{
					return false;
				}
				for (int32 AssetModelIndex = 0; AssetModelIndex < ClothingData.GetNumAssetModels(); ++AssetModelIndex)
				{
					if (ClothingData.GetAssetModelAsset(AssetModelIndex) != OtherClothingData.GetAssetModelAsset(AssetModelIndex) ||
						ClothingData.GetSimulationModelIndex(AssetModelIndex) != OtherClothingData.GetSimulationModelIndex(AssetModelIndex))
					{
						return false;
					}
				}
				return true;
			};

		if (AssetClothSimulationProperties.IsValidIndex(PrevSimulationGroupId))
		{
			if (const UChaosClothAssetSKMClothingAsset* const ClothingData = AssetClothSimulationProperties[PrevSimulationGroupId].Key)
			{
				for (int32 SimDataIndex = PrevSimulationGroupId + 1; SimDataIndex < AssetClothSimulationProperties.Num(); ++SimDataIndex)
				{
					if (const UChaosClothAssetSKMClothingAsset* const NextClothingData = AssetClothSimulationProperties[SimDataIndex].Key)
					{
						if (HasSameAssetModels(*ClothingData, *NextClothingData))
						{
							return SimDataIndex;
						}
					}
				}
			}
		}
		return INDEX_NONE;
	}

	void FSKMClothingSimulation::GatherSimulationGroups(TArray<FSimulationGroupDescriptor>& OutSimulationGroups) const
	{
		// Every bound Clothing Data keys a render section and a simulation data slot, even when it shares its cloths with another group
		for (int32 SimDataIndex = 0; SimDataIndex < AssetClothSimulationProperties.Num(); ++SimDataIndex)
		{
			const UChaosClothAssetSKMClothingAsset* const ClothingData = AssetClothSimulationProperties[SimDataIndex].Key;
			if (!ClothingData)
			{
				continue;
			}
			FSimulationGroupDescriptor& Descriptor = OutSimulationGroups.AddDefaulted_GetRef();
			Descriptor.SimulationGroupId = SimDataIndex;
			Descriptor.AssetModels.Reserve(ClothingData->GetNumAssetModels());
			for (int32 AssetModelIndex = 0; AssetModelIndex < ClothingData->GetNumAssetModels(); ++AssetModelIndex)
			{
				Descriptor.AssetModels.Emplace(ClothingData->GetAssetModelAsset(AssetModelIndex), ClothingData->GetSimulationModelIndex(AssetModelIndex));
			}
		}
	}

	const FReferenceSkeleton* FSKMClothingSimulation::GetReferenceSkeleton() const
	{
		checkf(OwnerComponent, TEXT("No actors, owner component not set. Call CreateActor first."));
		return OwnerComponent->GetSkinnedAsset() ? &OwnerComponent->GetSkinnedAsset()->GetRefSkeleton() : nullptr;
	}

	EClothingTeleportMode FSKMClothingSimulation::GetTeleportMode() const
	{
		checkf(OwnerComponent, TEXT("No actors, owner component not set. Call CreateActor first."));
		return OwnerComponent->ClothTeleportMode;
	}

	bool FSKMClothingSimulation::IsSimulationEnabled() const
	{
		checkf(OwnerComponent, TEXT("No actors, owner component not set. Call CreateActor first."));
		return OwnerComponent->CanSimulateClothing();
	}

	bool FSKMClothingSimulation::IsSimulationSuspended() const
	{
		checkf(OwnerComponent, TEXT("No actors, owner component not set. Call CreateActor first."));
		return OwnerComponent->IsClothingSimulationSuspended();
	}

	float FSKMClothingSimulation::GetGeometryScale() const
	{
		checkf(OwnerComponent, TEXT("No actors, owner component not set. Call CreateActor first."));
		return OwnerComponent->ClothGeometryScale;
	}

	const TArray<TSharedPtr<const FManagedArrayCollection>>& FSKMClothingSimulation::GetPropertyCollections(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const
	{
		static const TArray<TSharedPtr<const FManagedArrayCollection>> EmptyCollections;
		const FAssetModelLocation Location = FindAssetModel(Cast<const UChaosClothAssetBase>(Asset), ModelIndex);
		if (!Location.IsValid() || !AssetClothSimulationProperties[Location.SimDataIndex].Value.IsValidIndex(Location.AssetModelIndex))
		{
			return EmptyCollections;
		}
		return AssetClothSimulationProperties[Location.SimDataIndex].Value[Location.AssetModelIndex].PropertyCollections;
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
		for (const FAssetClothSimulationProperties& GroupProperties : AssetClothSimulationProperties)
		{
			if (!GroupProperties.Key)
			{
				continue;
			}
			for (const FChaosClothSimulationProperties& Properties : GroupProperties.Value)
			{
				if (Properties.CollectionPropertyFacades.IsValidIndex(LodIndex))
				{
					const TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>& CollectionPropertyFacade = Properties.CollectionPropertyFacades[LodIndex];
					if (CollectionPropertyFacade.IsValid())
					{
						CollectionPropertyFacade->ClearDirtyFlags();
					}
				}
			}
		}
	}

	bool FSKMClothingSimulation::HasAnySimulationMeshData(int32 LodIndex) const
	{
		// Note that for ClothAsset-based simulation, OwnerLODIndex == ClothAssetLODIndex
		for (const FAssetClothSimulationProperties& Properties : AssetClothSimulationProperties)
		{
			if (const UChaosClothAssetSKMClothingAsset* const ClothAssetSKMClothingAsset = Properties.Key)
			{
				if (ClothAssetSKMClothingAsset->HasAnySimulationMeshData(LodIndex))
				{
					return true;
				}
			}
		}
		return false;
	}

	void FSKMClothingSimulation::AddReferencedObjects(FReferenceCollector& Collector)
	{
		for (FAssetClothSimulationProperties& GroupProperties : AssetClothSimulationProperties)
		{
			if (!GroupProperties.Key)
			{
				continue;
			}
			for (FChaosClothSimulationProperties& Properties : GroupProperties.Value)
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
		for (const FAssetClothSimulationProperties& GroupProperties : AssetClothSimulationProperties)
		{
			const UChaosClothAssetSKMClothingAsset* const ClothingData = GroupProperties.Key;
			if (!ClothingData)
			{
				continue;
			}
			const int32 NumAssetModels = FMath::Min(ClothingData->GetNumAssetModels(), GroupProperties.Value.Num());
			for (int32 AssetModelIndex = 0; AssetModelIndex < NumAssetModels; ++AssetModelIndex)
			{
				const UChaosClothAssetBase* const Asset = ClothingData->GetAssetModelAsset(AssetModelIndex);
				const int32 ModelIndex = ClothingData->GetSimulationModelIndex(AssetModelIndex);
				if (Asset && ModelIndex != INDEX_NONE && ModelIndex < Asset->GetNumClothSimulationModels())
				{
					// The first valid asset model's properties hold the solver properties shared by every Clothing Data in this simulation.
					// It is its own first occurrence, so CreateActor initialized it.
					return &GroupProperties.Value[AssetModelIndex];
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

	void FSKMClothingSimulation::CalculateLODHasAnyRenderClothMappingData()
	{
		LODHasAnyRenderClothMappingData.Reset();
		if (OwnerComponent)
		{
			if (const USkeletalMesh* const SkeletalMesh = OwnerComponent->GetSkeletalMeshAsset())
			{
				if (const FSkeletalMeshRenderData* const SkeletalMeshRenderData = SkeletalMesh->GetResourceForRendering())
				{
					LODHasAnyRenderClothMappingData.Init(false, SkeletalMeshRenderData->LODRenderData.Num());
					for (int32 LodIndex = 0; LodIndex < SkeletalMeshRenderData->LODRenderData.Num(); ++LodIndex)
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
										LODHasAnyRenderClothMappingData[LodIndex] = true;
										continue;
									}
								}
							}
						}
					}
				}
			}
		}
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

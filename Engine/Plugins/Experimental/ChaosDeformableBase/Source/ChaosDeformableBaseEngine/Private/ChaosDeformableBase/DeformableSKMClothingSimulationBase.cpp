// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ChaosDeformableBase/DeformableSKMClothingSimulationBase.h"
#include "Chaos/CollectionPropertyFacade.h"
#include "ChaosDeformableBase/CollisionSources.h"
#include "ChaosDeformableBase/DeformableSimulationProxyBase.h"
#include "ChaosDeformableBase/DeformableAssetBase.h"
#include "ChaosDeformableBase/DeformableSimulationPropertiesBase.h"
#include "ChaosDeformableBase/DeformableSKMClothingAssetBase.h"
#include "ClothCollisionData.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Rendering/SkeletalMeshRenderData.h"

DEFINE_LOG_CATEGORY_STATIC(LogChaosDeformableSKMClothingSimulation, Log, All);

namespace UE::Chaos::Deformable
{
	FSKMDeformableSimulationBase::FSKMDeformableSimulationBase() = default;
	FSKMDeformableSimulationBase::~FSKMDeformableSimulationBase() = default;

	void FSKMDeformableSimulationBase::RecreateSimulationProxy()
	{
		Proxy = CreateSimulationProxy();
		Proxy->PostConstructor();  // Re-add all assets to the proxy
	}

	void FSKMDeformableSimulationBase::SetSolverPropertyValue(const FName PropertyName, int32 Value)
	{
		for (const TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>& SolverPropertyFacade : GetSolverPropertyFacades())
		{
			if (SolverPropertyFacade)
			{
				SolverPropertyFacade->SetValue(PropertyName, Value);
			}
		}
	}

	FSKMDeformableSimulationBase::FAssetModelLocation FSKMDeformableSimulationBase::FindAssetModel(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const
	{
		if (!Asset || ModelIndex == INDEX_NONE)
		{
			return {};  // Never match an unassigned asset model entry
		}
		for (int32 SimDataIndex = 0; SimDataIndex < GetNumSimulationGroups(); ++SimDataIndex)
		{
			const UDeformableSKMClothingAssetBase* const ClothingData = GetSimulationGroupClothingAsset(SimDataIndex);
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

	int32 FSKMDeformableSimulationBase::FindNextLinkedSimulationGroupId(int32 PrevSimulationGroupId) const
	{
		auto HasSameAssetModels = [](const UDeformableSKMClothingAssetBase& ClothingData, const UDeformableSKMClothingAssetBase& OtherClothingData)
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

		if (const UDeformableSKMClothingAssetBase* const ClothingData = GetSimulationGroupClothingAsset(PrevSimulationGroupId))
		{
			for (int32 SimDataIndex = PrevSimulationGroupId + 1; SimDataIndex < GetNumSimulationGroups(); ++SimDataIndex)
			{
				const UDeformableSKMClothingAssetBase* const NextClothingData = GetSimulationGroupClothingAsset(SimDataIndex);
				if (NextClothingData && HasSameAssetModels(*ClothingData, *NextClothingData))
				{
					return SimDataIndex;
				}
			}
		}
		return INDEX_NONE;
	}

	void FSKMDeformableSimulationBase::PrepareTick_GameThread(float DeltaTime)
	{
		Proxy->PreProcess_GameThread(DeltaTime);
		Proxy->PreSimulate_GameThread(DeltaTime);
	}

	void FSKMDeformableSimulationBase::SetOwnerComponent(USkeletalMeshComponent* InOwnerComponent)
	{
		check(InOwnerComponent);
		if (!OwnerComponent || OwnerComponent != InOwnerComponent)
		{
			checkf(!OwnerComponent, TEXT("IClothingSimulationInterface::CreateActor() can't be called from multiple components."));
			OwnerComponent = InOwnerComponent;

			// Set the collision sources when CreateActor is setting the component
			checkf(CollisionSources, TEXT("IClothingSimulationInterface::Initialize() must be called before calling IClothingSimulationInterface::CreateActor()."));
			CollisionSources->SetOwnerComponent(OwnerComponent);
			CollisionSources->SetCollideWithEnvironment(OwnerComponent->bCollideWithEnvironment);
		}
	}

	void FSKMDeformableSimulationBase::Initialize()
	{
		Shutdown();
		CollisionSources = MakeUnique<FCollisionSources>();
		Proxy = CreateSimulationProxy();  // The assets are added to the proxy in EndCreateActor once all the Clothing Data are known
	}

	void FSKMDeformableSimulationBase::Shutdown()
	{
		DestroyActors();
		OwnerComponent = nullptr;
		Proxy = nullptr;  // Released before the collision sources it references
		CollisionSources = nullptr;
	}

	IClothingSimulationContext* FSKMDeformableSimulationBase::CreateContext()
	{
		return new FSKMDeformableSimulationContext();
	}

	void FSKMDeformableSimulationBase::FillContextAndPrepareTick(const USkeletalMeshComponent* /*InComponent*/, float InDeltaTime, IClothingSimulationContext* InOutContext, bool bIsInitialization, bool bForceTeleportResetOnly)
	{
		if (FSKMDeformableSimulationContext* const Context = static_cast<FSKMDeformableSimulationContext*>(InOutContext))
		{
			Context->DeltaTime = InDeltaTime;
		}
		if (!bIsInitialization && Proxy.IsValid())  // Actual context and simulation objects will be initialized as part of EndCreateActor when initializing
		{
			if (bForceTeleportResetOnly)
			{
				Proxy->ForcePendingReset_GameThread();
			}
			else
			{
				PrepareTick_GameThread(InDeltaTime);
			}
		}
	}

	void FSKMDeformableSimulationBase::DestroyContext(IClothingSimulationContext* Context)
	{
		delete Context;
	}

	void FSKMDeformableSimulationBase::EndCreateActor()
	{
		CalculateLODHasAnyRenderClothMappingData();

		if (Proxy.IsValid())
		{
			// Add all assets to the proxy
			Proxy->PostConstructor();
		}
	}

	void FSKMDeformableSimulationBase::DestroyActors()
	{
		// The proxy outlives the actors, so an async initialization still reading the per Clothing Data properties must finish before the derived classes reset them
		if (Proxy)
		{
			Proxy->WaitForParallelInitialization_GameThread();
		}
		LODHasAnyRenderClothMappingData.Reset();
		SimulationGroupClothingAssets.Reset();
	}

	void FSKMDeformableSimulationBase::InitializeModelProperties(int32 SimDataIndex, int32 AssetModelIndex, const TArray<TSharedRef<const FManagedArrayCollection>>& AssetCollections)
	{
		if (FChaosDeformableSimulationPropertiesBase* const Properties = GetModelProperties(SimDataIndex, AssetModelIndex))
		{
			Properties->Initialize(AssetCollections);
		}
	}

	void FSKMDeformableSimulationBase::AddClothingData(USkeletalMeshComponent* InOwnerComponent, const UDeformableSKMClothingAssetBase& ClothingData, int32 SimDataIndex)
	{
		// Keep track of the component
		SetOwnerComponent(InOwnerComponent);

		// Add this Clothing Data to the group list, matching its SimDataIndex position in the array. CreateActor is called with ascending SimDataIndex.
		ensureMsgf(SimDataIndex >= SimulationGroupClothingAssets.Num(), TEXT("CreateActor should be called with ascending SimDataIndex"));
		if (SimulationGroupClothingAssets.Num() <= SimDataIndex)
		{
			SimulationGroupClothingAssets.SetNum(SimDataIndex + 1);
		}
		SimulationGroupClothingAssets[SimDataIndex] = &ClothingData;
		const int32 NumAssetModels = ClothingData.GetNumAssetModels();
		ResetModelProperties(SimDataIndex, NumAssetModels);

		// Initialize each asset model's properties, only the first occurrence of an (Asset, ModelIndex) pair owns them
		for (int32 AssetModelIndex = 0; AssetModelIndex < NumAssetModels; ++AssetModelIndex)
		{
			const UChaosDeformableAssetBase* const Asset = ClothingData.GetAssetModelAsset(AssetModelIndex);
			const int32 ModelIndex = ClothingData.GetSimulationModelIndex(AssetModelIndex);
			if (!Asset || ModelIndex == INDEX_NONE)
			{
				continue;
			}

			// The stored index isn't re-resolved on load, so it can point past the models of a rebuilt asset
			if (ModelIndex >= Asset->GetNumSimulationModels())
			{
				UE_LOGF(LogChaosDeformableSKMClothingSimulation, Warning, "Clothing Data [%ls]: simulation model %d is missing from Asset [%ls], rebind the Clothing Data. The asset model will not simulate.",
					*ClothingData.GetName(), ModelIndex, *Asset->GetName());
				continue;
			}

			const FAssetModelLocation Owner = FindAssetModel(Asset, ModelIndex);
			if (Owner.SimDataIndex == SimDataIndex && Owner.AssetModelIndex == AssetModelIndex)
			{
				InitializeModelProperties(SimDataIndex, AssetModelIndex, Asset->GetCollections(ModelIndex));
			}
		}
		++PropertyFacadesRevision;  // The aggregate clothing interactors refresh their facades on their next Sync
	}

	void FSKMDeformableSimulationBase::ResetModelConfigProperties()
	{
		// Re-initialize each owning asset model's properties from its asset. Duplicate pairs share the owner's properties.
		for (int32 SimDataIndex = 0; SimDataIndex < GetNumSimulationGroups(); ++SimDataIndex)
		{
			const UDeformableSKMClothingAssetBase* const ClothingData = GetSimulationGroupClothingAsset(SimDataIndex);
			if (!ClothingData)
			{
				continue;
			}
			for (int32 AssetModelIndex = 0; AssetModelIndex < ClothingData->GetNumAssetModels(); ++AssetModelIndex)
			{
				const UChaosDeformableAssetBase* const Asset = ClothingData->GetAssetModelAsset(AssetModelIndex);
				const int32 ModelIndex = ClothingData->GetSimulationModelIndex(AssetModelIndex);
				if (Asset && ModelIndex != INDEX_NONE && ModelIndex < Asset->GetNumSimulationModels())
				{
					const FAssetModelLocation Owner = FindAssetModel(Asset, ModelIndex);
					if (Owner.SimDataIndex == SimDataIndex && Owner.AssetModelIndex == AssetModelIndex)
					{
						InitializeModelProperties(SimDataIndex, AssetModelIndex, Asset->GetCollections(ModelIndex));  // Keeps any per model interactor and rebinds it to the new facades
					}
				}
			}
		}
		++PropertyFacadesRevision;  // The aggregate clothing interactors refresh their facades on their next Sync
	}

	const FChaosDeformableSimulationPropertiesBase* FSKMDeformableSimulationBase::FindModelProperties(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const
	{
		const FAssetModelLocation Location = FindAssetModel(Asset, ModelIndex);
		return Location.IsValid() ? GetModelProperties(Location.SimDataIndex, Location.AssetModelIndex) : nullptr;
	}

	const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>>& FSKMDeformableSimulationBase::GetModelPropertyFacades(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const
	{
		static const TArray<TSharedPtr<::Chaos::Softs::FCollectionPropertyFacade>> EmptyFacades;
		const FChaosDeformableSimulationPropertiesBase* const Properties = FindModelProperties(Asset, ModelIndex);
		return Properties ? Properties->CollectionPropertyFacades : EmptyFacades;
	}

	const TArray<TSharedPtr<const FManagedArrayCollection>>& FSKMDeformableSimulationBase::GetModelPropertyCollections(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const
	{
		static const TArray<TSharedPtr<const FManagedArrayCollection>> EmptyCollections;
		const FChaosDeformableSimulationPropertiesBase* const Properties = FindModelProperties(Asset, ModelIndex);
		return Properties ? Properties->PropertyCollections : EmptyCollections;
	}

	const TArray<TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>>& FSKMDeformableSimulationBase::GetModelAssetPropertyFacades(const UChaosDeformableAssetBase* Asset, int32 ModelIndex) const
	{
		static const TArray<TSharedPtr<const ::Chaos::Softs::FCollectionPropertyConstFacade>> EmptyFacades;
		const FChaosDeformableSimulationPropertiesBase* const Properties = FindModelProperties(Asset, ModelIndex);
		return Properties ? Properties->AssetCollectionPropertyFacades : EmptyFacades;
	}

	void FSKMDeformableSimulationBase::ClearModelPropertiesDirtyFlags(int32 LodIndex) const
	{
		for (int32 SimDataIndex = 0; SimDataIndex < GetNumSimulationGroups(); ++SimDataIndex)
		{
			const UDeformableSKMClothingAssetBase* const ClothingData = GetSimulationGroupClothingAsset(SimDataIndex);
			const int32 NumAssetModels = ClothingData ? ClothingData->GetNumAssetModels() : 0;
			for (int32 AssetModelIndex = 0; AssetModelIndex < NumAssetModels; ++AssetModelIndex)
			{
				const FChaosDeformableSimulationPropertiesBase* const Properties = GetModelProperties(SimDataIndex, AssetModelIndex);
				if (Properties && Properties->CollectionPropertyFacades.IsValidIndex(LodIndex) && Properties->CollectionPropertyFacades[LodIndex].IsValid())
				{
					Properties->CollectionPropertyFacades[LodIndex]->ClearDirtyFlags();
				}
			}
		}
	}

	void FSKMDeformableSimulationBase::AddReferencedObjects(FReferenceCollector& Collector)
	{
		// Keep the Clothing Data visible to the GC so they stay alive and get reference-patched on deletion/reimport
		for (TObjectPtr<const UDeformableSKMClothingAssetBase>& ClothingData : SimulationGroupClothingAssets)
		{
			Collector.AddReferencedObject(ClothingData);
		}
	}

	bool FSKMDeformableSimulationBase::ShouldSimulateLOD(int32 OwnerLODIndex) const
	{
		if (!OwnerComponent)
		{
			return false;
		}
		return LODHasAnyRenderClothMappingData.IsValidIndex(OwnerLODIndex) && LODHasAnyRenderClothMappingData[OwnerLODIndex] && HasAnySimulationMeshData(OwnerLODIndex);
	}

	void FSKMDeformableSimulationBase::Simulate_AnyThread(const IClothingSimulationContext* Context)
	{
		if (Context && Proxy.IsValid())
		{
			Proxy->Tick();
		}
	}

	void FSKMDeformableSimulationBase::ForceClothNextUpdateTeleportAndReset_AnyThread()
	{
		// Do nothing here. This is handled in FillContextAndPrepareTick
	}

	void FSKMDeformableSimulationBase::HardResetSimulation(const IClothingSimulationContext* /*InContext*/)
	{
		ResetConfigProperties();
		if (Proxy.IsValid())
		{
			Proxy->HardResetSimulation_GameThread();
		}
	}

	void FSKMDeformableSimulationBase::AppendSimulationData(TMap<int32, FClothSimulData>& InOutData, const USkeletalMeshComponent* /*InOwnerComponent*/, const USkinnedMeshComponent* /*OverrideComponent*/) const
	{
		if (Proxy.IsValid())
		{
			Proxy->PostSimulate_GameThread(&InOutData);
			Proxy->PostProcess_GameThread(&InOutData);
		}
	}

	FBoxSphereBounds FSKMDeformableSimulationBase::GetBounds(const USkeletalMeshComponent* /*InOwnerComponent*/) const
	{
		return Proxy.IsValid() ? Proxy->CalculateBounds_AnyThread() : FBoxSphereBounds(ForceInit);
	}

	void FSKMDeformableSimulationBase::AddExternalCollisions(const FClothCollisionData& Data)
	{
		if (CollisionSources)
		{
			CollisionSources->AddExternalCollisions(Data);
		}
	}

	void FSKMDeformableSimulationBase::ClearExternalCollisions()
	{
		if (CollisionSources)
		{
			CollisionSources->ClearExternalCollisions();
		}
	}

	int32 FSKMDeformableSimulationBase::GetNumKinematicParticles() const
	{
		return Proxy.IsValid() ? Proxy->GetNumKinematicParticles() : 0;
	}

	int32 FSKMDeformableSimulationBase::GetNumDynamicParticles() const
	{
		return Proxy.IsValid() ? Proxy->GetNumDynamicParticles() : 0;
	}

	int32 FSKMDeformableSimulationBase::GetNumIterations() const
	{
		return Proxy.IsValid() ? Proxy->GetNumIterations() : 0;
	}

	int32 FSKMDeformableSimulationBase::GetNumSubsteps() const
	{
		return Proxy.IsValid() ? Proxy->GetNumSubsteps() : 0;
	}

	FClothCollisionCounts FSKMDeformableSimulationBase::GetColliderCounts() const
	{
		return Proxy.IsValid() ? Proxy->GetColliderCounts() : FClothCollisionCounts();
	}

	float FSKMDeformableSimulationBase::GetSimulationTime() const
	{
		return Proxy.IsValid() ? Proxy->GetSimulationTime() : 0.f;
	}

	bool FSKMDeformableSimulationBase::IsTeleported() const
	{
		return Proxy.IsValid() && Proxy->IsTeleported();
	}

	const USkinnedMeshComponent& FSKMDeformableSimulationBase::GetOwnerComponent() const
	{
		checkf(OwnerComponent, TEXT("No actors, owner component not set. Call CreateActor first."));
		return *OwnerComponent;
	}

	FCollisionSources& FSKMDeformableSimulationBase::GetCollisionSources() const
	{
		checkf(CollisionSources, TEXT("IClothingSimulationInterface::Initialize() must be called before calling GetCollisionSources()."));
		return *CollisionSources;
	}

	const FReferenceSkeleton* FSKMDeformableSimulationBase::GetReferenceSkeleton() const
	{
		checkf(OwnerComponent, TEXT("No actors, owner component not set. Call CreateActor first."));
		return OwnerComponent->GetSkinnedAsset() ? &OwnerComponent->GetSkinnedAsset()->GetRefSkeleton() : nullptr;
	}

	EClothingTeleportMode FSKMDeformableSimulationBase::GetTeleportMode() const
	{
		checkf(OwnerComponent, TEXT("No actors, owner component not set. Call CreateActor first."));
		return OwnerComponent->ClothTeleportMode;
	}

	bool FSKMDeformableSimulationBase::IsSimulationEnabled() const
	{
		checkf(OwnerComponent, TEXT("No actors, owner component not set. Call CreateActor first."));
		return OwnerComponent->CanSimulateClothing();
	}

	bool FSKMDeformableSimulationBase::IsSimulationSuspended() const
	{
		checkf(OwnerComponent, TEXT("No actors, owner component not set. Call CreateActor first."));
		return OwnerComponent->IsClothingSimulationSuspended();
	}

	float FSKMDeformableSimulationBase::GetGeometryScale() const
	{
		checkf(OwnerComponent, TEXT("No actors, owner component not set. Call CreateActor first."));
		return OwnerComponent->ClothGeometryScale;
	}

	bool FSKMDeformableSimulationBase::HasAnySimulationMeshData(int32 LodIndex) const
	{
		// Note that the owner LOD index and the asset LOD index are expected to match
		for (int32 SimulationGroupId = 0; SimulationGroupId < GetNumSimulationGroups(); ++SimulationGroupId)
		{
			if (const UDeformableSKMClothingAssetBase* const ClothingAsset = GetSimulationGroupClothingAsset(SimulationGroupId))
			{
				if (ClothingAsset->HasAnySimulationMeshData(LodIndex))
				{
					return true;
				}
			}
		}
		return false;
	}

	void FSKMDeformableSimulationBase::CalculateLODHasAnyRenderClothMappingData()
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
							if (SkelMeshRenderSection.HasClothingData())
							{
								if (const UDeformableSKMClothingAssetBase* const ClothingAsset = GetSimulationGroupClothingAsset(SkelMeshRenderSection.CorrespondClothAssetIndex))
								{
									if (SkelMeshRenderSection.ClothingData.AssetGuid == ClothingAsset->GetAssetGuid() &&
										SkelMeshRenderSection.ClothingData.AssetLodIndex == LodIndex)
									{
										LODHasAnyRenderClothMappingData[LodIndex] = true;
									}
								}
							}
						}
					}
				}
			}
		}
	}
}  // namespace UE::Chaos::Deformable

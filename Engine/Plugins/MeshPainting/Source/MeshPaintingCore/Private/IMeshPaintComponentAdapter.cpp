// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "IMeshPaintComponentAdapter.h"

#include "Components/MeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Engine/Texture.h"
#include "Engine/World.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialUpdateContext.h"
#include "MeshPaintVertexColors.h"
#include "MeshPaintingCoreTypes.h"
#include "MeshPaintTextureAssets.h"
#include "ObjectCacheContext.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtrTemplates.h"

#if WITH_EDITORONLY_DATA
#include "RenderCooker/TextureBuildData.h"
#endif

//////////////////////////////////////////////////////////////////////////
// IMeshPaintGeometryAdapter

static bool IsTextureSuitableForTexturePainting(UTexture const* InTexture)
{
	return (IsValid(InTexture) &&
		!InTexture->IsNormalMap() &&
		!InTexture->HasHDRSource() && // Currently HDR textures are not supported to paint on.
		InTexture->GetPartial<FTextureBuildData>().Source.IsValid() &&
		InTexture->GetPartial<FTextureBuildData>().Source.GetFormat() != TSF_G16 && // Currently 16 bit textures are not supported to paint on.
		InTexture->GetPartial<FTextureBuildData>().Source.GetBytesPerPixel() > 0 && // Textures' sources must have a known count of bytes per pixel
		(InTexture->GetPartial<FTextureBuildData>().Source.GetBytesPerPixel() <= UE::MeshPaintingCore::GetMaxSupportedBytesPerPixelForPainting())); // Textures' sources must fit in FColor struct to be supported.
}

void IMeshPaintComponentAdapter::DefaultQueryPaintableTextures(int32 MaterialIndex, const UMeshComponent* MeshComponent, int32& OutDefaultIndex, TArray<struct FPaintableTexture>& InOutTextureList)
{
	UE::MeshPaintingCore::QueryMaterialTextures(MeshComponent, MaterialIndex, &IsTextureSuitableForTexturePainting, OutDefaultIndex, InOutTextureList);
}

void IMeshPaintComponentAdapter::ApplyOrRemoveTextureOverride(UTexture* SourceTexture, UTexture* OverrideTexture) const
{
	FMaterialUpdateContext MaterialUpdateContext;
	ApplyOrRemoveTextureOverride(SourceTexture, OverrideTexture, MaterialUpdateContext);
}

void IMeshPaintComponentAdapter::ApplyVertexColorsToAllLODs(UMeshComponent& InOutComponent)
{
	// For adapters made before propagation moved into them, see the overrides of the static and skeletal adapters.
	if (UStaticMeshComponent* StaticMeshComponent = Cast<UStaticMeshComponent>(&InOutComponent))
	{
		UE::MeshPaintingCore::Private::ApplyVertexColorsToAllStaticMeshLODs(StaticMeshComponent);
	}
	else if (USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(&InOutComponent))
	{
		UE::MeshPaintingCore::Private::ApplyVertexColorsToAllSkeletalMeshLODs(*this, SkeletalMeshComponent);
	}
}

void IMeshPaintComponentAdapter::FindTrianglesInSphere(const FVector& ComponentSpaceCenter, const double ComponentSpaceRadius, TArray<uint32>& InOutTriangles) const
{
	InOutTriangles.Append(SphereIntersectTriangles((float)FMath::Square(ComponentSpaceRadius), ComponentSpaceCenter, ComponentSpaceCenter, false));
}

namespace UE::MeshPaintingToolset
{
	namespace Private
	{

		/**
		 * Overrides the texture on a material for the preview. An instance with its own static permutation owns its material
		 * resource, so only the transient override of that resource is set: UMaterialInstance::OverrideTexture would also swap
		 * the saved parameter values of the instance, which a save or a transaction during the preview would capture. Other
		 * materials share a resource with their siblings and go through OverrideTexture.
		 */
		static void OverrideMaterialTexture(UMaterialInterface* InMaterial, UTexture const* InSourceTexture, UTexture* InOverrideTexture, const ERHIFeatureLevel::Type InFeatureLevel, UTexture const* InPreviousOverride = nullptr)
		{
			UMaterialInstance* Instance = Cast<UMaterialInstance>(InMaterial);
			if (Instance == nullptr || !Instance->bHasStaticPermutationResource)
			{
				InMaterial->OverrideTexture(InSourceTexture, InOverrideTexture, InFeatureLevel);
				return;
			}
			// As the engine's OverrideTexture does: a shader map still compiling would list no parameters.
			Instance->FinishPendingShaderMaps();
			FMaterialResource* Resource = Instance->GetMaterialResource(GetFeatureLevelShaderPlatform_Checked(InFeatureLevel));
			if (Resource == nullptr)
			{
				return;
			}
			bool bOverridden = false;
			for (int32 TypeIndex = 0; TypeIndex < NumMaterialTextureParameterTypes; ++TypeIndex)
			{
				const EMaterialTextureParameterType Type = (EMaterialTextureParameterType)TypeIndex;
				for (FMaterialTextureParameterInfo const& Parameter : Resource->GetUniformTextureExpressions(Type))
				{
					// Evaluated for the instance, so a value held by the instance or a parent instance is matched too.
					UTexture* Value = nullptr;
					Parameter.GetGameThreadTextureValue(Instance, *Resource, Value);
					// A removal also clears the override it set where the saved value changed meanwhile, an undo for example.
					const bool bWasOverridden = InOverrideTexture == nullptr && InPreviousOverride != nullptr && Resource->TransientOverrides.GetTextureOverride_GameThread(Type, Parameter) == InPreviousOverride;
					if (Value == InSourceTexture || bWasOverridden)
					{
						Resource->TransientOverrides.SetTextureOverride(Type, Parameter, InOverrideTexture);
						bOverridden = true;
					}
				}
			}
			if (bOverridden)
			{
				Instance->RecacheUniformExpressions(false);
			}
		}
		struct FOverrideData
		{
			TWeakObjectPtr<UTexture> OverrideTexture;
			TSet<ERHIFeatureLevel::Type, DefaultKeyFuncs<ERHIFeatureLevel::Type>, TInlineSetAllocator<1>> OverridenFeatureLevels;
			uint32 Count = 0;
		};

		struct FGlobalTextureOverrideState
		{
			using FOverrideKey = TPair<TWeakObjectPtr<UMaterialInterface>, TWeakObjectPtr<const UTexture>>;

			static void DuplicateOverrideOwnership(const FDefaultTextureOverride* Current, const FDefaultTextureOverride* To)
			{
				TSet<FOverrideKey, DefaultKeyFuncs<FOverrideKey>, TInlineSetAllocator<2>>* Overrides = DefaultTextureOverrideToOverrides.Find(Current);
				if (Overrides)
				{
					for (const FOverrideKey& Pair : *Overrides)
					{
						OverridesData.Find(Pair)->Count += 1;
					}

					// Duplicate the override in case an allocation change the addresses
					DefaultTextureOverrideToOverrides.Add(To, TSet<FOverrideKey>(*Overrides));
				}
			}

			static void TransferOverrideOwnership(const FDefaultTextureOverride* Current, const FDefaultTextureOverride* To)
			{
				TSet<FOverrideKey, DefaultKeyFuncs<FOverrideKey>, TInlineSetAllocator<2>> Overrides;
				if (DefaultTextureOverrideToOverrides.RemoveAndCopyValue(Current, Overrides))
				{
					DefaultTextureOverrideToOverrides.Add(To, MoveTemp(Overrides));
				}
			}

			static void RegisterMaterialOverride(const FDefaultTextureOverride* Requester, UMaterialInterface* Material, const UTexture* SourceTexture, UTexture* OverrrideTexture, const ERHIFeatureLevel::Type FeatureLevel, bool& bOutUpdated)
			{
				TSet<FOverrideKey, DefaultKeyFuncs<FOverrideKey>, TInlineSetAllocator<2>>& Overrides = DefaultTextureOverrideToOverrides.FindOrAdd(Requester);
				
				FOverrideKey Pair = FOverrideKey(TWeakObjectPtr<UMaterialInterface>(Material), TWeakObjectPtr<const UTexture>(SourceTexture));
				uint32 PairHash = GetTypeHash(Pair);

				Overrides.AddByHash(PairHash, Pair);
				
				FOverrideData& OverrideData = OverridesData.FindOrAddByHash(PairHash, Pair);
				
				bool bFeatureLevelAlreadyOverriden = false;
				uint32 FeatureLevelHash = GetTypeHash(FeatureLevel);
				OverrideData.OverridenFeatureLevels.AddByHash(FeatureLevelHash, FeatureLevel, &bFeatureLevelAlreadyOverriden);

				if (OverrideData.Count == 0 || OverrideData.OverrideTexture != OverrrideTexture)
				{
					OverrideData.OverrideTexture = OverrrideTexture;

					for (const ERHIFeatureLevel::Type LevelToUpdate : OverrideData.OverridenFeatureLevels)
					{
						OverrideMaterialTexture(Material, SourceTexture, OverrrideTexture, LevelToUpdate);
						bOutUpdated = true;
					}

					AddMaterialTracking(Pair);
				}
				else if (!bFeatureLevelAlreadyOverriden)
				{
					OverrideData.OverridenFeatureLevels.AddByHash(FeatureLevelHash, FeatureLevel);
					OverrideMaterialTexture(Material, SourceTexture, OverrrideTexture, FeatureLevel);
				}
	
				OverrideData.Count += 1;
			}

			static void RemoveMaterialOverride(const FDefaultTextureOverride* Requester, UMaterialInterface* Material, const UTexture* SourceTexture, bool& bOutUpdated)
			{
				if (TSet<FOverrideKey, DefaultKeyFuncs<FOverrideKey>, TInlineSetAllocator<2>>* Override = DefaultTextureOverrideToOverrides.Find(Requester))
				{
					FOverrideKey Pair = FOverrideKey(TWeakObjectPtr<UMaterialInterface>(Material), TWeakObjectPtr<const UTexture>(SourceTexture));
					uint32 PairHash = GetTypeHash(Pair);

					if (Override->RemoveByHash(PairHash, Pair) > 0)
					{
						if (FOverrideData* OverrideData = OverridesData.FindByHash(PairHash, Pair))
						{
							OverrideData->Count -= 1;
							if (OverrideData->Count == 0)
							{
								for (const ERHIFeatureLevel::Type FeatureLevel : OverrideData->OverridenFeatureLevels)
								{
									OverrideMaterialTexture(Material, SourceTexture, nullptr, FeatureLevel, OverrideData->OverrideTexture.Get());
									bOutUpdated = true;
								}

								OverridesData.RemoveByHash(PairHash, Pair);
								RemoveMaterialTracking(Pair);
							}
						}
					}
				}
			}

			static bool IsOverridden(UMaterialInterface const* InMaterial, UTexture const* InSourceTexture)
			{
				// The key holds the material as it was registered, the lookup doesn't change it.
				const FOverrideKey Pair = FOverrideKey(TWeakObjectPtr<UMaterialInterface>(const_cast<UMaterialInterface*>(InMaterial)), TWeakObjectPtr<const UTexture>(InSourceTexture));
				return OverridesData.Contains(Pair);
			}

			static void FreeOverrideOwnership(const FDefaultTextureOverride* Requester)
			{
				TSet<FOverrideKey, DefaultKeyFuncs<FOverrideKey>, TInlineSetAllocator<2>> Overrides;
				if (DefaultTextureOverrideToOverrides.RemoveAndCopyValue(Requester, Overrides))
				{
					for (const FOverrideKey& Override : Overrides)
					{
						uint32 OverrideHash = GetTypeHash(Override);
						if (FOverrideData* OverrideData = OverridesData.FindByHash(OverrideHash, Override))
						{
							OverrideData->Count -= 1;
							if (OverrideData->Count == 0)
							{
								if (UMaterialInterface* Material = Override.Key.Get())
								{
									if (const UTexture* SourceTexture = Override.Value.Get())
									{
										for (const ERHIFeatureLevel::Type LevelToUpdate : OverrideData->OverridenFeatureLevels)
										{
											OverrideMaterialTexture(Material, SourceTexture, nullptr, LevelToUpdate, OverrideData->OverrideTexture.Get());
										}
									}
								}

								OverridesData.RemoveByHash(OverrideHash, Override);
								RemoveMaterialTracking(Override);
							}
						}
					}
				}
			}

			static void AddMaterialTracking(const FOverrideKey& Override)
			{
				if (MaterialsAndTexturesOverriden.IsEmpty())
				{
					OnObjectModifiedDelegateHandle = FCoreUObjectDelegates::OnObjectModified.AddStatic(&FGlobalTextureOverrideState::OnObjectModified);
					PostEditDelegateHandle = FCoreUObjectDelegates::OnObjectPropertyChanged.AddStatic(&FGlobalTextureOverrideState::OnObjectPropertyChanged);
				}

				TSet<TWeakObjectPtr<const UTexture>, DefaultKeyFuncs<TWeakObjectPtr<const UTexture>>, TInlineSetAllocator<2>>& Textures = MaterialsAndTexturesOverriden.FindOrAdd(Override.Key);
				Textures.Add(Override.Value);
			}

			static void RemoveMaterialTracking(const FOverrideKey& Override)
			{
				uint32 MaterialHash = GetTypeHash(Override.Key);
				if (TSet<TWeakObjectPtr<const UTexture>, DefaultKeyFuncs<TWeakObjectPtr<const UTexture>>, TInlineSetAllocator<2>>* Textures = MaterialsAndTexturesOverriden.FindByHash(MaterialHash, Override.Key))
				{
					Textures->Remove(Override.Value);
					if (Textures->IsEmpty())
					{
						MaterialsAndTexturesOverriden.RemoveByHash(MaterialHash, Override.Key);
						if (MaterialsAndTexturesOverriden.IsEmpty())
						{
							FCoreUObjectDelegates::OnObjectModified.Remove(OnObjectModifiedDelegateHandle);
							FCoreUObjectDelegates::OnObjectPropertyChanged.Remove(PostEditDelegateHandle);
						}
					}
				}
			}

			static void OnObjectModified(UObject* Object)
			{
				if (UMaterialInterface* Material = Cast<UMaterialInterface>(Object))
				{
					FOverrideKey Override;
					Override.Key = Material;
					if (const TSet<TWeakObjectPtr<const UTexture>, DefaultKeyFuncs<TWeakObjectPtr<const UTexture>>, TInlineSetAllocator<2>>* Textures = MaterialsAndTexturesOverriden.Find(Override.Key))
					{
						for (const TWeakObjectPtr<const UTexture>& Texture : *Textures)
						{
							if (const UTexture* RawTexturePtr = Texture.Get())
							{
								Override.Value = Texture;
								if (FOverrideData* OverrideData = OverridesData.Find(Override))
								{
									for (const ERHIFeatureLevel::Type FeatureLevel : OverrideData->OverridenFeatureLevels)
									{
										// The material resource might change because of the modifications. To avoid leaking some temp texture overrides, this just remove the temporary overrides during the modification.
										OverrideMaterialTexture(Material, RawTexturePtr, nullptr, FeatureLevel, OverrideData->OverrideTexture.Get());
									}
								}
							}
						}
					}
				}
			}

			static void OnObjectPropertyChanged(UObject* Object, FPropertyChangedEvent& PropertyChangedEvent)
			{
				if (PropertyChangedEvent.ChangeType != EPropertyChangeType::Interactive)
				{
					if (UMaterialInterface* Material = Cast<UMaterialInterface>(Object))
					{
						FOverrideKey Override;
						Override.Key = Material;
						if (const TSet<TWeakObjectPtr<const UTexture>, DefaultKeyFuncs<TWeakObjectPtr<const UTexture>>, TInlineSetAllocator<2>>* Textures = MaterialsAndTexturesOverriden.Find(Override.Key))
						{
							for (const TWeakObjectPtr<const UTexture>& Texture : *Textures)
							{
								if (const UTexture* RawTexturePtr = Texture.Get())
								{
									Override.Value = Texture;
									if (FOverrideData* OverrideData = OverridesData.Find(Override))
									{
										if (UTexture* OverrideTexture = OverrideData->OverrideTexture.Get())
										{ 
											for (const ERHIFeatureLevel::Type FeatureLevel : OverrideData->OverridenFeatureLevels)
											{
												// Reapply the temporary overrides after the modification.
												OverrideMaterialTexture(Material, RawTexturePtr, OverrideTexture, FeatureLevel);
											}
										}
									}
								}
							}
						}
					}
				}
			}


		private:
			static TMap<FOverrideKey, FOverrideData> OverridesData;
			static TMap<const FDefaultTextureOverride*, TSet<FOverrideKey, DefaultKeyFuncs<FOverrideKey>, TInlineSetAllocator<2>>> DefaultTextureOverrideToOverrides;
			static TMap<TWeakObjectPtr<UMaterialInterface>, TSet<TWeakObjectPtr<const UTexture>, DefaultKeyFuncs<TWeakObjectPtr<const UTexture>>, TInlineSetAllocator<2>>> MaterialsAndTexturesOverriden;

			static FDelegateHandle OnObjectModifiedDelegateHandle;
			static FDelegateHandle PostEditDelegateHandle;
		};

		TMap<FGlobalTextureOverrideState::FOverrideKey, FOverrideData> FGlobalTextureOverrideState::OverridesData;
		TMap<const FDefaultTextureOverride*, TSet<FGlobalTextureOverrideState::FOverrideKey, DefaultKeyFuncs<FGlobalTextureOverrideState::FOverrideKey>, TInlineSetAllocator<2>>> FGlobalTextureOverrideState::DefaultTextureOverrideToOverrides;
		TMap<TWeakObjectPtr<UMaterialInterface>, TSet<TWeakObjectPtr<const UTexture>, DefaultKeyFuncs<TWeakObjectPtr<const UTexture>>, TInlineSetAllocator<2>>> FGlobalTextureOverrideState::MaterialsAndTexturesOverriden;
		FDelegateHandle FGlobalTextureOverrideState::OnObjectModifiedDelegateHandle;
		FDelegateHandle FGlobalTextureOverrideState::PostEditDelegateHandle;
	}


	FDefaultTextureOverride::FDefaultTextureOverride(const FDefaultTextureOverride& InOther)
	{
		operator=(InOther);
	}

	FDefaultTextureOverride::FDefaultTextureOverride(FDefaultTextureOverride&& InOther)
	{
		operator=(MoveTemp(InOther));
	}

	FDefaultTextureOverride& FDefaultTextureOverride::operator=(const FDefaultTextureOverride& InOther)
	{
		Private::FGlobalTextureOverrideState::DuplicateOverrideOwnership(this, &InOther);
		return *this;
	}

	FDefaultTextureOverride& FDefaultTextureOverride::operator=(FDefaultTextureOverride&& InOther)
	{
		Private::FGlobalTextureOverrideState::TransferOverrideOwnership(this, &InOther);
		return *this;
	}

	void FDefaultTextureOverride::ApplyOrRemoveTextureOverride(UMeshComponent* InMeshComponent, UTexture* SourceTexture, UTexture* OverrideTexture, FMaterialUpdateContext& MaterialUpdateContext) const
	{
		ApplyOrRemoveTextureOverride(InMeshComponent, SourceTexture, OverrideTexture, MaterialUpdateContext, EMaterialFilter::All);
	}

	/** True if the instance, or one of its parent instances, holds the texture as a texture parameter value. */
	static bool DoesInstanceChainHoldTexture(UMaterialInstance const* InInstance, UTexture const* InTexture)
	{
		for (UMaterialInstance const* Instance = InInstance; Instance != nullptr; Instance = Cast<UMaterialInstance>(Instance->Parent))
		{
			for (FTextureParameterValue const& ParameterValue : Instance->TextureParameterValues)
			{
				if (ParameterValue.ParameterValue == InTexture)
				{
					return true;
				}
			}
		}
		return false;
	}

	void FDefaultTextureOverride::ApplyOrRemoveTextureOverride(UMeshComponent* InMeshComponent, UTexture* SourceTexture, UTexture* OverrideTexture, FMaterialUpdateContext& MaterialUpdateContext, const EMaterialFilter InMaterialFilter) const
	{
		ApplyOrRemoveTextureOverride(*InMeshComponent->GetWorld(), SourceTexture, OverrideTexture, MaterialUpdateContext, InMaterialFilter);

		// Check to see if the source texture is the special mesh paint texture on the component.
		// But always apply setting override to nullptr which can happen after the SourceTexture is cleared from the component.
		if (InMeshComponent->GetMeshPaintTexture() == SourceTexture || !OverrideTexture)
		{
			InMeshComponent->SetMeshPaintTextureOverride(OverrideTexture);
		}
	}

	void FDefaultTextureOverride::ApplyOrRemoveTextureOverride(UWorld const& InWorld, UTexture* SourceTexture, UTexture* OverrideTexture, FMaterialUpdateContext& MaterialUpdateContext, const EMaterialFilter InMaterialFilter) const
	{
		check(IsInGameThread());

		const ERHIFeatureLevel::Type FeatureLevel = InWorld.GetFeatureLevel();

		TSet<UMaterialInterface*> MaterialsToOverride;

		// Applying the texture override to all materials shows live update throughout the scene not just on painted component.
		FObjectCacheContextScope ObjectCacheScope;
		for (UMaterialInterface* Material : ObjectCacheScope.GetContext().GetMaterialsAffectedByTexture(SourceTexture))
		{
			// Texture overrides are stored on the static resources so walk to first parent with static permutation.
			UMaterialInstance* MaterialInstance = Cast<UMaterialInstance>(Material);
			while (MaterialInstance)
			{
				if (MaterialInstance->bHasStaticPermutationResource)
				{
					break;
				}
				MaterialInstance = Cast<UMaterialInstance>(MaterialInstance->Parent);
			}
			if (MaterialInstance)
			{
				// UMaterialInstance::OverrideTexture swaps a parameter value the instance holds itself to the override texture, so
				// while the override is up the saved value of the instance holds the transient override texture. It is restored on
				// removal, but a save or a transaction while the override is up would capture the transient texture. When a parent
				// instance holds the source texture, the saved value of the parent holds the override texture while it is up, and the
				// removal never clears the slot override of the instance.
				if (InMaterialFilter == EMaterialFilter::SkipInstancesHoldingSourceTexture && DoesInstanceChainHoldTexture(MaterialInstance, SourceTexture))
				{
					continue;
				}
				MaterialsToOverride.Add(MaterialInstance);
			}
			else if (UMaterial* BaseMaterial = Material->GetMaterial())
			{
				MaterialsToOverride.Add(BaseMaterial);
			}
		}

		for (UMaterialInterface* Material : MaterialsToOverride)
		{
			bool bMaterialUpdated = false;
			
			if (!OverrideTexture)
			{
				// Unregister for all materials. This will not affect the materials that weren't overridden by this instance
				Private::FGlobalTextureOverrideState::RemoveMaterialOverride(this, Material, SourceTexture, bMaterialUpdated);
			}
			else
			{
				// Override and register to track modified materials.
				Private::FGlobalTextureOverrideState::RegisterMaterialOverride(this, Material, SourceTexture, OverrideTexture, FeatureLevel, bMaterialUpdated);
			}

			if (bMaterialUpdated)
			{
				MaterialUpdateContext.AddMaterialInterface(Material);
			}
		}
	}

	void FDefaultTextureOverride::ApplyOrRemoveTextureOverride(UMeshComponent* InMeshComponent, UTexture* SourceTexture, UTexture* OverrideTexture) const
	{
		FMaterialUpdateContext MaterialUpdateContext;
		ApplyOrRemoveTextureOverride(InMeshComponent, SourceTexture, OverrideTexture, MaterialUpdateContext);
	}


	bool FDefaultTextureOverride::IsTextureOverridden(UMaterialInterface const* InMaterial, UTexture const* InSourceTexture)
	{
		check(IsInGameThread());

		if (InMaterial == nullptr)
		{
			return false;
		}

		// The one material ApplyOrRemoveTextureOverride registers an override on for this material.
		// That is the first instance up the chain with its own static permutation, else the base material.
		UMaterialInstance const* Instance = Cast<UMaterialInstance>(InMaterial);
		while (Instance != nullptr && !Instance->bHasStaticPermutationResource)
		{
			Instance = Cast<UMaterialInstance>(Instance->Parent);
		}
		UMaterialInterface const* OverriddenMaterial = (Instance != nullptr) ? static_cast<UMaterialInterface const*>(Instance) : InMaterial->GetMaterial();
		return OverriddenMaterial != nullptr && Private::FGlobalTextureOverrideState::IsOverridden(OverriddenMaterial, InSourceTexture);
	}

	FDefaultTextureOverride::~FDefaultTextureOverride()
	{
		check(IsInGameThread());

		Private::FGlobalTextureOverrideState::FreeOverrideOwnership(this);
	}
}

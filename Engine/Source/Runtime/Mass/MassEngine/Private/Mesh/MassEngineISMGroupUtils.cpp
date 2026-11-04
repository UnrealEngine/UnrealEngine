// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mesh/MassEngineISMGroupUtils.h"

#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "InstancedStaticMeshSceneProxyDesc.h"
#include "ISMPartition/ISMComponentDescriptor.h"
#include "Mass/CommandBuffer.h"
#include "Mass/Commands.h"
#include "Mass/EntityFragments.h"
#include "Mass/EntityManager.h"
#include "Mass/EntityView.h"
#include "Mass/TestableEnsures.h"
#include "MassEngineTypes.h"
#include "MassSignalSubsystem.h"
#include "Materials/MaterialInstance.h"
#include "Materials/MaterialInterface.h"
#include "Mesh/MassEngineMeshUtils.h"
#include "Mesh/MassISMRenderStateHelper.h"
#include "Mesh/MassRenderStateHelper.h"
#include "VT/RuntimeVirtualTexture.h"

namespace UE::MassEngine::Mesh
{
	namespace Private
	{
		static bool HasAnyOverrideMaterial(const TArray<TWeakObjectPtr<UMaterialInterface>>& OverrideMaterials)
		{
			return OverrideMaterials.ContainsByPredicate([](const TWeakObjectPtr<UMaterialInterface>& Material) { return Material.IsValid(); });
		}

		static void ApplyISMGroupTransform(FMassEntityManager& EntityManager, const FMassEntityHandle GroupEntity, const FTransform& GroupTransform)
		{
			FTransformFragment* TransformFragment = EntityManager.GetFragmentDataPtr<FTransformFragment>(GroupEntity);
			if (TransformFragment == nullptr || EntityManager.GetFragmentDataPtr<FMassRenderISMFragment>(GroupEntity) == nullptr)
			{
				return;
			}
			TransformFragment->SetTransform(GroupTransform);

			// The bounds and the proxy follow through FMassISMRenderStateHelper::RefreshFromFragments, in the dirty pass this signal lands in.
			if (UMassSignalSubsystem* SignalSubsystem = UWorld::GetSubsystem<UMassSignalSubsystem>(EntityManager.GetWorld()))
			{
				SignalSubsystem->SignalEntity(UE::Mass::Signals::TransformChanged, GroupEntity);
			}
		}

		static void BuildISMGroupEntity(FMassEntityManager& EntityManager, const FMassEntityHandle GroupEntity, FMassISMGroupCreationParams& Params)
		{
			if (!EntityManager.IsEntityValid(GroupEntity) || !EntityManager.IsEntityReserved(GroupEntity))
			{
				// Released or destroyed ahead of this deferred build.
				return;
			}

			const UStaticMesh* StaticMesh = Params.StaticMesh.Get();
			if (StaticMesh == nullptr)
			{
				// The mesh died between the request and this deferred build, so the unbuilt reservation is released.
				EntityManager.ReleaseReservedEntity(GroupEntity);
				return;
			}

			// Same opt-out predicate as the batching processor, which sends such meshes back to per-entity rendering.
			// A pre-populated group has no such fallback, so it draws anyway and the warning tells the content owner why the material is wrong.
			const FMassStaticMeshFragment StaticMeshFragment(StaticMesh);
			FMassOverrideMaterialsFragment OverrideMaterialsFragment;
			OverrideMaterialsFragment.OverrideMaterials = MoveTemp(Params.OverrideMaterials);
			OverrideMaterialsFragment.OverlayMaterial = Params.OverlayMaterial;
			const bool bWithMaterialOverrides = HasAnyOverrideMaterial(OverrideMaterialsFragment.OverrideMaterials) || OverrideMaterialsFragment.OverlayMaterial.IsValid();
			const UMaterialInterface* UnsupportedMaterial = nullptr;
			if (!DoMeshMaterialsSupportISMRendering(StaticMeshFragment, bWithMaterialOverrides ? &OverrideMaterialsFragment : nullptr, &UnsupportedMaterial))
			{
				UE_LOGF(LogMassEngine, Warning,
					"Material '%ls' on mesh '%ls' is missing the InstancedStaticMeshes usage flag: the ISM group draws the default material in game sessions."
					" Enable Used with Instanced Static Meshes on the material and resave it.",
					*GetPathNameSafe(UnsupportedMaterial), *StaticMesh->GetPathName());
			}
			const UMaterialInterface* OverlayMaterial = Params.OverlayMaterial.Get();
			if (OverlayMaterial && !DoesMaterialSupportISMRendering(*OverlayMaterial))
			{
				UE_LOGF(LogMassEngine, Warning,
					"Overlay material '%ls' on mesh '%ls' is missing the InstancedStaticMeshes usage flag: the ISM group draws the default material over its instances in game sessions."
					" Enable Used with Instanced Static Meshes on the material and resave it.",
					*OverlayMaterial->GetPathName(), *StaticMesh->GetPathName());
			}

			// Chunks group entities by shared fragment instance, so the values go through the manager's value-keyed registry and equal settings share a chunk.
			FMassArchetypeSharedFragmentValues SharedFragmentValues;
			SharedFragmentValues.Add(EntityManager.GetOrCreateConstSharedFragment(Params.VisualizationFlags));
			if (bWithMaterialOverrides)
			{
				SharedFragmentValues.Add(EntityManager.GetOrCreateConstSharedFragment(OverrideMaterialsFragment));
			}
#if WITH_EDITOR
			const bool bWithEditorMesh = Params.EditorVisualization.IsSet();
			if (bWithEditorMesh)
			{
				SharedFragmentValues.Add(EntityManager.GetOrCreateConstSharedFragment(Params.EditorVisualization.GetValue()));
			}
#else
			constexpr bool bWithEditorMesh = false;
#endif // WITH_EDITOR
			SharedFragmentValues.Sort();

			// BuildEntity notifies the creation observers on its own, before the fragments below are filled.
			// Holding the creation context defers that notification to the context's release, after the group is complete.
			// A command flush holds one only when mass.commands.LockObserversDuringFlushing is on, so the deferred build needs its own as much as the synchronous one.
			const TSharedRef<FMassEntityManager::FEntityCreationContext> CreationContext = EntityManager.GetOrMakeCreationContext();
			EntityManager.BuildEntity(GroupEntity, CreateISMGroupArchetype(EntityManager, bWithMaterialOverrides, bWithEditorMesh), SharedFragmentValues);
			const FMassEntityView GroupView(EntityManager, GroupEntity);

			FTransformFragment& TransformFragment = GroupView.GetFragmentData<FTransformFragment>();
			TransformFragment.SetTransform(Params.GroupTransform);

			FMassRenderISMFragment& RenderISMFragment = GroupView.GetFragmentData<FMassRenderISMFragment>();
			RenderISMFragment.NumLiveInstances = Params.InstanceData.Num();
			RenderISMFragment.PerInstanceSMData = MoveTemp(Params.InstanceData);
			RenderISMFragment.PerInstanceSMCustomData = MoveTemp(Params.PerInstanceCustomData);
			RenderISMFragment.AdditionalRandomSeeds = MoveTemp(Params.AdditionalRandomSeeds);
			RenderISMFragment.InstancingRandomSeed = Params.InstancingRandomSeed;
			RenderISMFragment.PerInstanceRandomIDs = MoveTemp(Params.PerInstanceRandomIDs);

			checkf(RenderISMFragment.InstancedStaticMeshSceneProxyDesc, TEXT("Expecting a valid proxy desc"));
			InitializeInstanceStaticMeshSceneProxyDescFromFragment(StaticMeshFragment, GroupView.GetConstSharedFragmentData<FMassVisualizationMeshFragment>(), TransformFragment
				, *RenderISMFragment.InstancedStaticMeshSceneProxyDesc);
			FInstancedStaticMeshSceneProxyDesc& SceneProxyDesc = *RenderISMFragment.InstancedStaticMeshSceneProxyDesc;
			SceneProxyDesc.bReverseCulling = Params.bReverseCulling;
			SceneProxyDesc.InstanceMinDrawDistance = Params.InstanceMinDrawDistance;
			SceneProxyDesc.InstanceStartCullDistance = Params.InstanceStartCullDistance;
			SceneProxyDesc.InstanceEndCullDistance = Params.InstanceEndCullDistance;
			SceneProxyDesc.InstanceLODDistanceScale = Params.InstanceLODDistanceScale;
			SceneProxyDesc.bUseGpuLodSelection = Params.bUseGpuLodSelection;
#if WITH_EDITOR
			if (bWithEditorMesh)
			{
				InitializePrimitiveSceneProxyDescFromEditorFragment(Params.EditorVisualization.GetValue(), SceneProxyDesc);
			}
#endif // WITH_EDITOR

			FMassRenderPrimitiveFragment& RenderPrimitiveFragment = GroupView.GetFragmentData<FMassRenderPrimitiveFragment>();
			RenderPrimitiveFragment.bIsVisible = true;
			RenderPrimitiveFragment.DetailMode = Params.DetailMode;
			RenderPrimitiveFragment.RuntimeVirtualTextures.Reserve(Params.RuntimeVirtualTextures.Num());
			for (const TWeakObjectPtr<URuntimeVirtualTexture>& RuntimeVirtualTexture : Params.RuntimeVirtualTextures)
			{
				if (URuntimeVirtualTexture* LiveRuntimeVirtualTexture = RuntimeVirtualTexture.Get())
				{
					RenderPrimitiveFragment.RuntimeVirtualTextures.Add(LiveRuntimeVirtualTexture);
				}
			}
			if (Params.LocalBounds.IsSet())
			{
				RenderPrimitiveFragment.LocalBounds = Params.LocalBounds.GetValue();
				RenderPrimitiveFragment.WorldBounds = RenderPrimitiveFragment.LocalBounds.TransformBy(TransformFragment.GetTransform());
				RenderISMFragment.bBoundsAuthored = true;
			}
			else
			{
				// The create pass rebuilds these right before the proxy build.
				// Computed here as well so the group reports its bounds from the moment it exists, and so a move before the first proxy build has local bounds to transform.
				CalculateInstancedStaticMeshBounds(TransformFragment, RenderISMFragment, RenderPrimitiveFragment.LocalBounds, RenderPrimitiveFragment.WorldBounds);
			}

			FMassPrimitiveRenderStateFragment& RenderStateFragment = GroupView.GetFragmentData<FMassPrimitiveRenderStateFragment>();
			RenderStateFragment.CreateRenderStateHelper<FMassISMRenderStateHelper>(GroupEntity, &EntityManager, RenderPrimitiveFragment
				, GroupView.GetConstSharedFragmentDataPtr<FMassOverrideMaterialsFragment>(), RenderISMFragment);
		}
	}

	void FMassISMGroupCreationParams::SetInstanceTransforms(const TConstArrayView<FTransform> InstanceTransforms)
	{
		InstanceData.Empty(InstanceTransforms.Num());
		for (const FTransform& InstanceTransform : InstanceTransforms)
		{
			InstanceData.Emplace(InstanceTransform.ToMatrixWithScale());
		}
	}

	void FMassISMGroupCreationParams::InitializeFromDescriptor(const FISMComponentDescriptorBase& Descriptor)
	{
		FMassVisualizationMeshFragment& Flags = VisualizationFlags;
		Flags.Mobility = Descriptor.Mobility;
		Flags.VirtualTextureRenderPassType = Descriptor.VirtualTextureRenderPassType;
		Flags.LightmapType = Descriptor.LightmapType;
		Flags.LightingChannels = Descriptor.LightingChannels;
		Flags.RayTracingGroupId = Descriptor.RayTracingGroupId;
		Flags.RayTracingGroupCullingPriority = Descriptor.RayTracingGroupCullingPriority;
		Flags.CustomDepthStencilWriteMask = Descriptor.CustomDepthStencilWriteMask;
		Flags.VirtualTextureCullMips = Descriptor.VirtualTextureCullMips;
		Flags.TranslucencySortPriority = Descriptor.TranslucencySortPriority;
		Flags.StaticLightMapResolution = Descriptor.bOverrideLightMapRes ? Descriptor.OverriddenLightMapRes : 0;
		Flags.CustomDepthStencilValue = Descriptor.CustomDepthStencilValue;
		Flags.CastShadow = Descriptor.bCastShadow;
		Flags.EmissiveLightSource = Descriptor.bEmissiveLightSource;
		Flags.AffectDynamicIndirectLighting = Descriptor.bAffectDynamicIndirectLighting;
		Flags.AffectIndirectLightingWhileHidden = Descriptor.bAffectDynamicIndirectLightingWhileHidden;
		Flags.AffectDistanceFieldLighting = Descriptor.bAffectDistanceFieldLighting;
		Flags.CastDynamicShadow = Descriptor.bCastDynamicShadow;
		Flags.CastStaticShadow = Descriptor.bCastStaticShadow;
		Flags.CastVolumetricTranslucentShadow = Descriptor.bCastVolumetricTranslucentShadow;
		Flags.CastContactShadow = Descriptor.bCastContactShadow;
		Flags.SelfShadowOnly = Descriptor.bSelfShadowOnly;
		Flags.CastFarShadow = Descriptor.bCastFarShadow;
		Flags.CastInsetShadow = Descriptor.bCastInsetShadow;
		Flags.CastCinematicShadow = Descriptor.bCastCinematicShadow;
		Flags.CastHiddenShadow = Descriptor.bCastHiddenShadow;
		Flags.CastShadowAsTwoSided = Descriptor.bCastShadowAsTwoSided;
		Flags.ReceivesDecals = Descriptor.bReceivesDecals;
		Flags.UseAsOccluder = Descriptor.bUseAsOccluder;
		Flags.RenderCustomDepth = Descriptor.bRenderCustomDepth;
		Flags.HiddenInGame = Descriptor.bHiddenInGame;
		Flags.RenderInMainPass = Descriptor.bRenderInMainPass;
		Flags.RenderInDepthPass = Descriptor.bRenderInDepthPass;
		Flags.VisibleInRayTracing = Descriptor.bVisibleInRayTracing;
		Flags.VisibleInReflections = Descriptor.bVisibleInReflections;
		Flags.EvaluateWorldPositionOffset = Descriptor.bEvaluateWorldPositionOffset;
		Flags.WorldPositionOffsetDisableDistance = Descriptor.WorldPositionOffsetDisableDistance;
		Flags.NanitePixelProgrammableDistance = static_cast<float>(Descriptor.NanitePixelProgrammableDistance);
		Flags.ShadowCacheInvalidationBehavior = Descriptor.ShadowCacheInvalidationBehavior;

		bReverseCulling = Descriptor.bReverseCulling;
		InstanceMinDrawDistance = Descriptor.InstanceMinDrawDistance;
		InstanceStartCullDistance = Descriptor.InstanceStartCullDistance;
		InstanceEndCullDistance = Descriptor.InstanceEndCullDistance;
		InstanceLODDistanceScale = Descriptor.InstanceLODDistanceScale;
		bUseGpuLodSelection = Descriptor.bUseGpuLodSelection;
		DetailMode = Descriptor.DetailMode;
	}

	void FMassISMGroupCreationParams::InitializeFromDescriptorWithAssets(const FISMComponentDescriptor& Descriptor)
	{
		InitializeFromDescriptor(Descriptor);

		// Mirrors FISMComponentDescriptor::InitComponent, except the duplication of other non-asset materials, which needs an owning component.
		auto ResolveRedundantInstance = [](UMaterialInterface* Material) -> UMaterialInterface*
		{
			const UMaterialInstance* Instance = Material && !Material->IsAsset() ? Cast<UMaterialInstance>(Material) : nullptr;
			return Instance && Instance->IsRedundant() ? Instance->Parent.Get() : Material;
		};

		StaticMesh = Descriptor.StaticMesh;
		OverrideMaterials.Reset(Descriptor.OverrideMaterials.Num());
		for (UMaterialInterface* OverrideMaterial : Descriptor.OverrideMaterials)
		{
			OverrideMaterials.Add(ResolveRedundantInstance(OverrideMaterial));
		}
		OverlayMaterial = ResolveRedundantInstance(Descriptor.OverlayMaterial);
		RuntimeVirtualTextures.Reset(Descriptor.RuntimeVirtualTextures.Num());
		RuntimeVirtualTextures.Append(Descriptor.RuntimeVirtualTextures);
	}

	FMassEntityHandle CreateISMGroupEntity(FMassEntityManager& EntityManager, FMassISMGroupCreationParams&& Params)
	{
		check(IsInGameThread());

		const int32 InstanceCount = Params.InstanceData.Num();
		if (!ensureMsgf(Params.StaticMesh.IsValid(), TEXT("An ISM group needs a static mesh"))
			|| !ensureMsgf(InstanceCount > 0, TEXT("An ISM group needs at least one instance; the create pass destroys an empty group"))
			|| !ensureMsgf(Params.InstanceData.GetMaxIndex() == InstanceCount, TEXT("An ISM group's slots must have no hole, since GPU instance ordinals follow the slot order")))
		{
			return FMassEntityHandle();
		}

		if (!ensureMsgf(Params.PerInstanceCustomData.Num() % InstanceCount == 0
			, TEXT("%d custom data floats do not divide among %d instances; the group renders without custom data"), Params.PerInstanceCustomData.Num(), InstanceCount))
		{
			Params.PerInstanceCustomData.Reset();
		}

		const int32 NumRandomIDs = Params.PerInstanceRandomIDs.Num();
		if (NumRandomIDs != 0
			&& !testableEnsureMsgf(NumRandomIDs == InstanceCount, "%d random IDs for %d instances, so the seeds generate them instead", NumRandomIDs, InstanceCount))
		{
			Params.PerInstanceRandomIDs.Reset();
		}

		const FMassEntityHandle GroupEntity = EntityManager.ReserveEntity();
		if (EntityManager.CanMutateSynchronously())
		{
			Private::BuildISMGroupEntity(EntityManager, GroupEntity, Params);
		}
		else
		{
			EntityManager.Defer().PushCommand<FMassDeferredCommand<EMassCommandOperationType::Create>>(
				[GroupEntity, Params = MoveTemp(Params)](FMassEntityManager& InEntityManager) mutable
				{
					Private::BuildISMGroupEntity(InEntityManager, GroupEntity, Params);
				});
		}
		return GroupEntity;
	}

	bool SetISMGroupTransform(FMassEntityManager& EntityManager, const FMassEntityHandle GroupEntity, const FTransform& GroupTransform)
	{
		check(IsInGameThread());

		if (!EntityManager.IsEntityValid(GroupEntity))
		{
			return false;
		}

		// A group still waiting on its deferred build has no fragment to write yet.
		// The Set group of the flush runs after the Create group, so the move lands on the built group.
		// A synchronous write while processing would also race the worker processors reading this archetype, so it takes the same route.
		if (!EntityManager.IsEntityBuilt(GroupEntity) || EntityManager.RequiresDeferredCommands())
		{
			EntityManager.Defer().PushCommand<FMassDeferredCommand<EMassCommandOperationType::Set>>(
				[GroupEntity, GroupTransform](FMassEntityManager& InEntityManager)
				{
					if (InEntityManager.IsEntityValid(GroupEntity) && InEntityManager.IsEntityBuilt(GroupEntity))
					{
						Private::ApplyISMGroupTransform(InEntityManager, GroupEntity, GroupTransform);
					}
				});
			return true;
		}

		if (EntityManager.GetFragmentDataPtr<FMassRenderISMFragment>(GroupEntity) == nullptr)
		{
			return false;
		}
		Private::ApplyISMGroupTransform(EntityManager, GroupEntity, GroupTransform);
		return true;
	}

	void DestroyISMGroupEntity(FMassEntityManager& EntityManager, const FMassEntityHandle GroupEntity)
	{
		check(IsInGameThread());

		if (!EntityManager.IsEntityValid(GroupEntity))
		{
			return;
		}
		// A reserved handle is released only by its deferred build, so its destroy queues behind that build.
		if (EntityManager.CanMutateSynchronously() && EntityManager.IsEntityBuilt(GroupEntity))
		{
			EntityManager.DestroyEntity(GroupEntity);
		}
		else
		{
			EntityManager.Defer().DestroyEntity(GroupEntity);
		}
	}
}

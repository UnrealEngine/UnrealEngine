// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Components/PCGProceduralISKMComponent.h"

#include "PCGComponent.h"
#include "PCGModule.h"
#include "PCGManagedResource.h"
#include "PCGManagedResourceContainer.h"
#include "PCGSubsystem.h"
#include "Helpers/PCGHelpers.h"

#include "InstanceDataSceneProxy.h"
#include "InstancedSkinnedMeshSceneProxyDesc.h"
#include "PSOPrecacheComponent.h"
#include "SceneInterface.h"
#include "StateStream/StateStreamPrimitiveUtils.h"
#include "SkinnedMeshSceneProxyDesc.h"
#include "Algo/Compare.h"
#include "Animation/TransformProviderData.h"
#include "Components/ActorComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkinnedAsset.h"
#include "Engine/TextureStreamingTypes.h"
#include "Rendering/SkeletalMeshRenderData.h"

#if WITH_EDITOR
#include "UObject/UObjectGlobals.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(PCGProceduralISKMComponent)

namespace PCGProceduralISKMComponentPrivate
{
	FSkeletalMeshObject* CreateMeshObject(void* UserData, USkinnedMeshComponent* InMeshComponent, FSkeletalMeshRenderData* InRenderData, ERHIFeatureLevel::Type InFeatureLevel)
	{
		UPCGProceduralISKMComponent* Component = Cast<UPCGProceduralISKMComponent>(InMeshComponent);
		if (!ensure(Component) || !InRenderData)
		{
			return nullptr;
		}

		FInstancedSkinnedMeshSceneProxyDesc Desc;
		Component->GetSceneProxyDesc(Desc);

		return FInstancedSkinnedMeshSceneProxyDesc::CreateMeshObject(Desc, InRenderData, InFeatureLevel);
	}
}

UPCGProceduralISKMComponent::UPCGProceduralISKMComponent(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	MeshObjectFactory = &PCGProceduralISKMComponentPrivate::CreateMeshObject;

	// Unsupported: all of these need instance transforms on the CPU.
	bAffectDynamicIndirectLighting = false;
	bAffectDistanceFieldLighting = false;

	BodyInstance.bSimulatePhysics = false;
	SetGenerateOverlapEvents(false);

	bNavigationRelevant = false;
	bCanEverAffectNavigation = false;

	bEnableAutoLODGeneration = false;

	bIsEditorOnly = true;

	PrimaryComponentTick.bCanEverTick = false;
	PrimaryComponentTick.bStartWithTickEnabled = false;
}

void UPCGProceduralISKMComponent::InitFromDescriptor(const FPCGSoftSkinnedMeshComponentDescriptor& InDescriptor)
{
	SetSkinnedAsset(InDescriptor.SkinnedAsset.Get());
	NotifyIfSkinnedAssetChanged();

	SetTransformProvider(InDescriptor.TransformProvider.Get());

	OverrideMaterials.Empty(InDescriptor.OverrideMaterials.Num());
	for (const TSoftObjectPtr<UMaterialInterface>& OverrideMaterial : InDescriptor.OverrideMaterials)
	{
		OverrideMaterials.Add(OverrideMaterial.Get());
	}

	SetNumInstances(InDescriptor.NumInstancesGPUOnly);
	SetNumCustomDataFloats(InDescriptor.NumCustomDataFloatsGPUOnly);
	SetBounds(InDescriptor.PrimitiveBoundsOverride);
	SetMinDrawDistance(InDescriptor.InstanceMinDrawDistance);
	SetCullDistances(InDescriptor.InstanceStartCullDistance, InDescriptor.InstanceEndCullDistance);

	ComponentTags = InDescriptor.ComponentTags;

	for (const FString& AdditionalComponentTag : PCGHelpers::GetStringArrayFromCommaSeparatedList(InDescriptor.AdditionalCommaSeparatedTags))
	{
		ComponentTags.AddUnique(FName(AdditionalComponentTag));
	}

	Mobility = InDescriptor.Mobility;
	CastShadow = InDescriptor.bCastShadow;
	bCastDynamicShadow = InDescriptor.bCastDynamicShadow;
	bCastStaticShadow = InDescriptor.bCastStaticShadow;
	bCastVolumetricTranslucentShadow = InDescriptor.bCastVolumetricTranslucentShadow;
	bCastContactShadow = InDescriptor.bCastContactShadow;
	bSelfShadowOnly = InDescriptor.bSelfShadowOnly;
	bCastFarShadow = InDescriptor.bCastFarShadow;
	bCastInsetShadow = InDescriptor.bCastInsetShadow;
	bCastCinematicShadow = InDescriptor.bCastCinematicShadow;
	bCastHiddenShadow = InDescriptor.bCastHiddenShadow;
	bCastShadowAsTwoSided = InDescriptor.bCastShadowAsTwoSided;
	bVisibleInRayTracing = InDescriptor.bVisibleInRayTracing;
	bVisibleInReflections = InDescriptor.bVisibleInReflections;
	SetVisibleFlag(InDescriptor.bVisible);
	bRenderStatic = InDescriptor.bRenderStatic;
	bEvaluateWorldPositionOffset = InDescriptor.bEvaluateWorldPositionOffset;
	WorldPositionOffsetDisableDistance = InDescriptor.WorldPositionOffsetDisableDistance;
	NanitePixelProgrammableDistance = InDescriptor.NanitePixelProgrammableDistance;
	DetailMode = InDescriptor.DetailMode;
}

void UPCGProceduralISKMComponent::SetNumInstances(int32 InNumInstances)
{
	if (NumInstances != InNumInstances)
	{
		NumInstances = InNumInstances;
#if WITH_EDITOR
		TGuardValue<bool> SelfDirtyScope(bIsSelfDirtying, true);
#endif
		MarkRenderStateDirty();
	}
}

void UPCGProceduralISKMComponent::SetNumCustomDataFloats(int32 InNumCustomDataFloats)
{
	const int32 ClampedNumCustomDataFloats = FMath::Max(InNumCustomDataFloats, 0);

	if (NumCustomDataFloats != ClampedNumCustomDataFloats)
	{
		NumCustomDataFloats = ClampedNumCustomDataFloats;
#if WITH_EDITOR
		TGuardValue<bool> SelfDirtyScope(bIsSelfDirtying, true);
#endif
		MarkRenderStateDirty();
	}
}

void UPCGProceduralISKMComponent::SetBounds(const FBox& InWorldBounds)
{
	if (WorldBounds != InWorldBounds)
	{
		WorldBounds = InWorldBounds;
#if WITH_EDITOR
		TGuardValue<bool> SelfDirtyScope(bIsSelfDirtying, true);
#endif
		MarkRenderStateDirty();
	}
}

void UPCGProceduralISKMComponent::SetCullDistances(int32 InStartCullDistance, int32 InEndCullDistance)
{
	if (InstanceStartCullDistance != InStartCullDistance || InstanceEndCullDistance != InEndCullDistance)
	{
		InstanceStartCullDistance = InStartCullDistance;
		InstanceEndCullDistance = InEndCullDistance;

		if (GetScene() && SceneProxy)
		{
			GetSceneData().GetStateStreamHandle().SetComponentData(UE::StateStream::Primitive::FInstanceCullDistanceComponent{ .StartCullDistance = static_cast<float>(InStartCullDistance), .EndCullDistance = static_cast<float>(InEndCullDistance) });
		}
	}
}

void UPCGProceduralISKMComponent::SetMinDrawDistance(int32 InMinDrawDistance)
{
	if (InstanceMinDrawDistance != InMinDrawDistance)
	{
		InstanceMinDrawDistance = InMinDrawDistance;

		if (GetScene() && SceneProxy)
		{
			GetSceneData().GetStateStreamHandle().SetComponentData(UE::StateStream::Primitive::FDrawDistanceComponent{ .MinDrawDistance = static_cast<float>(InMinDrawDistance) });
		}
	}
}

void UPCGProceduralISKMComponent::SetSpatialHashes(TArray<FInstanceSceneDataBuffers::FCompressedSpatialHashItem>&& InSpatialHashes)
{
	// A simple ordered compare, as this is set infrequently and hash order affects cell merging in the renderer.
	if (SpatialHashes != InSpatialHashes)
	{
		SpatialHashes = MoveTemp(InSpatialHashes);
#if WITH_EDITOR
		TGuardValue<bool> SelfDirtyScope(bIsSelfDirtying, true);
#endif
		MarkRenderStateDirty();
	}
}

void UPCGProceduralISKMComponent::SetTransformProvider(UTransformProviderData* InTransformProvider)
{
	if (TransformProvider != InTransformProvider)
	{
		TransformProvider = InTransformProvider;
#if WITH_EDITOR
		TGuardValue<bool> SelfDirtyScope(bIsSelfDirtying, true);
#endif
		MarkRenderStateDirty();
	}
}

void UPCGProceduralISKMComponent::GetSceneProxyDesc(FInstancedSkinnedMeshSceneProxyDesc& OutSceneProxyDesc) const
{
	FInstanceSceneDataBuffers InstanceSceneDataBuffers(/*InbInstanceDataIsGPUOnly=*/true);
	{
		FInstanceSceneDataBuffers::FAccessTag AccessTag(PointerHash(this));
		FInstanceSceneDataBuffers::FWriteView ProxyData = InstanceSceneDataBuffers.BeginWriteAccess(AccessTag);

		InstanceSceneDataBuffers.SetPrimitiveLocalToWorld(GetRenderMatrix(), AccessTag);

		ProxyData.NumInstancesGPUOnly = NumInstances;
		ProxyData.NumCustomDataFloats = NumCustomDataFloats;
		ProxyData.InstanceLocalBounds.SetNum(1);
		ProxyData.InstanceLocalBounds[0] = GetSkinnedAsset() ? GetSkinnedAsset()->GetBounds() : FBoxSphereBounds(ForceInit);

		ProxyData.Flags.bHasPerInstanceCustomData = ProxyData.NumCustomDataFloats > 0;

		// Without a transform provider there is no animation data to index, so omit the skinning payload and render in reference pose.
		ProxyData.Flags.bHasPerInstanceSkinningData = TransformProvider != nullptr;

		if (!SpatialHashes.IsEmpty())
		{
			InstanceSceneDataBuffers.SetImmutable(FInstanceSceneDataImmutable(SpatialHashes), AccessTag);
		}

		InstanceSceneDataBuffers.EndWriteAccess(AccessTag);
		InstanceSceneDataBuffers.ValidateData();
	}

	OutSceneProxyDesc.InitializeFromSkinnedMeshComponent(this);
	OutSceneProxyDesc.InstanceDataSceneProxy = MakeShared<FInstanceDataSceneProxy, ESPMode::ThreadSafe>(MoveTemp(InstanceSceneDataBuffers));
	OutSceneProxyDesc.TransformProvider = TransformProvider;
	OutSceneProxyDesc.InstanceMinDrawDistance = InstanceMinDrawDistance;
	OutSceneProxyDesc.InstanceStartCullDistance = InstanceStartCullDistance;
	OutSceneProxyDesc.InstanceEndCullDistance = InstanceEndCullDistance;
	OutSceneProxyDesc.bUseGpuLodSelection = true;
}

FPrimitiveSceneProxy* UPCGProceduralISKMComponent::CreateSceneProxy()
{
	if (NumInstances <= 0)
	{
		return nullptr;
	}

	const USkeletalMesh* LocalSkeletalMesh = Cast<USkeletalMesh>(GetSkinnedAsset());
	if (!LocalSkeletalMesh || !LocalSkeletalMesh->GetResourceForRendering())
	{
		return nullptr;
	}

	ValidateComponentSetup();

	if (CheckPSOPrecachingAndBoostPriority() && GetPSOPrecacheProxyCreationStrategy() == EPSOPrecacheProxyCreationStrategy::DelayUntilPSOPrecached)
	{
		UE_LOGF(LogPCG, Verbose, "Skipping CreateSceneProxy for PCGProceduralISKMComponent %ls (PCGProceduralISKMComponent PSOs are still compiling)", *GetFullName());
		return nullptr;
	}

	FInstancedSkinnedMeshSceneProxyDesc Desc;
	GetSceneProxyDesc(Desc);

	return FInstancedSkinnedMeshSceneProxyDesc::CreateSceneProxy(Desc, /*bHideSkin=*/false, Desc.ShouldNaniteSkin(), /*bIsEnabled=*/true);
}

FMatrix UPCGProceduralISKMComponent::GetRenderMatrix() const
{
	return GetComponentTransform().ToMatrixWithScale();
}

FBoxSphereBounds UPCGProceduralISKMComponent::CalcBounds(const FTransform& BoundTransform) const
{
	return WorldBounds.InverseTransformBy(GetComponentTransform().Inverse() * BoundTransform);
}

#if WITH_EDITOR
FBox UPCGProceduralISKMComponent::GetStreamingBounds() const
{
	return Bounds.GetBox();
}
#endif

bool UPCGProceduralISKMComponent::GetMaterialStreamingData(int32 MaterialIndex, FPrimitiveMaterialInfo& MaterialData) const
{
	Super::GetMaterialStreamingData(MaterialIndex, MaterialData);

	// GPU instance transforms are unavailable for computing tighter per-material bounds.
	MaterialData.PackedRelativeBox = PackedRelativeBox_Identity;
	return MaterialData.IsValid();
}

void UPCGProceduralISKMComponent::GetStreamingRenderAssetInfo(FStreamingTextureLevelContext& LevelContext, TArray<FStreamingRenderAssetPrimitiveInfo>& OutStreamingRenderAssets) const
{
	if (GetNumInstances() > 0 || Bounds.SphereRadius > 0)
	{
		return Super::GetStreamingRenderAssetInfo(LevelContext, OutStreamingRenderAssets);
	}
}

void UPCGProceduralISKMComponent::ValidateComponentSetup()
{
	if (bAffectDynamicIndirectLighting)
	{
		UE_LOGF(LogPCG, Warning, "Affecting indirect lighting is not currently supported by PCGProceduralISKMComponent, disabling.");
		bAffectDynamicIndirectLighting = false;
	}

	if (bAffectDistanceFieldLighting)
	{
		UE_LOGF(LogPCG, Warning, "Affecting distance field lighting is not currently supported by PCGProceduralISKMComponent, disabling.");
		bAffectDistanceFieldLighting = false;
	}
}

#if WITH_EDITOR
void UPCGProceduralISKMComponent::PostEditUndo()
{
	Super::PostEditUndo();

	MarkRenderStateDirty();
}

void UPCGProceduralISKMComponent::OnRegister()
{
	Super::OnRegister();

	USceneComponent::MarkRenderStateDirtyEvent.RemoveAll(this);
	USceneComponent::MarkRenderStateDirtyEvent.AddUObject(this, &UPCGProceduralISKMComponent::OnRenderStateDirty);
	FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);
	FCoreUObjectDelegates::OnObjectPropertyChanged.AddUObject(this, &UPCGProceduralISKMComponent::OnTransformProviderPropertyChanged);
}

void UPCGProceduralISKMComponent::OnUnregister()
{
	FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);
	FTSTicker::RemoveTicker(TransformProviderRefreshHandle);
	TransformProviderRefreshHandle.Reset();

	USceneComponent::MarkRenderStateDirtyEvent.RemoveAll(this);

	Super::OnUnregister();
}

void UPCGProceduralISKMComponent::OnTransformProviderPropertyChanged(UObject* InObject, FPropertyChangedEvent& InEvent)
{
	if (!InObject || !TransformProvider || TransformProviderRefreshHandle.IsValid())
	{
		return;
	}

	if (InObject == TransformProvider.Get() || InObject == TransformProvider->GetRootTransformProvider())
	{
		// Property notifications can precede compilation startup, so evaluate readiness on the next editor tick.
		TransformProviderRefreshHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UPCGProceduralISKMComponent::TickTransformProviderRefresh));
	}
}

bool UPCGProceduralISKMComponent::TickTransformProviderRefresh(float InDeltaTime)
{
	if (!IsRegistered() || !TransformProvider)
	{
		TransformProviderRefreshHandle.Reset();
		return false;
	}

	const UTransformProviderData* RootProvider = TransformProvider->GetRootTransformProvider();
	if (TransformProvider->IsCompiling() || (RootProvider && RootProvider->IsCompiling()))
	{
		return true;
	}

	TransformProviderRefreshHandle.Reset();
	MarkRenderStateDirty();
	return false;
}

void UPCGProceduralISKMComponent::OnRenderStateDirty(UActorComponent& InComponent)
{
	// Currently, there is no explicit persistence of instance data in the GPU scene. When this component is dirtied, the instance data is cleared.

	if (&InComponent != this)
	{
		return;
	}

	// Skip when we triggered this dirty ourselves, otherwise refreshing the graph would loop forever.
	if (bIsSelfDirtying)
	{
		return;
	}

	UPCGSubsystem* Subsystem = GetOwner() ? UPCGSubsystem::GetInstance(GetOwner()->GetWorld()) : nullptr;

	if (!Subsystem)
	{
		return;
	}

	auto PCGComponentManagesThisISKMC = [this](UPCGComponentBase* InPCGComponent) -> bool
	{
		bool bManagesThis = false;

		if (InPCGComponent->AreProceduralInstancesInUse() && InPCGComponent->AreManagedResourcesAccessible())
		{
			InPCGComponent->ForEachManagedResource([this, &bManagesThis](UPCGManagedResource* InResource)
			{
				if (!bManagesThis)
				{
					const UPCGManagedProceduralISKMComponent* ManagedISKMC = Cast<UPCGManagedProceduralISKMComponent>(InResource);
					if (ManagedISKMC && ManagedISKMC->GetComponent() == this)
					{
						bManagesThis = true;
					}
				}
			});
		}

		return bManagesThis;
	};

	Subsystem->RefreshAllComponentsFiltered(
		[this, Subsystem, &PCGComponentManagesThisISKMC](UPCGComponentBase* InPCGComponent) -> bool
		{
			if (PCGComponentManagesThisISKMC(InPCGComponent))
			{
				return true;
			}

			// A local component of the original component might manage this, so check those.
			bool bManagesThis = false;

			InPCGComponent->ForEachLocalComponent([&bManagesThis, &PCGComponentManagesThisISKMC](UPCGComponentBase* InLocalComponent)
			{
				if (!bManagesThis)
				{
					bManagesThis = PCGComponentManagesThisISKMC(InLocalComponent);
				}
			});

			return bManagesThis;
		},
		EPCGChangeType::Structural);
}
#endif // WITH_EDITOR

void UPCGManagedProceduralISKMComponent::PostLoad()
{
	Super::PostLoad();

	// Cache raw ptr
	GetComponent();
}

void UPCGManagedProceduralISKMComponent::SetDescriptor(const FPCGSoftSkinnedMeshComponentDescriptor& InDescriptor)
{
	Descriptor = InDescriptor;
}

void UPCGManagedProceduralISKMComponent::SetDescriptor(FPCGSoftSkinnedMeshComponentDescriptor&& InDescriptor)
{
	Descriptor = MoveTemp(InDescriptor);
}

bool UPCGManagedProceduralISKMComponent::ReleaseIfUnused(TSet<TSoftObjectPtr<AActor>>& OutActorsToDelete)
{
	if (Super::ReleaseIfUnused(OutActorsToDelete) || !GetComponent())
	{
		return true;
	}
	else if (GetComponent()->GetNumInstances() == 0)
	{
		GeneratedComponent->DestroyComponent();
		ForgetComponent();
		return true;
	}
	else
	{
		return false;
	}
}

void UPCGManagedProceduralISKMComponent::ResetComponent()
{
	if (UPCGProceduralISKMComponent* ISKMC = GetComponent())
	{
		ISKMC->UpdateBounds();
	}
}

void UPCGManagedProceduralISKMComponent::MarkAsUsed()
{
	const bool bWasMarkedUnused = bIsMarkedUnused;
	Super::MarkAsUsed();

	if (!bWasMarkedUnused)
	{
		return;
	}

	if (UPCGProceduralISKMComponent* ISKMC = GetComponent())
	{
		// Keep track of the current root location so if we reuse this later we are able to update this appropriately
		if (USceneComponent* RootComponent = ISKMC->GetAttachmentRoot())
		{
			bHasRootLocation = true;
			RootLocation = RootComponent->GetComponentLocation();
		}
		else
		{
			bHasRootLocation = false;
			RootLocation = FVector::ZeroVector;
		}

		// Reset the rotation/scale to be identity otherwise if the root component transform has changed, the final transform will be wrong.
		// Since this is technically 'moving' the component, unregister first to avoid a warning about moving a component with static mobility.
		ISKMC->UnregisterComponent();
		ISKMC->SetWorldTransform(FTransform(FQuat::Identity, RootLocation, FVector::OneVector));
		ISKMC->RegisterComponent();
	}
}

void UPCGManagedProceduralISKMComponent::MarkAsReused()
{
	Super::MarkAsReused();

	if (UPCGProceduralISKMComponent* ISKMC = GetComponent())
	{
		FVector TentativeRootLocation = RootLocation;

		if (!bHasRootLocation)
		{
			if (USceneComponent* RootComponent = ISKMC->GetAttachmentRoot())
			{
				TentativeRootLocation = RootComponent->GetComponentLocation();
			}
		}

		ISKMC->UnregisterComponent();
		ISKMC->SetWorldTransform(FTransform(FQuat::Identity, TentativeRootLocation, FVector::OneVector));
		ISKMC->RegisterComponent();
	}
}

void UPCGManagedProceduralISKMComponent::SetRootLocation(const FVector& InRootLocation)
{
	bHasRootLocation = true;
	RootLocation = InRootLocation;
}

UPCGProceduralISKMComponent* UPCGManagedProceduralISKMComponent::GetComponent() const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UPCGManagedProceduralISKMComponent::GetComponent);
	return Cast<UPCGProceduralISKMComponent>(GeneratedComponent.Get());
}

void UPCGManagedProceduralISKMComponent::SetComponent(UPCGProceduralISKMComponent* InComponent)
{
	GeneratedComponent = InComponent;
}

UPCGManagedProceduralISKMComponent* PCGManagedProceduralISKMComponent::GetOrCreateManagedProceduralISKMC(AActor* InTargetActor, IPCGGraphExecutionSource* InExecutionSource, uint64 InSettingsUID, FPCGProceduralISKMCBuilderParameters&& InParams, FPCGContext* OptionalContext)
{
	check(InTargetActor && InExecutionSource);

	UObject* ExecutionSourceObject = CastChecked<UObject>(InExecutionSource);

	FPCGManagedResourceContainerHelper ContainerHelper(InExecutionSource);
	if (!ContainerHelper.IsValid())
	{
		return nullptr;
	}

	const USkinnedAsset* SkinnedAsset = InParams.Descriptor.SkinnedAsset.Get();
	if (!ensure(SkinnedAsset))
	{
		return nullptr;
	}

	TRACE_CPUPROFILER_EVENT_SCOPE(PCGManagedProceduralISKMComponent::GetOrCreateManagedProceduralISKMC);

	FPCGSoftSkinnedMeshComponentDescriptor& Descriptor = InParams.Descriptor;

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(PCGManagedProceduralISKMComponent::GetOrCreateManagedProceduralISKMC::FindMatching);
		UPCGManagedProceduralISKMComponent* MatchingResource = nullptr;
		ContainerHelper.ForEachManagedResource([&MatchingResource, &InParams, &InTargetActor, &Descriptor, InSettingsUID](UPCGManagedResource* InResource)
		{
			// Early out if already found a match
			if (MatchingResource)
			{
				return;
			}

			if (UPCGManagedProceduralISKMComponent* Resource = Cast<UPCGManagedProceduralISKMComponent>(InResource))
			{
				// Contrary to other managed resources, these can't be extended after being used, so only allow each to be used once.
				if (!Resource->CanBeUsed() || !Resource->IsMarkedUnused() || Resource->GetSettingsUID() != InSettingsUID)
				{
					return;
				}

				if (UPCGProceduralISKMComponent* ISKMC = Resource->GetComponent())
				{
					if (IsValid(ISKMC) &&
						ISKMC->GetOwner() == InTargetActor &&
						Resource->GetDescriptor() == Descriptor &&
						Algo::Compare(ISKMC->GetDefaultCustomPrimitiveData().Data, InParams.CustomPrimitiveData, [](const float LHS, const float RHS) { return FMath::IsNearlyEqual(LHS, RHS); }))
					{
						MatchingResource = Resource;
					}
				}
			}
		});

		if (MatchingResource)
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(GetOrCreateManagedProceduralISKMC::MarkAsUsed);
			MatchingResource->MarkAsUsed();

			if (UPCGProceduralISKMComponent* ISKMC = MatchingResource->GetComponent())
			{
				ISKMC->ComponentTags = Descriptor.ComponentTags;
				ISKMC->ComponentTags.AddUnique(PCGHelpers::DefaultPCGTag);
				ISKMC->ComponentTags.AddUnique(ExecutionSourceObject->GetFName());
			}

			return MatchingResource;
		}
	}

	// No matching ISM component found, let's create a new one
	const FString ComponentName = TEXT("PISKM_") + SkinnedAsset->GetName();

	const EObjectFlags ObjectFlags = RF_Transient;
	UPCGProceduralISKMComponent* ISKMC = NewObject<UPCGProceduralISKMComponent>(InTargetActor, UPCGProceduralISKMComponent::StaticClass(), MakeUniqueObjectName(InTargetActor, UPCGProceduralISKMComponent::StaticClass(), FName(ComponentName)), ObjectFlags);
	ISKMC->InitFromDescriptor(Descriptor);
	ISKMC->PrecachePSOs();

	ISKMC->RegisterComponent();
	InTargetActor->AddInstanceComponent(ISKMC);

	if (!ISKMC->AttachToComponent(InTargetActor->GetRootComponent(), FAttachmentTransformRules(EAttachmentRule::KeepRelative, EAttachmentRule::KeepWorld, EAttachmentRule::KeepWorld, false)))
	{
		PCGLog::Component::LogComponentAttachmentFailedWarning(OptionalContext);
	}

	ISKMC->SetCustomPrimitiveDataFloatArray(0, InParams.CustomPrimitiveData);

	// Create managed resource on source component
	UPCGManagedProceduralISKMComponent* Resource = NewObject<UPCGManagedProceduralISKMComponent>(ExecutionSourceObject);
	Resource->SetComponent(ISKMC);
	Resource->SetDescriptor(MoveTemp(Descriptor));
	if (InTargetActor->GetRootComponent())
	{
		Resource->SetRootLocation(InTargetActor->GetRootComponent()->GetComponentLocation());
	}

	Resource->SetSettingsUID(InSettingsUID);
	ContainerHelper.AddManagedResource(Resource);

	ISKMC->ComponentTags.AddUnique(PCGHelpers::DefaultPCGTag);
	ISKMC->ComponentTags.AddUnique(ExecutionSourceObject->GetFName());

	return Resource;
}

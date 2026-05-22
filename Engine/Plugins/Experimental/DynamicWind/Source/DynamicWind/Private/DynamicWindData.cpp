// Copyright Epic Games, Inc. All Rights Reserved.

#include "DynamicWindData.h"
#include "Animation/Skeleton.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "DynamicWindLog.h"
#include "DynamicWindProvider.h"
#include "DynamicWindSkeletalData.h"
#include "DynamicWindSubsystem.h"
#include "Engine/SkeletalMesh.h"
#include "HAL/IConsoleManager.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "SkeletalRenderPublic.h"
#include "SkinningDefinitions.h"
#include "SkinningSceneExtensionProxy.h"

extern int32 GDynamicWindMaxActiveInstances;

bool UDynamicWindData::IsEnabled() const
{
	return true;
}

const FGuid& UDynamicWindData::GetTransformProviderID() const
{
	static FGuid DynamicWindProviderId(DYNAMIC_WIND_TRANSFORM_PROVIDER_GUID);
	return DynamicWindProviderId;
}

bool UDynamicWindData::UsesSkeletonBatching() const
{
	return true;
}

uint32 UDynamicWindData::GetUniqueAnimationCount() const
{
	return DYNAMIC_WIND_DIRECTIONALITY_SLICES;
}

bool UDynamicWindData::HasAnimationBounds() const
{
	return false;
}

bool UDynamicWindData::GetAnimationBounds(uint32 AnimationIndex, FRenderBounds& OutBounds) const
{
	return false;
}

uint32 UDynamicWindData::GetSkinningDataOffset(int32 InstanceIndex, const FTransform& ComponentTransform, const FSkinnedMeshInstanceData& InstanceData) const
{
	FTransform WorldSpaceTransform = FTransform(InstanceData.Transform) * ComponentTransform;
	const FVector EulerRotation = WorldSpaceTransform.GetRotation().Euler();
	int32 DirectionalityIndex = 0;
	{
		const int32 ZRoundDown = FMath::RoundToInt32(float(EulerRotation.Z) / 45.0f) * 45u;
		DirectionalityIndex = ((ZRoundDown + 360u) % 360u) / 45u;
	}

	return DirectionalityIndex * 2u;
}

FTransformProviderRenderProxy* UDynamicWindData::CreateRenderProxy(FInstancedSkinningSceneExtensionProxy* SceneExtensionProxy) const
{
	if (!UDynamicWindSubsystem::IsEnabled() || SceneExtensionProxy == nullptr)
	{
		return nullptr;
	}

	const USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(SceneExtensionProxy->GetSkinnedAsset());
	if (SkeletalMesh == nullptr)
	{
		return nullptr;
	}

	const UDynamicWindSkeletalData* SkeletalData = const_cast<USkeletalMesh*>(SkeletalMesh)->GetAssetUserData<UDynamicWindSkeletalData>();
	if (!SkeletalData)
	{
		return nullptr;
	}

#if WITH_EDITOR
	if (SkeletalData->IsCompiling())
	{
		return nullptr;
	}
#endif

	// Unified bone map is required for non-Nanite primitives because section bone maps
	// remap per-LOD into different index spaces; without unification there's no stable
	// transform-buffer slot. Nanite uses the full skeleton with no per-LOD remap, so the
	// skeleton bone index can be used directly as the slot.
	const FSkeletalMeshObject* MeshObject = SceneExtensionProxy->GetMeshObject();
	const bool bIsNanite = MeshObject && MeshObject->IsNaniteMesh();

	const FSkeletalMeshRenderData* RenderData = SkeletalMesh->GetResourceForRendering();
	const bool bHasUnifiedMap = RenderData && RenderData->HasUnifiedBoneMap();
	if (!bHasUnifiedMap && !bIsNanite)
	{
		UE_LOGF(LogDynamicWind, Warning,
			"DynamicWind: '%ls' is non-Nanite and lacks a unified bone map. "
			"Enable 'Optimized for Instancing' on the Skeletal Mesh asset. Skipping registration.",
			*GetNameSafe(SkeletalMesh));
		return nullptr;
	}

	// Single entry point: the proxy constructor discriminates on the concrete UDynamicWindData
	// variant (bare asset / DataInstance) via Cast<>.
	return new FDynamicWindDataProxy(this, SceneExtensionProxy, SkeletalData);
}

FDynamicWindDataProxy::FDynamicWindDataProxy(const UDynamicWindData* InData, FInstancedSkinningSceneExtensionProxy* InSceneExtensionProxy, const UDynamicWindSkeletalData* InSkeletalData)
	: SceneExtensionProxy(InSceneExtensionProxy)
	, SkeletalData(InSkeletalData)
{
	// Bare UDynamicWindData (the shared asset) carries no DataInstance state and falls
	// through cardinal-only; a DataInstance carries the per-asset slot pool.
	if (const UDynamicWindDataInstance* DataInstance = Cast<const UDynamicWindDataInstance>(InData))
	{
		DataInstanceRenderData = DataInstance->GetRenderDataForProxy();
		MaxActiveInstances     = DataInstance->GetMaxActiveInstances();
	}
}

FDynamicWindDataProxy::~FDynamicWindDataProxy()
{
}

void FDynamicWindDataProxy::CreateRenderThreadResources(FSceneInterface& InScene, FRHICommandListBase& RHICmdList)
{
	TransformProvider = FDynamicWindTransformProvider::FindForScene(&InScene);
	if (TransformProvider)
	{
		TransformProvider->RegisterProxy(SceneExtensionProxy, SkeletalData, DataInstanceRenderData, MaxActiveInstances);
	}
}

void FDynamicWindDataProxy::DestroyRenderThreadResources()
{
	if (TransformProvider)
	{
		TransformProvider->UnregisterProxy(SceneExtensionProxy);
		TransformProvider = nullptr;
	}
}

//
// UDynamicWindDataInstance
//

void UDynamicWindDataInstance::BeginDestroy()
{
	ENQUEUE_RENDER_COMMAND(DynamicWindDataInstanceRelease)(
		[ReleasedRenderData = MoveTemp(RenderData)](FRHICommandList&) mutable
		{
			// Move destruction onto the render thread.
		});

	DestroyFence.BeginFence();

	Super::BeginDestroy();
}

bool UDynamicWindDataInstance::IsReadyForFinishDestroy()
{
	if (!Super::IsReadyForFinishDestroy())
	{
		return false;
	}

	return DestroyFence.IsFenceComplete();
}

UTransformProviderData* UDynamicWindDataInstance::GetRootTransformProvider()
{
	return ParentProvider;
}

void UDynamicWindDataInstance::InitFromAsset(UDynamicWindData* InParent, USkinnedAsset* InAsset, USkeleton* InSkeleton)
{
	ParentProvider = InParent;
	SkinnedAsset   = InAsset;
	Skeleton       = InSkeleton;
	RenderData     = MakeUnique<FDynamicWindRenderData>();
	RenderData->AssetUniqueId = InAsset->GetUniqueID();
	RenderData->NumBones      = uint32(InSkeleton->GetReferenceSkeleton().GetNum());
}

UDynamicWindDataInstance* UDynamicWindDataInstance::Create(
	UDynamicWindSubsystem* Outer,
	UDynamicWindData*      ParentData,
	USkinnedAsset*         InSkinnedAsset)
{
	if (!IsValid(Outer) || !IsValid(ParentData) || !IsValid(InSkinnedAsset))
	{
		return nullptr;
	}

	USkeleton* InSkeleton = InSkinnedAsset->GetSkeleton();
	if (!IsValid(InSkeleton))
	{
		return nullptr;
	}

	int32 MaxActiveInstances = 0;
	if (USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(InSkinnedAsset))
	{
		if (const UDynamicWindSkeletalData* SkeletalData = SkeletalMesh->GetAssetUserData<UDynamicWindSkeletalData>())
		{
			MaxActiveInstances = SkeletalData->MaxActiveInstances;
		}
	}

	if (MaxActiveInstances <= 0)
	{
		MaxActiveInstances = GDynamicWindMaxActiveInstances;
		UE_LOGF(LogDynamicWind, Verbose,
			"DynamicWind: DataInstance for '%ls' using global default MaxActiveInstances=%d "
			"(per-mesh UDynamicWindSkeletalData::MaxActiveInstances unset).",
			*GetNameSafe(InSkinnedAsset), MaxActiveInstances);
	}

	MaxActiveInstances = FMath::Clamp(MaxActiveInstances, 1, DYNAMIC_WIND_MAX_ACTIVE_INSTANCES_LIMIT);

	UDynamicWindDataInstance* DataInstance = NewObject<UDynamicWindDataInstance>(Outer);
	DataInstance->InitFromAsset(ParentData, InSkinnedAsset, InSkeleton);
	DataInstance->MaxActiveInstances = uint32(MaxActiveInstances);
	return DataInstance;
}

const FGuid& UDynamicWindDataInstance::GetTransformProviderID() const
{
	static FGuid DynamicWindProviderId(DYNAMIC_WIND_TRANSFORM_PROVIDER_GUID);
	return DynamicWindProviderId;
}

uint32 UDynamicWindDataInstance::GetUniqueAnimationCount() const
{
	return DYNAMIC_WIND_DIRECTIONALITY_SLICES + MaxActiveInstances;
}

uint32 UDynamicWindDataInstance::GetSkinningDataOffset(int32 InstanceIndex,
	const FTransform& ComponentTransform, const FSkinnedMeshInstanceData& InstanceData) const
{
	if ((int32)InstanceData.AnimationIndex >= (int32)DYNAMIC_WIND_DIRECTIONALITY_SLICES)
	{
		return uint32(InstanceData.AnimationIndex) * 2u;
	}
	return Super::GetSkinningDataOffset(InstanceIndex, ComponentTransform, InstanceData);
}

void UDynamicWindDataInstance::AddComponentId(FPrimitiveComponentId ComponentId)
{
	check(RenderData);
	ENQUEUE_RENDER_COMMAND(DynamicWindAddComponentId)(
		[RenderData = RenderData.Get(), ComponentId](FRHICommandListImmediate&)
		{
			RenderData->ComponentIds.Add(ComponentId);
		});
}

void UDynamicWindDataInstance::RemoveComponentId(FPrimitiveComponentId ComponentId)
{
	check(RenderData);
	ENQUEUE_RENDER_COMMAND(DynamicWindRemoveComponentId)(
		[RenderData = RenderData.Get(), ComponentId](FRHICommandListImmediate&)
		{
			RenderData->ComponentIds.Remove(ComponentId);
		});
}

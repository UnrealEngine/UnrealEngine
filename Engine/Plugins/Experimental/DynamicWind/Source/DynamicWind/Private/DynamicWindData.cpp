// Copyright Epic Games, Inc. All Rights Reserved.

#include "DynamicWindData.h"
#include "Animation/Skeleton.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "DynamicWindLog.h"
#include "DynamicWindProvider.h"
#include "DynamicWindSkeletalData.h"
#include "DynamicWindSubsystem.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Math/MathFwd.h"
#include "RenderTransform.h"
#include "RenderUtils.h"
#include "RenderingThread.h"
#include "RenderGraphResources.h"
#include "ScenePrivate.h"
#include "SceneInterface.h"
#include "SkeletalRenderPublic.h"
#include "SkinningSceneExtensionInterface.h"
#include "SkinningDefinitions.h"
#include "SkinningSceneExtensionInterface.h"
#include "SkinningSceneExtensionProxy.h"

class FSceneInterface;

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
	if (SceneExtensionProxy == nullptr)
	{
		return nullptr;
	}

	if (!UDynamicWindSubsystem::IsEnabled())
	{
		return nullptr;
	}

	const USkinnedAsset* SkinnedAsset = SceneExtensionProxy->GetSkinnedAsset();
	const USkeletalMesh* SkeletalMesh = Cast<USkeletalMesh>(SkinnedAsset);
	if (SkeletalMesh == nullptr)
	{
		return nullptr;
	}

#if WITH_EDITOR
	const UDynamicWindSkeletalData* SkeletalData = const_cast<USkeletalMesh*>(SkeletalMesh)->GetAssetUserData<UDynamicWindSkeletalData>();
	if (SkeletalData && SkeletalData->IsCompiling())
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

	return new FDynamicWindDataProxy(this, SceneExtensionProxy);
}

FDynamicWindDataProxy::FDynamicWindDataProxy(const UDynamicWindData* BankData, FInstancedSkinningSceneExtensionProxy* InSceneExtensionProxy)
	: SceneExtensionProxy(InSceneExtensionProxy)
{
	const USkinnedAsset* SkinnedAsset = SceneExtensionProxy->GetSkinnedAsset();
	check(SkinnedAsset != nullptr);

	const USkeletalMesh* SkeletalMesh = CastChecked<USkeletalMesh>(SkinnedAsset);
	SkeletalData = const_cast<USkeletalMesh*>(SkeletalMesh)->GetAssetUserData<UDynamicWindSkeletalData>();

	// If this proxy is for a DataInstance, capture its render-side data pointer and the
	// DataInstance UniqueID so we can register/unregister with the provider's lookup
	// map at CreateRenderThreadResources / DestroyRenderThreadResources time. The id
	// matches the ProviderUniqueId half of the skinning extension's batch key.
	if (const UDynamicWindDataInstance* DataInstance = Cast<const UDynamicWindDataInstance>(BankData))
	{
		DataInstanceRenderData = DataInstance->GetRenderDataForProxy();
		DataInstanceUniqueId   = DataInstance->GetUniqueID();
	}

	// GW-TODO: Need a validation method on the base data type to check per-proxy if ref pose fallback is needed.
}

FDynamicWindDataProxy::~FDynamicWindDataProxy()
{
}

void FDynamicWindDataProxy::CreateRenderThreadResources(FSceneInterface& InScene, FRHICommandListBase& RHICmdList)
{
	TransformProvider = FDynamicWindTransformProvider::FindForScene(&InScene);
	if (TransformProvider)
	{
		TransformProvider->RegisterProxy(SceneExtensionProxy, SkeletalData);

		if (DataInstanceRenderData && DataInstanceUniqueId != 0)
		{
			TransformProvider->RegisterDataInstanceRenderData(DataInstanceUniqueId, DataInstanceRenderData);
		}
	}
}

void FDynamicWindDataProxy::DestroyRenderThreadResources()
{
	if (TransformProvider)
	{
		if (DataInstanceRenderData && DataInstanceUniqueId != 0)
		{
			TransformProvider->UnregisterDataInstanceRenderData(DataInstanceUniqueId);
		}

		TransformProvider->UnregisterProxy(SceneExtensionProxy);
		TransformProvider = nullptr;
	}
}

//
// UDynamicWindDataInstance
//

UDynamicWindDataInstance* UDynamicWindDataInstance::CreateDynamicWindDataInstance(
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

	UDynamicWindDataInstance* DataInstance = NewObject<UDynamicWindDataInstance>(Outer);
	DataInstance->ParentProvider = ParentData;
	DataInstance->SkinnedAsset   = InSkinnedAsset;
	DataInstance->Skeleton       = InSkeleton;
	DataInstance->RenderData     = MakeUnique<FDynamicWindRenderData>();
	DataInstance->RenderData->AssetUniqueId = InSkinnedAsset->GetUniqueID();
	DataInstance->RenderData->NumBones      = uint32(InSkeleton->GetReferenceSkeleton().GetNum());
	return DataInstance;
}

void UDynamicWindDataInstance::BeginDestroy()
{
	ENQUEUE_RENDER_COMMAND(DynamicWindDataInstanceRelease)(
		[ReleasedRenderData = MoveTemp(RenderData)](FRHICommandList&) mutable
		{
			// Move destruction onto the render thread.
		});

	Super::BeginDestroy();
}

int32 UDynamicWindDataInstance::AllocateTrack(const FTransform3f& InstanceToWorld)
{
	FDynamicWindTrackPackedData Data;
	Data.InstanceToWorld = InstanceToWorld;

	const int32 PoolIndex = TrackPool.AllocateTrack(Data);
	return PoolIndex + static_cast<int32>(DYNAMIC_WIND_DIRECTIONALITY_SLICES);
}

void UDynamicWindDataInstance::UpdateTrack(int32 PublicTrackIndex, const FTransform3f& NewInstanceToWorld)
{
	const int32 PoolIndex = PublicTrackIndex - static_cast<int32>(DYNAMIC_WIND_DIRECTIONALITY_SLICES);
	if (PoolIndex < 0 || !TrackPool.IsActiveIndex(PoolIndex))
	{
		return;
	}

	FDynamicWindTrackPackedData& Data = TrackPool.GetData(PoolIndex);
	Data.InstanceToWorld = NewInstanceToWorld;
	TrackPool.SetDirty(PoolIndex);
}

bool UDynamicWindDataInstance::DeallocateTrack(int32 PublicTrackIndex)
{
	const int32 PoolIndex = PublicTrackIndex - static_cast<int32>(DYNAMIC_WIND_DIRECTIONALITY_SLICES);
	if (PoolIndex < 0)
	{
		return false;
	}

	return TrackPool.DeallocateTrack(PoolIndex);
}

uint32 UDynamicWindDataInstance::GetSkinningDataOffset(int32 InstanceIndex,
	const FTransform& ComponentTransform, const FSkinnedMeshInstanceData& InstanceData) const
{
	if ((int32)InstanceData.AnimationIndex >= (int32)DYNAMIC_WIND_DIRECTIONALITY_SLICES)
	{
		// Tracked instance: read from its dedicated slot.
		return uint32(InstanceData.AnimationIndex) * 2u;
	}

	// Untracked: fall back to the cardinal yaw quantization on the parent class.
	return Super::GetSkinningDataOffset(InstanceIndex, ComponentTransform, InstanceData);
}

void UDynamicWindDataInstance::SubmitChanges()
{
	FScopeLock Lock(&TrackPoolCS);
	check(RenderData);

	const int32 CurrentTrackCount = TrackPool.GetNumTracks();
	const bool bResize    = CurrentTrackCount != LastSubmittedTrackCount;
	const bool bPatchPool = TrackPool.GetNumDirtyTracks() > 0;

	if (!bResize && !bPatchPool)
	{
		return;
	}

	USkeleton*     SkeletonPtr  = Skeleton.Get();
	USkinnedAsset* AssetPtr     = SkinnedAsset.Get();
	UDynamicWindSubsystem* SubsystemOuter = GetTypedOuter<UDynamicWindSubsystem>();
	UWorld* World = SubsystemOuter ? SubsystemOuter->GetWorld() : nullptr;
	FSceneInterface* Scene = World ? World->Scene : nullptr;
	if (!SkeletonPtr || !AssetPtr || !Scene)
	{
		return;
	}

	FSkinningAssetBatchKey BatchKey;
	uint32 NewUniqueAnimationCount = 0;
	if (bResize)
	{
		BatchKey = FSkinningAssetBatchKey::Create(AssetPtr, this);
		NewUniqueAnimationCount = DYNAMIC_WIND_DIRECTIONALITY_SLICES + static_cast<uint32>(CurrentTrackCount);
	}

	FDynamicWindTrackPool::FPatch Patch;
	if (bPatchPool)
	{
		Patch = TrackPool.Finalize();
	}

	ENQUEUE_RENDER_COMMAND(DynamicWindSubmitChanges)(
		[
			RenderData = RenderData.Get(),
			Scene,
			bResize,
			bPatchPool,
			BatchKey,
			NewUniqueAnimationCount,
			Patch = MoveTemp(Patch)
		](FRHICommandListImmediate&) mutable
		{
			if (bResize)
			{
				if (ISkinningSceneExtension* Extension = Scene->GetSkinningSceneExtension())
				{
					Extension->SetUniqueAnimationCount(BatchKey, NewUniqueAnimationCount);
				}
			}

			if (bPatchPool)
			{
				RenderData->TrackPool.Patch<FDynamicWindTrackPackedData>(
					MoveTemp(Patch),
					[RenderData](FDynamicWindTrackPackedData& Out, const FDynamicWindTrackPackedData& In, bool bWasActive, int32 Index)
					{
						Out = In;
						if (!bWasActive)
						{
							RenderData->ActivateTrackRequests.Add(Index);
						}
					},
					[RenderData](FDynamicWindTrackPackedData& Out, int32 Index)
					{
						RenderData->DeactivateTrackRequests.Add(Index);
					});
			}
		});

	LastSubmittedTrackCount = CurrentTrackCount;
}

UTransformProviderData* UDynamicWindDataInstance::GetRootTransformProvider()
{
	return ParentProvider;
}

const FGuid& UDynamicWindDataInstance::GetTransformProviderID() const
{
	if (ParentProvider)
	{
		return ParentProvider->GetTransformProviderID();
	}
	return Super::GetTransformProviderID();
}

uint32 UDynamicWindDataInstance::GetUniqueAnimationCount() const
{
	return DYNAMIC_WIND_DIRECTIONALITY_SLICES + static_cast<uint32>(TrackPool.GetNumTracks());
}

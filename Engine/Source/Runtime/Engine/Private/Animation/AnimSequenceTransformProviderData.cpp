// Copyright Epic Games, Inc. All Rights Reserved.

#include "Animation/AnimSequenceTransformProviderData.h"
#include "Skinning/AnimSequenceTransformProviderCommon.h"
#include "SkinningSceneExtensionProxy.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Animation/SkeletonRemapping.h"
#include "Animation/SkeletonRemappingRegistry.h"
#include "Animation/AnimSequence.h"
#include "AnimSequenceBoundsSweep.h"
#include "Animation/Skeleton.h"
#include "Animation/BlendSpace.h"
#include "SceneInterface.h"
#include "Engine/World.h"
#include "UObject/UObjectThreadContext.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
#include "UObject/UE5MainStreamObjectVersion.h"
#include "UObject/ObjectSaveContext.h"
#include "ObjectCacheContext.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Misc/DataValidation.h"
#include "Misc/MessageDialog.h"

#if WITH_EDITOR
#include "Animation/AnimBank.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#endif

#define LOCTEXT_NAMESPACE "AnimSequenceTransformProviderData"

///////////////////////////////////////////////////////////////////////////////////////////////////

static TAutoConsoleVariable<bool> CVarAnimSequenceTransformProviderBlending(
	TEXT("r.AnimSequenceTransformProvider.Blending"),
	true,
	TEXT(""),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

///////////////////////////////////////////////////////////////////////////////////////////////////

void FAnimSequenceTrackPackedData::Serialize(FArchive& Ar)
{
	constexpr auto MakeBitMask = [](uint32 Bits) -> uint32 { return (Bits >= 32) ? 0xffffffffu : ((1u << Bits) - 1u); };

	constexpr uint32 SequenceIndexBits = 20;
	constexpr uint32 SequenceIndexMask = MakeBitMask(SequenceIndexBits);

	constexpr uint32 LoopModeShift = SequenceIndexBits;
	constexpr uint32 LoopModeBits = 1;
	constexpr uint32 LoopModeMask = MakeBitMask(LoopModeBits);

	constexpr uint32 AutoPlayShift = LoopModeShift + LoopModeBits;
	constexpr uint32 AutoPlayBits = 1;
	constexpr uint32 AutoPlayMask = MakeBitMask(AutoPlayBits);

	constexpr uint32 BlendSpaceShift = AutoPlayShift + AutoPlayBits;
	constexpr uint32 BlendSpaceBits = 1;
	constexpr uint32 BlendSpaceMask = MakeBitMask(BlendSpaceBits);

	uint32 PackedBits;

	if (Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) >= FFortniteMainBranchObjectVersion::AnimSequenceTransformProviderLayers)
	{
		if (Ar.IsSaving())
		{
			PackedBits =
				(SequenceIndex & SequenceIndexMask)
				| ((LoopMode & LoopModeMask) << LoopModeShift)
				| ((bAutoPlay & AutoPlayMask) << AutoPlayShift)
				| ((bBlendSpace & BlendSpaceMask) << BlendSpaceShift);
		}

		Ar << PackedBits;

		if (Ar.IsLoading())
		{
			SequenceIndex = PackedBits & SequenceIndexMask;
			LoopMode = (PackedBits >> LoopModeShift) & LoopModeMask;
			bAutoPlay = (PackedBits >> AutoPlayShift) & AutoPlayMask;
			bBlendSpace = (PackedBits >> BlendSpaceShift) & BlendSpaceMask;
			PatchFlags = static_cast<uint32>(EAnimSequenceTrackPatchFlags::All);
		}

		if (Ar.IsLoading() && bBlendSpace)
		{
			FMemory::Memzero(&BlendSpace, sizeof(BlendSpace));
		}

		if (bBlendSpace)
		{
			Ar << BlendSpace.Position;
			Ar << BlendSpace.PlayRate.Encoded;
			Ar << BlendSpace.BlendPosition[0].Encoded;
			Ar << BlendSpace.BlendPosition[1].Encoded;
			Ar << BlendSpace.BlendSpaceIndex;
		}
		else if (bAutoPlay)
		{
			Ar << Auto.Position;
			Ar << Auto.PlayRate.Encoded;
		}
		else
		{
			Ar << Manual.Position;
		}

		Ar << BlendTime.Encoded;
		Ar << LayerWeight.Encoded;
	}
	else
	{
		Ar << PackedBits;
		SequenceIndex = PackedBits & SequenceIndexMask;
		LoopMode = (PackedBits >> LoopModeShift) & LoopModeMask;
		bAutoPlay = (PackedBits >> AutoPlayShift) & AutoPlayMask;
		bBlendSpace = 0;
		PatchFlags = static_cast<uint32>(EAnimSequenceTrackPatchFlags::All);

		if (Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) >= FFortniteMainBranchObjectVersion::AnimSequenceTrackTimestamps)
		{
			if (bAutoPlay)
			{
				Ar << Auto.Position;
				float LegacyPlayRate;
				Ar << LegacyPlayRate;
				Auto.PlayRate = FFloat16(LegacyPlayRate);
				float LegacyBlendTime;
				Ar << LegacyBlendTime;
				BlendTime = FFloat16(LegacyBlendTime);
			}
			else
			{
				Ar << Manual.Position;
				float LegacyPreviousPosition;
				Ar << LegacyPreviousPosition; // Discard
			}
		}
		else
		{
			float Position;
			Ar << Position;

			if (bAutoPlay)
			{
				Auto.Position = Position;
				float LegacyPlayRate;
				Ar << LegacyPlayRate;
				Auto.PlayRate = FFloat16(LegacyPlayRate);
				float LegacyBlendTime;
				Ar << LegacyBlendTime;
				BlendTime = FFloat16(LegacyBlendTime);
			}
			else
			{
				Manual.Position = Position;
				float LegacyPreviousPosition;
				Ar << LegacyPreviousPosition; // Discard
			}
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////

void FAnimSequenceTrackRenderData::Patch(const FAnimSequenceTrackPackedData& Data, double WorldTime, bool bWasActive)
{
	if (!bWasActive)
	{
		bHasPreviousPosition = false;
	}

	// Only patching specific flags.
	if (Data.GetPatchFlags() != EAnimSequenceTrackPatchFlags::None && Data.GetPatchFlags() != EAnimSequenceTrackPatchFlags::All)
	{
		if (EnumHasAnyFlags(Data.GetPatchFlags(), EAnimSequenceTrackPatchFlags::PlayRate))
		{
			Source.SetPlayRate(Data.GetPlayRate(), WorldTime);
			Target.SetPlayRate(Data.GetPlayRate(), WorldTime);
		}

		if (EnumHasAnyFlags(Data.GetPatchFlags(), EAnimSequenceTrackPatchFlags::LoopMode))
		{
			Source.SetLoopMode(Data.GetLoopMode());
			Target.SetLoopMode(Data.GetLoopMode());
		}
	}
	else
	{
		if (Data.GetBlendTime() <= 0.0f || !bWasActive || !CVarAnimSequenceTransformProviderBlending.GetValueOnRenderThread())
		{
			Source = Data;
		}
		else if (BlendWeight.GetFloat() > 0.0f)
		{
			Source = Target;
		}

		BlendWeight = FFloat16(0.0f);
		Target = Data;
	}

	Source.ResetPatchFlags();
	Target.ResetPatchFlags();
}

void FAnimSequenceTrackRenderData::Tick(float DeltaTime, double WorldTime)
{
	if (Target.IsBlendSpace())
	{
		const FVector2f BlendPos = Target.GetBlendSpacePosition();
		PreviousBlendSpacePosition[0] = FFloat16(BlendPos.X);
		PreviousBlendSpacePosition[1] = FFloat16(BlendPos.Y);
	}
	PreviousTimePosition = Target.GetTimePosition(WorldTime);
	PreviousBlendWeight = BlendWeight;
	bHasPreviousPosition = true;

	const float BlendTimeValue = Target.GetBlendTime();

	if (BlendTimeValue > 0.0f && BlendWeight.GetFloat() < 1.0f && CVarAnimSequenceTransformProviderBlending.GetValueOnRenderThread())
	{
		const float NewBlendWeight = BlendWeight.GetFloat() + DeltaTime / BlendTimeValue;

		if (NewBlendWeight >= 1.0f)
		{
			BlendWeight = FFloat16(0.0f);
			Source = Target;
		}
		else
		{
			BlendWeight = FFloat16(NewBlendWeight);
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////

FAnimSequenceTransformProviderRenderData::~FAnimSequenceTransformProviderRenderData()
{
	check(ExtensionProxies.Num() == 0);
	check(ProviderProxies.Num() == 0);
}

void FAnimSequenceTransformProviderRenderData::InsertProxy(FInstancedSkinningSceneExtensionProxy* Proxy)
{
	ExtensionProxies.FindOrAdd(Proxy);
}

void FAnimSequenceTransformProviderRenderData::RemoveProxy(FInstancedSkinningSceneExtensionProxy* Proxy)
{
	ExtensionProxies.Remove(Proxy);
}

void FAnimSequenceTransformProviderRenderData::InsertProviderProxy(FAnimSequenceTransformProviderProxy* Proxy)
{
	ProviderProxies.FindOrAdd(Proxy);
}

void FAnimSequenceTransformProviderRenderData::RemoveProviderProxy(FAnimSequenceTransformProviderProxy* Proxy)
{
	ProviderProxies.Remove(Proxy);
}

void FAnimSequenceTransformProviderRenderData::PatchSequenceSlots(
	const FAnimSequenceSlotPool::FPatch& Patch,
	TConstArrayView<FAnimSequenceTransformProviderRenderSequence> Entries)
{
	check(Entries.Num() == Patch.ActivateOps.Num());

	for (FAnimSequenceTransformProviderProxy* Proxy : ProviderProxies)
	{
		Proxy->ApplySlotPatch(Patch, Entries);
	}
}

void FAnimSequenceTransformProviderRenderData::Patch(TArray<FAnimSequenceTrackPool::FPatch>&& InPatches, TArray<FAnimSequenceTransformProviderRenderLayer>&& InLayers, double WorldTime)
{
	check(!InLayers.IsEmpty());
	check(InPatches.Num() == InLayers.Num());
	check(InLayers.Num() <= ASTP_MAX_ANIM_SEQUENCE_LAYERS);
	Layers.SetNum(InLayers.Num());
	MeshSpaceMask = 0;
	LayerModeMask = 0;

	for (int32 LayerIndex = 0; LayerIndex < Layers.Num(); LayerIndex++)
	{
		Layers[LayerIndex].Layer  = InLayers[LayerIndex].Layer;
		Layers[LayerIndex].Weight = InLayers[LayerIndex].Weight;

		if (Layers[LayerIndex].Layer.bMeshSpaceRotation)
		{
			MeshSpaceMask |= (1u << LayerIndex);
		}

		const uint32 Mode = Layers[LayerIndex].Layer.BlendMode == EAnimSequenceTransformProviderLayerBlendMode::Additive ? ASTP_LAYER_MODE_ADDITIVE : ASTP_LAYER_MODE_OVERRIDE;
		LayerModeMask |= (Mode << (LayerIndex * ASTP_LAYER_MODE_BITS_PER_LAYER));
	}

	if (InPatches[0].GetNumTracks() != Layers[0].Tracks.GetNumTracks())
	{
		for (FInstancedSkinningSceneExtensionProxy* Proxy : ExtensionProxies)
		{
			Proxy->SetUniqueAnimationCount(InPatches[0].GetNumTracks());
		}
	}

	for (int32 LayerIndex = 0; LayerIndex < InPatches.Num(); LayerIndex++)
	{
		if (InPatches[LayerIndex].GetNumTracks() > 0)
		{
			Layers[LayerIndex].Tracks.Patch<FAnimSequenceTrackPackedData>(MoveTemp(InPatches[LayerIndex]), [WorldTime](FAnimSequenceTrackRenderData& Dst, const FAnimSequenceTrackPackedData& Src, bool bWasActive, int32 Index)
			{
				Dst.Patch(Src, WorldTime, bWasActive);
			});
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////

namespace UE::Anim::Private
{

static EAnimSequenceBoundsQuality ResolveSupportedBoundsQuality(const FInstancedSkinningSceneExtensionProxy* SceneExtensionProxy, EAnimSequenceBoundsQuality RequestedQuality)
{
	if (RequestedQuality == EAnimSequenceBoundsQuality::Conservative)
	{
		return RequestedQuality;
	}

	const FSkeletalMeshObject* MeshObject = SceneExtensionProxy ? SceneExtensionProxy->GetMeshObject() : nullptr;
	if (MeshObject && MeshObject->GetFeatureLevel() >= ERHIFeatureLevel::SM5)
	{
		return RequestedQuality;
	}

	return EAnimSequenceBoundsQuality::Conservative;
}

} // namespace UE::Anim::Private

FAnimSequenceTransformProviderProxy::FAnimSequenceTransformProviderProxy(TConstArrayView<FAnimSequenceTransformProviderRenderSequence> InSequences, FInstancedSkinningSceneExtensionProxy* InSceneExtensionProxy, EAnimSequenceBoundsQuality InBoundsQuality, UAnimSequenceTransformProviderDataInstance* InBoundsOwner)
	: Sequences(InSequences)
	, RenderData(new FAnimSequenceTransformProviderRenderData())
	, SceneExtensionProxy(InSceneExtensionProxy)
	, bOwnsRenderData(true)
	, BoundsQuality(UE::Anim::Private::ResolveSupportedBoundsQuality(InSceneExtensionProxy, InBoundsQuality))
	, BoundsOwner(InBoundsOwner)
{
	FAnimSequenceTransformProviderRenderLayer& BaseLayer = RenderData->Layers.Emplace_GetRef();
	BaseLayer.Tracks.Reserve(Sequences.Num());

	for (int32 SequenceIndex = 0; SequenceIndex < Sequences.Num(); ++SequenceIndex)
	{
		const FAnimSequenceTransformProviderRenderSequence& Sequence = Sequences[SequenceIndex];

		FAnimSequenceTrackAutoPlayData Data;
		Data.SequenceIndex = SequenceIndex;
		Data.Position = Sequence.Position;
		Data.PlayRate = Sequence.PlayRate;

		BaseLayer.Tracks.AllocateTrack(FAnimSequenceTrackPackedData::Pack(Data, 0.0));
	}
}

FAnimSequenceTransformProviderProxy::FAnimSequenceTransformProviderProxy(TConstArrayView<FAnimSequenceTransformProviderRenderSequence> InSequences, FInstancedSkinningSceneExtensionProxy* InSceneExtensionProxy, FAnimSequenceTransformProviderRenderData& InRenderData, EAnimSequenceBoundsQuality InBoundsQuality, UAnimSequenceTransformProviderDataInstance* InBoundsOwner)
	: Sequences(InSequences)
	, RenderData(&InRenderData)
	, SceneExtensionProxy(InSceneExtensionProxy)
	, BoundsQuality(UE::Anim::Private::ResolveSupportedBoundsQuality(InSceneExtensionProxy, InBoundsQuality))
	, BoundsOwner(InBoundsOwner)
{
}

FAnimSequenceTransformProviderProxy::~FAnimSequenceTransformProviderProxy()
{
	if (RenderData)
	{
		RenderData->RemoveProviderProxy(this);
	}

	if (bOwnsRenderData)
	{
		delete RenderData;
	}
}

void FAnimSequenceTransformProviderProxy::ApplySlotPatch(
	const FAnimSequenceSlotPool::FPatch& Patch,
	TConstArrayView<FAnimSequenceTransformProviderRenderSequence> Entries)
{
	check(IsInRenderingThread());
	check(Entries.Num() == Patch.ActivateOps.Num());

	for (const FAnimSequenceSlotPool::FPatch::FDeactivateOp& Op : Patch.DeactivateOps)
	{
		const int32 SlotIndex = static_cast<int32>(Op.Index);
		if (!Sequences.IsValidIndex(SlotIndex))
		{
			continue;
		}

		if (AnimSequenceTransformProvider)
		{
			AnimSequenceTransformProvider->UnregisterProxySequence(this, SlotIndex);
		}

		Sequences[SlotIndex] = FAnimSequenceTransformProviderRenderSequence();
	}

	for (int32 ActivateIndex = 0; ActivateIndex < Patch.ActivateOps.Num(); ++ActivateIndex)
	{
		const FAnimSequenceSlotPool::FPatch::FActivateOp& Op = Patch.ActivateOps[ActivateIndex];
		const int32 SlotIndex = static_cast<int32>(Op.Index);
		if (Sequences.Num() <= SlotIndex)
		{
			Sequences.SetNum(SlotIndex + 1);
		}

		if (Sequences[SlotIndex].Sequence && AnimSequenceTransformProvider)
		{
			AnimSequenceTransformProvider->UnregisterProxySequence(this, SlotIndex);
		}

		Sequences[SlotIndex] = Entries[ActivateIndex];
		if (Sequences[SlotIndex].Sequence && AnimSequenceTransformProvider)
		{
			AnimSequenceTransformProvider->RegisterProxySequence(this, SlotIndex);
		}
	}
}

void FAnimSequenceTransformProviderProxy::CreateRenderThreadResources(FSceneInterface& Scene, FRHICommandListBase& RHICmdList)
{
	if (RenderData)
	{
		RenderData->InsertProxy(SceneExtensionProxy);
		RenderData->InsertProviderProxy(this);
	}

	AnimSequenceTransformProvider = Scene.GetAnimSequenceTransformProvider();

	if (AnimSequenceTransformProvider)
	{
		AnimSequenceTransformProvider->RegisterProxy(this);
	}
}

void FAnimSequenceTransformProviderProxy::DestroyRenderThreadResources()
{
	if (RenderData)
	{
		RenderData->RemoveProviderProxy(this);
		RenderData->RemoveProxy(SceneExtensionProxy);
	}

	if (AnimSequenceTransformProvider)
	{
		AnimSequenceTransformProvider->UnregisterProxy(this);
		AnimSequenceTransformProvider = nullptr;
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////

bool UAnimSequenceTransformProviderData::IsSequenceValid(int32 SequenceIndex) const
{
	return Sequences.IsValidIndex(SequenceIndex);
}

bool UAnimSequenceTransformProviderData::IsSequenceSlotActive(int32 SequenceIndex) const
{
	return IsSequenceValid(SequenceIndex);
}

TArray<FAnimSequenceTransformProviderRenderSequence> UAnimSequenceTransformProviderData::BuildRenderSequences() const
{
	TArray<FAnimSequenceTransformProviderRenderSequence> Entries;
	Entries.Reserve(Sequences.Num());
	for (int32 SequenceIndex = 0; SequenceIndex < Sequences.Num(); ++SequenceIndex)
	{
		const FAnimSequenceTransformProviderSequence& Entry = Sequences[SequenceIndex];
		FAnimSequenceTransformProviderRenderSequence& Out = Entries.AddDefaulted_GetRef();
		Out.Sequence = Entry.Sequence;
		Out.PlayRate = Entry.PlayRate;
		Out.Position = Entry.Position;
		Out.RootMotionMode = Entry.RootMotionMode;
		Out.Bounds = CachedData.SequenceBounds.IsValidIndex(SequenceIndex) ? CachedData.SequenceBounds[SequenceIndex] : FBoxSphereBounds(ForceInit);
		Out.BoundsQuality = BoundsQuality;
		Out.BoundsRevision = BoundsRevision;
	}
	return Entries;
}

bool UAnimSequenceTransformProviderData::HasAnySequences() const
{
	return !Sequences.IsEmpty();
}

static TAutoConsoleVariable<int32> CVarAnimSequenceTransformProviderComputeBoundsMode(
	TEXT("r.AnimSequenceTransformProvider.ComputeBoundsMode"),
	1,
	TEXT("How bounds are produced for sequences added without explicit bounds.\n")
	TEXT("  0: CPU  - swept inline when the sequence is added.\n")
	TEXT("  1: GPU  - seeded conservatively, then refined from a readback."),
	ECVF_Default);

EAnimSequenceBoundsComputeMode UAnimSequenceTransformProviderData::GetComputeBoundsMode()
{
	return CVarAnimSequenceTransformProviderComputeBoundsMode.GetValueOnGameThread() != 0
		? EAnimSequenceBoundsComputeMode::GPU
		: EAnimSequenceBoundsComputeMode::CPU;
}

bool UAnimSequenceTransformProviderData::IsEnabled() const
{
	if (!HasAnySequences())
	{
		return false;
	}

	for (int32 SequenceIndex = 0; SequenceIndex < Sequences.Num(); ++SequenceIndex)
	{
		if (!IsSequenceValid(SequenceIndex))
		{
			continue;
		}

		const FAnimSequenceTransformProviderSequence& Entry = Sequences[SequenceIndex];
		if (Entry.Sequence == nullptr)
		{
			return false;
		}
	}

	return true;
}

const FGuid& UAnimSequenceTransformProviderData::GetTransformProviderID() const
{
	static FGuid AnimSequenceProviderId(ANIM_SEQUENCE_GPU_TRANSFORM_PROVIDER_GUID);
	return AnimSequenceProviderId;
}

uint32 UAnimSequenceTransformProviderData::GetUniqueAnimationCount(const USkinnedAsset* /*SkinnedAsset*/) const
{
	return Sequences.Num();
}

bool UAnimSequenceTransformProviderData::UsesSkeletonBatching() const
{
	return false;
}

bool UAnimSequenceTransformProviderData::HasAnimationBounds() const
{
	return CachedData.ConservativeBounds.SphereRadius > 0.0f;
}

bool UAnimSequenceTransformProviderData::GetAnimationBounds(uint32 AnimationIndex, FRenderBounds& OutBounds) const
{
	if (CachedData.ConservativeBounds.SphereRadius > 0.0f)
	{
		OutBounds = CachedData.ConservativeBounds;
		return true;
	}
	return false;
}

bool UAnimSequenceTransformProviderData::HasDynamicInstanceBounds() const
{
	return BoundsQuality != EAnimSequenceBoundsQuality::Conservative;
}

bool UAnimSequenceTransformProviderData::IsCompiling() const
{
#if WITH_EDITOR
	return CacheTasksByKeyHash.Num() > 0;
#else
	return false;
#endif
}

uint32 UAnimSequenceTransformProviderData::GetSkinningDataOffset(int32 InstanceIndex, const FTransform& ComponentTransform, const FSkinnedMeshInstanceData& InstanceData) const
{
	const uint32 AnimationIndex = InstanceData.AnimationIndex;
	if (AnimationIndex < uint32(Sequences.Num()))
	{
		return AnimationIndex * 2u;
	}

	return 0u;
}

void UAnimSequenceTransformProviderData::BeginDestroy()
{
	DestroyFence.BeginFence();
	Super::BeginDestroy();
}

bool UAnimSequenceTransformProviderData::IsReadyForFinishDestroy()
{
	if (!Super::IsReadyForFinishDestroy())
	{
		return false;
	}

#if WITH_EDITOR
	if (!TryCancelAsyncTasks())
	{
		return false;
	}
#endif

	return DestroyFence.IsFenceComplete();
}

bool UAnimSequenceTransformProviderData::IsValidFor(FInstancedSkinningSceneExtensionProxy* ExtensionProxy) const
{
	if (!HasAnySequences())
	{
		UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: provider '%ls' has no playable sequences.", *GetPathName());
		return false;
	}

	if (!SkinnedAsset || !ExtensionProxy->GetSkinnedAsset())
	{
		UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: null skinned asset for provider '%ls'", *GetPathName());
		return false;
	}

	if (SkinnedAsset != ExtensionProxy->GetSkinnedAsset())
	{
		UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: SkinnedAsset '%ls' in provider '%ls' doesn't match SkinnedAsset on InstancedSkinnedMesh: '%ls'",
			*SkinnedAsset->GetPathName(), *GetPathName(), *ExtensionProxy->GetSkinnedAsset()->GetPathName());
		return false;
	}

	const FSkeletalMeshRenderData* RenderData = SkinnedAsset->GetResourceForRendering();
	if (!RenderData || !RenderData->HasUnifiedBoneMap())
	{
		UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: SkinnedAsset '%ls' in provider '%ls' requires 'Optimize for Instancing' enabled on the skeletal mesh in the build settings.",
			*SkinnedAsset->GetPathName(), *GetPathName());
		return false;
	}

	// Nanite skeletal meshes always render from clusters built against LOD 0's bone set.
	// ASTP must source bone metadata from LOD 0 to match those clusters — if LOD 0's render
	// data is unavailable (e.g., MinLodLevel > 0 stripped it out), we cannot register.
	const FSkeletalMeshObject* MeshObject = ExtensionProxy->GetMeshObject();
	if (MeshObject && MeshObject->IsNaniteMesh())
	{
		if (!RenderData->LODRenderData.IsValidIndex(0) || RenderData->LODRenderData[0].RequiredBones.IsEmpty())
		{
			UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: Nanite skinned asset '%ls' in provider '%ls' is missing LOD 0 render data. Nanite ASTP requires LOD 0 to be loaded (set MinLodLevel = 0).",
				*SkinnedAsset->GetPathName(), *GetPathName());
			return false;
		}
	}

	const bool bHasMeshSpaceLayer = Layers.ContainsByPredicate([](const FAnimSequenceTransformProviderLayer& Layer) { return Layer.bMeshSpaceRotation; });
	const int32 MaxBonesPerGroup = bHasMeshSpaceLayer ? ASTP_MAX_BONES_PER_GROUP_MESHSPACE : ASTP_MAX_BONES_PER_GROUP;
	const int32 MinLODLevel = ExtensionProxy->GetMeshObject() ? ExtensionProxy->GetMeshObject()->GetMinLOD() : 0;
	for (int32 LODIndex = MinLODLevel; LODIndex < RenderData->LODRenderData.Num(); ++LODIndex)
	{
		if (RenderData->LODRenderData[LODIndex].RequiredBones.Num() > MaxBonesPerGroup)
		{
			UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: SkinnedAsset '%ls' in provider '%ls' LOD %d has %d bones which exceeds the maximum of %d%ls.",
				*SkinnedAsset->GetPathName(), *GetPathName(), LODIndex, RenderData->LODRenderData[LODIndex].RequiredBones.Num(), MaxBonesPerGroup,
				bHasMeshSpaceLayer ? TEXT(" (reduced due to mesh-space rotation layer)") : TEXT(""));
			return false;
		}
	}

	for (int32 SequenceIndex = 0; SequenceIndex < Sequences.Num(); ++SequenceIndex)
	{
		if (!IsSequenceSlotActive(SequenceIndex))
		{
			continue;
		}

		const FAnimSequenceTransformProviderSequence& Entry = Sequences[SequenceIndex];
		if (Entry.Sequence == nullptr)
		{
			UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: Invalid null sequence in provider '%ls' for skinned asset '%ls'",
				*GetPathName(),
				*SkinnedAsset->GetPathName());
			return false;
		}

		const USkeleton* SourceSkeleton = Entry.Sequence->GetSkeleton();
		const USkeleton* TargetSkeleton = SkinnedAsset->GetSkeleton();

		if (SourceSkeleton == nullptr)
		{
			UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: Sequence '%ls' has no skeleton, cannot use with skinned asset '%ls'",
				*Entry.Sequence->GetPathName(),
				*SkinnedAsset->GetPathName());
			return false;
		}

		if (TargetSkeleton == nullptr)
		{
			UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: Skinned asset '%ls' has no skeleton, cannot use with sequence '%ls'",
				*SkinnedAsset->GetPathName(),
				*Entry.Sequence->GetPathName());
			return false;
		}

		if (SourceSkeleton != TargetSkeleton)
		{
			const FSkeletonRemapping& SkeletonRemapping = UE::Anim::FSkeletonRemappingRegistry::Get().GetRemapping(SourceSkeleton, TargetSkeleton);

			if (!SkeletonRemapping.IsValid())
			{
				UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: Incompatible skeletons: sequence '%ls' uses skeleton '%ls', but skinned asset '%ls' uses skeleton '%ls' with no valid remapping",
					*Entry.Sequence->GetPathName(),
					*SourceSkeleton->GetPathName(),
					*SkinnedAsset->GetPathName(),
					*TargetSkeleton->GetPathName());
				return false;
			}
		}
	}

	for (int32 BlendSpaceIndex = 0; BlendSpaceIndex < BlendSpaces.Num(); BlendSpaceIndex++)
	{
		const UBlendSpace* BlendSpace = BlendSpaces[BlendSpaceIndex].BlendSpace;
		if (!BlendSpace)
		{
			UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: Null blend space at index %d in provider '%ls'",
				BlendSpaceIndex, *GetPathName());
			return false;
		}

		if (BlendSpace->GetBlendSamples().IsEmpty())
		{
			UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: Blend space '%ls' at index %d in provider '%ls' has no samples.",
				*BlendSpace->GetPathName(), BlendSpaceIndex, *GetPathName());
			return false;
		}
	}

	return true;
}

FTransformProviderRenderProxy* UAnimSequenceTransformProviderData::CreateRenderProxy(FInstancedSkinningSceneExtensionProxy* SceneExtensionProxy) const
{
	if (IsValidFor(SceneExtensionProxy))
	{
		return new FAnimSequenceTransformProviderProxy(BuildRenderSequences(), SceneExtensionProxy, BoundsQuality, nullptr);
	}
	return nullptr;
}

float UAnimSequenceTransformProviderData::GetSequencePlayLength(int32 SequenceIndex) const
{
	if (Sequences.IsValidIndex(SequenceIndex) && Sequences[SequenceIndex].Sequence)
	{
		return Sequences[SequenceIndex].Sequence->GetPlayLength();
	}
	return 0.0f;
}

namespace AnimSequenceTrackTime
{
	float GetTimeScale()
	{
		static const auto* CVar = IConsoleManager::Get().FindTConsoleVariableDataFloat(TEXT("r.AnimSequenceTransformProvider.TimeScale"));
		return CVar ? CVar->GetValueOnAnyThread() : 1.0f;
	}

	thread_local struct FTime
	{
		UWorld* World = nullptr;
		uint64 Frame = INDEX_NONE;
		double WorldTime = 0.0;

	} GTimeCache;

	double GetTime(UWorld* World)
	{
		if (World)
		{
			if (GTimeCache.Frame != GFrameCounter || GTimeCache.World != World)
			{
				GTimeCache = { World, GFrameCounter, World->GetTimeSeconds() * GetTimeScale() };
			}
			return GTimeCache.WorldTime;
		}
		return FGameTime::GetTimeSinceAppStart().GetWorldTimeSeconds();
	}
}

double UAnimSequenceTransformProviderData::GetWorldTime() const
{
#if WITH_ENGINE
	return AnimSequenceTrackTime::GetTime(GetWorld());
#else
	return 0.0;
#endif
}

UTransformProviderData* UAnimSequenceTransformProviderData::GetRootTransformProvider()
{
	return this;
}

#if WITH_EDITOR
void UAnimSequenceTransformProviderData::ForEachReferencingProvider(
	TFunctionRef<bool(const UAnimSequenceTransformProviderData*)> Predicate,
	TFunctionRef<void(UAnimSequenceTransformProviderData*)> Action)
{
	// Gather before mutating. Retriggering the cook resolves the sequence key material, which can
	// load anim sequences, and creating objects while iterating the object array is not safe.
	TArray<UAnimSequenceTransformProviderData*> Providers;
	ForEachObjectOfClass(UAnimSequenceTransformProviderData::StaticClass(), [&Predicate, &Providers](UObject* Obj)
	{
		UAnimSequenceTransformProviderData* Provider = CastChecked<UAnimSequenceTransformProviderData>(Obj);
		if (Predicate(Provider))
		{
			Providers.Add(Provider);
		}
	});

	for (UAnimSequenceTransformProviderData* Provider : Providers)
	{
		Action(Provider);

		// The action mutates the data the derived data key is built from, so the cook has to be retriggered.
		Provider->BeginCacheDerivedData(GetTargetPlatformManagerRef().GetRunningTargetPlatform());

		if (UAnimSequenceTransformProviderDataInstance* Instance = Cast<UAnimSequenceTransformProviderDataInstance>(Provider))
		{
			Instance->InitLayerPools();
		}

		for (UInstancedSkinnedMeshComponent* Component : FObjectCacheContextScope().GetContext().GetInstancedSkinnedMeshComponents(Provider))
		{
			if (Component && IsValid(Component))
			{
				Component->MarkRenderStateDirty();
			}
		}
	}
}

void UAnimSequenceTransformProviderLayerStack::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (Layers.IsEmpty())
	{
		Layers.Emplace();
	}

	Layers[0] = FAnimSequenceTransformProviderLayer();

	if (Layers.Num() > ASTP_MAX_ANIM_SEQUENCE_LAYERS)
	{
		Layers.SetNum(ASTP_MAX_ANIM_SEQUENCE_LAYERS);
	}

	UAnimSequenceTransformProviderData::ForEachReferencingProvider(
		[this](const UAnimSequenceTransformProviderData* Provider) { return Provider->GetLayerStack() == this; },
		[this](UAnimSequenceTransformProviderData* Provider) { Provider->Layers = Layers; });
}

void UAnimSequenceTransformProviderSequenceList::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// Update parent assets before rebuilding instances so every instance inherits the new list.
	UAnimSequenceTransformProviderData::ForEachReferencingProvider(
		[this](const UAnimSequenceTransformProviderData* Provider)
		{
			return Provider->SequenceList == this && !Provider->IsA<UAnimSequenceTransformProviderDataInstance>();
		},
		[this](UAnimSequenceTransformProviderData* Provider)
		{
			Provider->Sequences = Sequences;
		});

	UAnimSequenceTransformProviderData::ForEachReferencingProvider(
		[this](const UAnimSequenceTransformProviderData* Provider)
		{
			return Provider->SequenceList == this && Provider->IsA<UAnimSequenceTransformProviderDataInstance>();
		},
		[](UAnimSequenceTransformProviderData* Provider)
		{
			UAnimSequenceTransformProviderDataInstance* Instance = CastChecked<UAnimSequenceTransformProviderDataInstance>(Provider);
			Instance->RefreshFromParentProvider();
		});
}

void UAnimSequenceTransformProviderBlendSpaceList::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	UAnimSequenceTransformProviderData::ForEachReferencingProvider(
		[this](const UAnimSequenceTransformProviderData* Provider) { return Provider->BlendSpaceList == this; },
		[this](UAnimSequenceTransformProviderData* Provider) { Provider->BlendSpaces = BlendSpaces; });
}
#endif

void UAnimSequenceTransformProviderData::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
	Super::Serialize(Ar);

	if (Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) >= FFortniteMainBranchObjectVersion::AnimSequenceTransformProviderBounds)
	{
		if (Ar.IsFilterEditorOnly() && !Ar.IsObjectReferenceCollector() && !Ar.ShouldSkipBulkData())
		{
	#if WITH_EDITOR
			if (Ar.IsCooking())
			{
				if (FAnimSequenceTransformProviderCachedData* DataPtr = CacheDerivedData(Ar.CookingTarget()))
				{
					Ar << *DataPtr;
				}
				else
				{
					FAnimSequenceTransformProviderCachedData EmptyData;
					Ar << EmptyData;
				}
			}
			else
	#endif
			{
				Ar << CachedData;
			}
		}
	}

	if (Ar.IsLoading())
	{
		if (Layers.IsEmpty())
		{
			Layers.Emplace();
		}
	}
}

void UAnimSequenceTransformProviderData::PostLoad()
{
	Super::PostLoad();

#if WITH_EDITORONLY_DATA
	// Sync from shared assets to inline data. Ensure the source assets have completed
	// their own PostLoad before reading from them.
	if (SequenceList)
	{
		SequenceList->ConditionalPostLoad();
		Sequences = SequenceList->GetSequences();
	}

	if (LayerStack)
	{
		LayerStack->ConditionalPostLoad();
		Layers = LayerStack->GetLayers();
	}

	if (BlendSpaceList)
	{
		BlendSpaceList->ConditionalPostLoad();
		BlendSpaces = BlendSpaceList->GetBlendSpaces();
	}
#endif

#if WITH_EDITOR
	if (FApp::CanEverRender() && CachedData.SequenceBounds.IsEmpty())
	{
		BeginCacheDerivedData(GetTargetPlatformManagerRef().GetRunningTargetPlatform());
	}
#endif
}

#if WITH_EDITOR

void UAnimSequenceTransformProviderData::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	++BoundsRevision;

	if (!IsTemplate() && !FUObjectThreadContext::Get().IsRoutingPostLoad)
	{
		MarkPackageDirty();
	}

	// Sync from shared assets to inline data
#if WITH_EDITORONLY_DATA
	if (SequenceList)
	{
		Sequences = SequenceList->GetSequences();
	}

	if (LayerStack)
	{
		Layers = LayerStack->GetLayers();
	}

	if (BlendSpaceList)
	{
		BlendSpaces = BlendSpaceList->GetBlendSpaces();
	}
#endif

	// Ensure layer 0 always exists
	if (Layers.IsEmpty())
	{
		Layers.Emplace();
	}

	// Ensure layer 0 is always the default.
	Layers[0] = FAnimSequenceTransformProviderLayer();

	// Ensure we stay under the maximum layer limit.
	if (Layers.Num() > ASTP_MAX_ANIM_SEQUENCE_LAYERS)
	{
		Layers.SetNum(ASTP_MAX_ANIM_SEQUENCE_LAYERS);
	}

	BeginCacheDerivedData(GetTargetPlatformManagerRef().GetRunningTargetPlatform());

	ForEachObjectOfClass(UAnimSequenceTransformProviderDataInstance::StaticClass(), [this](UObject* Obj)
	{
		if (UAnimSequenceTransformProviderDataInstance* Provider = Cast<UAnimSequenceTransformProviderDataInstance>(Obj))
		{
			if (Provider->GetRootTransformProvider() == this)
			{
				Provider->SetParentProvider(this);
			}
		}
	});

	// Mark render state dirty for components which reference this asset.
	FObjectCacheContextScope ObjectCacheScope;
	for (UInstancedSkinnedMeshComponent* Component : ObjectCacheScope.GetContext().GetInstancedSkinnedMeshComponents(this))
	{
		if (Component && IsValid(Component))
		{
			Component->MarkRenderStateDirty();
		}
	}
}

UAnimSequenceTransformProviderData* UAnimSequenceTransformProviderData::CreateFromAnimBankData(UAnimBankData* InAnimBankData)
{
	if (!InAnimBankData)
	{
		return nullptr;
	}

	UPackage* Package = InAnimBankData->GetOutermost();
	const FString NewAssetName = InAnimBankData->GetName() + TEXT("_ASTP");
	const FString NewAssetPath = FPackageName::GetLongPackagePath(Package->GetName()) / NewAssetName;

	if (StaticFindObject(UAnimSequenceTransformProviderData::StaticClass(), nullptr, *NewAssetPath))
	{
		UE_LOGF(LogAnimation, Warning, "CreateFromAnimBankData: Asset already exists at %ls", *NewAssetPath);
		return nullptr;
	}

	UPackage* NewPackage = CreatePackage(*NewAssetPath);
	if (!NewPackage)
	{
		return nullptr;
	}

	UAnimSequenceTransformProviderData* NewProviderData = NewObject<UAnimSequenceTransformProviderData>(NewPackage, *NewAssetName, RF_Public | RF_Standalone);

	if (!NewProviderData)
	{
		return nullptr;
	}

	for (const FAnimBankItem& BankItem : InAnimBankData->AnimBankItems)
	{
		FAnimSequenceTransformProviderSequence Sequence;
		if (BankItem.BankAsset)
		{
			if (!NewProviderData->SkinnedAsset)
			{
				NewProviderData->SkinnedAsset = BankItem.BankAsset->Asset;
			}

			const TArray<FAnimBankSequence>& BankSequences = BankItem.BankAsset->Sequences;
			if (BankSequences.IsValidIndex(BankItem.SequenceIndex))
			{
				const FAnimBankSequence& BankSequence = BankSequences[BankItem.SequenceIndex];
				Sequence.Sequence = BankSequence.Sequence;
				Sequence.PlayRate = BankSequence.PlayRate;
				Sequence.Position = BankSequence.Position;
			}
		}
		NewProviderData->Sequences.Add(Sequence);
	}

	NewProviderData->Layers.Emplace();
	NewProviderData->MarkPackageDirty();
	FAssetRegistryModule::AssetCreated(NewProviderData);
	return NewProviderData;
}

UAnimSequenceTransformProviderData* UAnimSequenceTransformProviderData::CreateFromAnimBank(UAnimBank* InAnimBank)
{
	if (!InAnimBank)
	{
		return nullptr;
	}

	UPackage* Package = InAnimBank->GetOutermost();
	const FString NewAssetName = InAnimBank->GetName() + TEXT("_ASTP");
	const FString NewAssetPath = FPackageName::GetLongPackagePath(Package->GetName()) / NewAssetName;

	if (StaticFindObject(UAnimSequenceTransformProviderData::StaticClass(), nullptr, *NewAssetPath))
	{
		UE_LOGF(LogAnimation, Warning, "CreateFromAnimBankData: Asset already exists at %ls", *NewAssetPath);
		return nullptr;
	}

	UPackage* NewPackage = CreatePackage(*NewAssetPath);
	if (!NewPackage)
	{
		return nullptr;
	}

	UAnimSequenceTransformProviderData* NewProviderData = NewObject<UAnimSequenceTransformProviderData>(NewPackage, *NewAssetName, RF_Public | RF_Standalone);

	if (!NewProviderData)
	{
		return nullptr;
	}

	for (const FAnimBankSequence& BankSequence : InAnimBank->Sequences)
	{
		FAnimSequenceTransformProviderSequence Sequence;
		Sequence.Sequence = BankSequence.Sequence;
		Sequence.PlayRate = BankSequence.PlayRate;
		Sequence.Position = BankSequence.Position;
		NewProviderData->Sequences.Add(Sequence);
	}

	NewProviderData->SkinnedAsset = InAnimBank->Asset;
	NewProviderData->Layers.Emplace();
	NewProviderData->MarkPackageDirty();
	FAssetRegistryModule::AssetCreated(NewProviderData);
	return NewProviderData;
}

EDataValidationResult UAnimSequenceTransformProviderData::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);

#if WITH_EDITORONLY_DATA
	const TArray<FAnimSequenceTransformProviderLayer>& EffectiveLayers = LayerStack ? LayerStack->GetLayers() : Layers;
#else
	const TArray<FAnimSequenceTransformProviderLayer>& EffectiveLayers = Layers;
#endif
	const bool bHasAdditiveLayer = EffectiveLayers.ContainsByPredicate([](const FAnimSequenceTransformProviderLayer& Layer)
	{
		return Layer.BlendMode == EAnimSequenceTransformProviderLayerBlendMode::Additive;
	});

	if (BoundsQuality == EAnimSequenceBoundsQuality::PerSequence && bHasAdditiveLayer)
	{
		Context.AddError(FText::Format(LOCTEXT("PerSequenceBoundsWithAdditiveLayer",
			"AnimSequenceTransformProvider {0} cannot use PerSequence bounds with additive layers. Use Conservative or PerPose bounds."),
			FText::FromString(GetPathName())
		));
		Result = EDataValidationResult::Invalid;
	}

	if (SkinnedAsset)
	{
		const FSkeletalMeshRenderData* RenderData = SkinnedAsset->GetResourceForRendering();
		if (RenderData)
		{
			if (!RenderData->HasUnifiedBoneMap())
			{
				Context.AddError(FText::Format(LOCTEXT("NoUnifiedBoneMap",
					"AnimSequenceTransformProvider {0} requires 'Optimize for Instancing' on skinned asset {1}. It can be enabled in the skeletal mesh build settings."),
					FText::FromString(GetPathName()),
					FText::FromString(SkinnedAsset->GetPathName())
				));
				Result = EDataValidationResult::Invalid;
			}

			const bool bHasMeshSpaceLayer = EffectiveLayers.ContainsByPredicate([](const FAnimSequenceTransformProviderLayer& Layer) { return Layer.bMeshSpaceRotation; });
			const int32 MaxBonesPerGroup = bHasMeshSpaceLayer ? ASTP_MAX_BONES_PER_GROUP_MESHSPACE : ASTP_MAX_BONES_PER_GROUP;
			const int32 MaxPerPoseBones = ASTP_MAX_DYNAMIC_BOUNDS_COMPACT_BONES;
			for (const FSkeletalMeshLODRenderData& LODData : RenderData->LODRenderData)
			{
				if (LODData.RequiredBones.Num() > MaxBonesPerGroup)
				{
					Context.AddWarning(FText::Format(LOCTEXT("TooManyBones",
						"AnimSequenceTransformProvider {0} skinned asset {1} LOD has {2} bones which exceeds the maximum of {3}.{4}"),
						FText::FromString(GetPathName()),
						FText::FromString(SkinnedAsset->GetPathName()),
						FText::AsNumber(LODData.RequiredBones.Num()),
						FText::AsNumber(MaxBonesPerGroup),
						bHasMeshSpaceLayer ? LOCTEXT("MeshSpaceNote", " Limit is reduced due to mesh-space rotation layer.") : FText::GetEmpty()
					));
				}

				if (BoundsQuality == EAnimSequenceBoundsQuality::PerPose
					&& LODData.RequiredBones.Num() > MaxPerPoseBones)
				{
					Context.AddWarning(FText::Format(LOCTEXT("TooManyPerPoseBones",
						"AnimSequenceTransformProvider {0} skinned asset {1} LOD has {2} bones, exceeding the PerPose bounds limit of {3}."),
						FText::FromString(GetPathName()),
						FText::FromString(SkinnedAsset->GetPathName()),
						FText::AsNumber(LODData.RequiredBones.Num()),
						FText::AsNumber(MaxPerPoseBones)
					));
				}
			}
		}
	}

	for (int32 SequenceIndex = 0; SequenceIndex < Sequences.Num(); ++SequenceIndex)
	{
		if (!IsSequenceValid(SequenceIndex))
		{
			continue;
		}

		const FAnimSequenceTransformProviderSequence& Entry = Sequences[SequenceIndex];
		if (Entry.Sequence == nullptr)
		{
			Context.AddError(FText::Format(LOCTEXT("NullSequence",
				"AnimSequenceTransformProvider {0} invalid null sequence."),
				FText::FromString(GetPathName())
			));
			Result = EDataValidationResult::Invalid;
			continue;
		}

		const FFrameRate SampleRate = Entry.Sequence->GetSamplingFrameRate();
		const int32 NumFrames = SampleRate.AsFrameTime(Entry.Sequence->GetPlayLength()).RoundToFrame().Value;
		if (NumFrames > ASTP_MAX_KEY_INDEX)
		{
			Context.AddWarning(FText::Format(LOCTEXT("TooManyFrames",
				"AnimSequenceTransformProvider {0} sequence {1} has {2} frames which exceeds the maximum of {3}. Frames will be clamped."),
				FText::FromString(GetPathName()),
				FText::FromString(Entry.Sequence->GetPathName()),
				FText::AsNumber(NumFrames),
				FText::AsNumber(ASTP_MAX_KEY_INDEX)
			));
		}

		const USkeleton* SourceSkeleton = Entry.Sequence->GetSkeleton();

		if (SourceSkeleton == nullptr)
		{
			Context.AddError(FText::Format(LOCTEXT("NullSourceSkeleton",
				"AnimSequenceTransformProvider {0} sequence {1} has a null skeleton."),
				FText::FromString(GetPathName()),
				FText::FromString(Entry.Sequence->GetPathName())
			));
			Result = EDataValidationResult::Invalid;
			continue;
		}

		if (SkinnedAsset)
		{
			const USkeleton* TargetSkeleton = SkinnedAsset->GetSkeleton();

			if (TargetSkeleton == nullptr)
			{
				Context.AddError(FText::Format(LOCTEXT("NullTargetSkeleton",
					"AnimSequenceTransformProvider {0} skinned mesh {1} has a null skeleton."),
					FText::FromString(GetPathName()),
					FText::FromString(SkinnedAsset->GetPathName())
				));
				Result = EDataValidationResult::Invalid;
				continue;
			}

			if (SourceSkeleton != TargetSkeleton)
			{
				const FSkeletonRemapping& SkeletonRemapping = UE::Anim::FSkeletonRemappingRegistry::Get().GetRemapping(SourceSkeleton, TargetSkeleton);

				if (!SkeletonRemapping.IsValid())
				{
					Context.AddError(FText::Format(LOCTEXT("IncompatibleSkeletons",
						"AnimSequenceTransformProvider {0} Incompatible skeletons: sequence {1} uses skeleton {2}, but skinned asset {3} uses skeleton {4} with no valid remapping."),
						FText::FromString(GetPathName()),
						FText::FromString(Entry.Sequence->GetPathName()),
						FText::FromString(SourceSkeleton->GetPathName()),
						FText::FromString(SkinnedAsset->GetPathName())
					));
					Result = EDataValidationResult::Invalid;
					continue;
				}
			}
		}
	}

	for (int32 BlendSpaceIndex = 0; BlendSpaceIndex < BlendSpaces.Num(); BlendSpaceIndex++)
	{
		const UBlendSpace* BlendSpace = BlendSpaces[BlendSpaceIndex].BlendSpace;
		if (!BlendSpace)
		{
			Context.AddError(FText::Format(LOCTEXT("NullBlendSpace",
				"AnimSequenceTransformProvider {0} has a null blend space at index {1}."),
				FText::FromString(GetPathName()),
				FText::AsNumber(BlendSpaceIndex)
			));
			Result = EDataValidationResult::Invalid;
			continue;
		}

		const TArray<FBlendSample>& Samples = BlendSpace->GetBlendSamples();
		if (Samples.IsEmpty())
		{
			Context.AddError(FText::Format(LOCTEXT("EmptyBlendSpace",
				"AnimSequenceTransformProvider {0} blend space {1} at index {2} has no samples."),
				FText::FromString(GetPathName()),
				FText::FromString(BlendSpace->GetPathName()),
				FText::AsNumber(BlendSpaceIndex)
			));
			Result = EDataValidationResult::Invalid;
			continue;
		}

		for (const FBlendSample& Sample : Samples)
		{
			const UAnimSequence* SampleSequence = Cast<UAnimSequence>(Sample.Animation);
			if (!SampleSequence)
			{
				Context.AddError(FText::Format(LOCTEXT("BlendSpaceSampleNotSequence",
					"AnimSequenceTransformProvider {0} blend space {1} contains a sample that is not an animation sequence."),
					FText::FromString(GetPathName()),
					FText::FromString(BlendSpace->GetPathName())
				));
				Result = EDataValidationResult::Invalid;
				continue;
			}

			bool bFound = false;
			for (const FAnimSequenceTransformProviderSequence& Seq : Sequences)
			{
				if (Seq.Sequence == SampleSequence)
				{
					bFound = true;
					break;
				}
			}

			if (!bFound)
			{
				Context.AddError(FText::Format(LOCTEXT("BlendSpaceSampleNotInSequences",
					"AnimSequenceTransformProvider {0} blend space {1} sample sequence {2} is not in the Sequences array."),
					FText::FromString(GetPathName()),
					FText::FromString(BlendSpace->GetPathName()),
					FText::FromString(SampleSequence->GetPathName())
				));
				Result = EDataValidationResult::Invalid;
			}
		}
	}

	return Result;
}

#endif // WITH_EDITOR

///////////////////////////////////////////////////////////////////////////////////////////////////

class UAnimSequenceTransformProviderDataInstance::FPlaybackTracker
{
public:
	explicit FPlaybackTracker(int32 InNumLayers)
		: NumLayers(InNumLayers)
	{}

	void SetSourceData(int32 TrackIndex, int32 LayerIndex, const FAnimSequenceTrackPackedData& Current, float InBlendTime, double WorldTime)
	{
		const int32 RequiredSize = (TrackIndex + 1) * NumLayers;
		if (States.Num() < RequiredSize)
		{
			NumTracks = TrackIndex + 1;
			States.SetNum(RequiredSize);
		}

		FBlendState& State = GetState(TrackIndex, LayerIndex);

		if (State.BlendStartTime < 0.0)
		{
			State.BlendStartTime = 0.0;
			return;
		}

		if (InBlendTime > 0.0f)
		{
			if (Current.IsManual())
			{
				State.ManualPosition = Current.GetManualPosition();
			}
			else
			{
				State.ReferenceTimestamp = Current.GetReferenceTimestamp();
			}

			State.PlayRate = FFloat16(Current.GetPlayRate());
			State.SequenceIndex = Current.IsBlendSpace() ? 0 : Current.GetSequenceIndex();
			State.LoopMode = static_cast<uint32>(Current.GetLoopMode());
			State.bAutoPlay = Current.IsAutoPlay();
			State.bBlendSpace = Current.IsBlendSpace();
			State.BlendStartTime = WorldTime;
			State.BlendTime = FFloat16(InBlendTime);
		}
	}

	FAnimSequenceTrackPosition GetPosition(
		int32 TrackIndex,
		int32 LayerIndex,
		const FAnimSequenceTrackPackedData& CurrentTarget,
		double WorldTime,
		TConstArrayView<FAnimSequenceTransformProviderSequence> InSequences) const
	{
		FAnimSequenceTrackPosition Result;
		Result.TargetPosition = DerivePosition(CurrentTarget, WorldTime, InSequences);

		if (!IsValidIndex(TrackIndex, LayerIndex))
		{
			Result.SourcePosition = Result.TargetPosition;
			return Result;
		}

		const FBlendState& State = GetState(TrackIndex, LayerIndex);

		if (State.BlendStartTime >= 0.0)
		{
			const float BlendTimeValue = State.BlendTime.GetFloat();
			const float Elapsed = static_cast<float>(WorldTime - State.BlendStartTime);
			Result.BlendWeight = (BlendTimeValue > 0.0f) ? FMath::Clamp(Elapsed / BlendTimeValue, 0.0f, 1.0f) : 0.0f;
			Result.BlendTime = BlendTimeValue;

			if (Result.IsBlending())
			{
				Result.SourcePosition = DerivePosition(State, WorldTime, InSequences);
			}
			else
			{
				Result.SourcePosition = Result.TargetPosition;
				Result.BlendWeight = 0.0f;
			}
		}
		else
		{
			Result.SourcePosition = Result.TargetPosition;
		}

		return Result;
	}

private:
	struct FBlendState
	{
		uint32 SequenceIndex : 20 = 0;
		uint32 LoopMode      : 1  = 0;
		uint32 bAutoPlay     : 1  = 0;
		uint32 bBlendSpace   : 1  = 0;
		union
		{
			double ReferenceTimestamp;
			float ManualPosition;
		};
		double BlendStartTime     = -1.0;
		FFloat16 PlayRate         = FFloat16(1.0f);
		FFloat16 BlendTime        = FFloat16(0.0f);
	};

	FBlendState& GetState(int32 TrackIndex, int32 LayerIndex)
	{
		return States[TrackIndex * NumLayers + LayerIndex];
	}

	const FBlendState& GetState(int32 TrackIndex, int32 LayerIndex) const
	{
		return States[TrackIndex * NumLayers + LayerIndex];
	}

	bool IsValidIndex(int32 TrackIndex, int32 LayerIndex) const
	{
		const int32 Index = TrackIndex * NumLayers + LayerIndex;
		return Index >= 0 && Index < States.Num();
	}

	static float DerivePosition(const FAnimSequenceTrackPackedData& Data, double WorldTime, TConstArrayView<FAnimSequenceTransformProviderSequence> InSequences)
	{
		if (Data.IsBlendSpace())
		{
			return static_cast<float>(Data.GetTimePosition(WorldTime));
		}

		const int32 SequenceIndex = Data.GetSequenceIndex();

		if (!InSequences.IsValidIndex(SequenceIndex) || !InSequences[SequenceIndex].Sequence)
		{
			return 0.0f;
		}

		return FAnimSequenceTrackPackedData::WrapPosition(
			Data.GetLoopMode(),
			Data.GetTimePosition(WorldTime),
			InSequences[SequenceIndex].Sequence->GetPlayLength());
	}

	float DerivePosition(const FBlendState& State, double WorldTime, TConstArrayView<FAnimSequenceTransformProviderSequence> InSequences) const
	{
		if (State.bAutoPlay || State.bBlendSpace)
		{
			const double RawPosition = (WorldTime - State.ReferenceTimestamp) * State.PlayRate.GetFloat();

			if (State.bBlendSpace)
			{
				// Blend space has no single sequence length, return raw time.
				return static_cast<float>(RawPosition);
			}

			if (InSequences.IsValidIndex(State.SequenceIndex) && InSequences[State.SequenceIndex].Sequence)
			{
				return FAnimSequenceTrackPackedData::WrapPosition(
					static_cast<EAnimSequenceTrackLoopMode>(State.LoopMode),
					RawPosition,
					InSequences[State.SequenceIndex].Sequence->GetPlayLength());
			}

			return static_cast<float>(RawPosition);
		}

		return State.ManualPosition;
	}

	TArray<FBlendState> States;
	int32 NumTracks = 0;
	int32 NumLayers = 0;
};

///////////////////////////////////////////////////////////////////////////////////////////////////

UAnimSequenceTransformProviderDataInstance* UAnimSequenceTransformProviderDataInstance::CreateAnimSequenceTransformProviderDataInstance(UAnimSequenceTransformProviderData* ProviderData, UInstancedSkinnedMeshComponent* Owner)
{
	if (IsValid(ProviderData) && IsValid(Owner))
	{
		UAnimSequenceTransformProviderDataInstance* AnimSequenceInstance = NewObject<UAnimSequenceTransformProviderDataInstance>(Owner);
		AnimSequenceInstance->SetParentProvider(ProviderData);
		return AnimSequenceInstance;
	}

	return nullptr;
}

void UAnimSequenceTransformProviderDataInstance::RefreshFromParentProvider()
{
	if (ParentProvider)
	{
		SetParentProvider(ParentProvider);
	}
}

void UAnimSequenceTransformProviderDataInstance::SetParentProvider(UAnimSequenceTransformProviderData* ProviderData)
{
	check(ProviderData);
	ParentProvider = ProviderData;
	SkinnedAsset = ProviderData->SkinnedAsset;
	if (BoundsQuality != ProviderData->BoundsQuality)
	{
		SequenceBoundsCache.Reset();
	}
	BoundsQuality = ProviderData->BoundsQuality;
	BoundsRevision = ProviderData->BoundsRevision;
	Layers = ProviderData->Layers;
	BlendSpaces = ProviderData->BlendSpaces;
	bEnableBlendTracking = ProviderData->bEnableBlendTracking;

#if WITH_EDITORONLY_DATA
	SequenceList = ProviderData->SequenceList;
	LayerStack = ProviderData->LayerStack;
	BlendSpaceList = ProviderData->BlendSpaceList;
#endif

	InheritParentSequences();
	InitLayerPools();
}

void UAnimSequenceTransformProviderDataInstance::InheritParentSequences()
{
	check(ParentProvider);

	struct FPreservedSequence
	{
		int32 OldIndex = INDEX_NONE;
		FAnimSequenceTransformProviderSequence Sequence;
		FAnimSequenceSlotData SlotData;
	};

	const TArray<FAnimSequenceTransformProviderSequence>& ParentSequences = ParentProvider->GetSequences();
	const bool bParentBoundsReady = !ParentProvider->IsCompiling();

	TArray<FPreservedSequence> PreservedSequences;
	TArray<int32> ActiveSequenceIndices;
	SequenceSlots.EnumerateActiveTracks([this, &ParentSequences, &PreservedSequences, &ActiveSequenceIndices](int32 SequenceIndex)
	{
		ActiveSequenceIndices.Add(SequenceIndex);

		const FAnimSequenceSlotData& SlotData = SequenceSlots.GetData(SequenceIndex);
		if (!Sequences.IsValidIndex(SequenceIndex))
		{
			return;
		}

		if (SlotData.bUserAllocated)
		{
			PreservedSequences.Add({ SequenceIndex, Sequences[SequenceIndex], SlotData });
			return;
		}

		const UAnimSequence* OldSequence = Sequences[SequenceIndex].Sequence;
		const bool bStillDeclared = ParentSequences.IsValidIndex(SequenceIndex)
			&& ParentSequences[SequenceIndex].Sequence == OldSequence;
		if (OldSequence && !bStillDeclared)
		{
			QueueSequenceRelease(SequenceIndex);
		}
	});

	for (const int32 SequenceIndex : ActiveSequenceIndices)
	{
		verify(SequenceSlots.DeallocateTrack(SequenceIndex));
	}

	const FBoxSphereBounds FallbackBounds = SkinnedAsset ? SkinnedAsset->GetBounds() : FBoxSphereBounds(ForceInit);

	Sequences = ParentSequences;

	for (int32 SequenceIndex = 0; SequenceIndex < ParentSequences.Num(); ++SequenceIndex)
	{
		const bool bHasCookedBounds = bParentBoundsReady
			&& ParentProvider->CachedData.SequenceBounds.IsValidIndex(SequenceIndex)
			&& ParentProvider->CachedData.SequenceBounds[SequenceIndex].SphereRadius > 0.0f;

		FAnimSequenceSlotData SlotData;
		SlotData.bUserAllocated = false;
		SlotData.Bounds = bHasCookedBounds ? ParentProvider->CachedData.SequenceBounds[SequenceIndex] : FallbackBounds;

		const bool bNeedsRefinement = !bHasCookedBounds;
		const bool bForceNewGeneration = true;
		SetBoundsPendingState(SlotData, bNeedsRefinement, bForceNewGeneration);

		SequenceSlots.AllocateTrack(SlotData);
	}

	TMap<int32, int32> UserSequenceRemap;
	for (const FPreservedSequence& Preserved : PreservedSequences)
	{
		int32 NewIndex = SequenceSlots.AllocateTrackAt(Preserved.OldIndex, Preserved.SlotData);
		if (NewIndex == INDEX_NONE)
		{
			NewIndex = SequenceSlots.AllocateTrack(Preserved.SlotData);
		}

		if (NewIndex == INDEX_NONE || NewIndex > FAnimSequenceTrackPackedData::MaxSequenceIndex)
		{
			UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: dropped user sequence %d on instance '%ls' during parent re-inherit.",
				Preserved.OldIndex, *GetPathName());
			continue;
		}

		if (Sequences.Num() <= NewIndex)
		{
			Sequences.SetNum(NewIndex + 1);
		}

		Sequences[NewIndex] = Preserved.Sequence;

		if (NewIndex != Preserved.OldIndex)
		{
			UserSequenceRemap.Add(Preserved.OldIndex, NewIndex);
		}
	}

	if (!UserSequenceRemap.IsEmpty())
	{
		for (FAnimSequenceTrackPool& Pool : TrackPools)
		{
			Pool.EnumerateActiveTracks([&Pool, &UserSequenceRemap](int32 TrackIndex)
				{
					FAnimSequenceTrackPackedData& Data = Pool.GetData(TrackIndex);
					if (const int32* NewIndex = Data.IsBlendSpace() ? nullptr : UserSequenceRemap.Find(Data.GetSequenceIndex()))
					{
						Data.SetSequenceIndex(*NewIndex);
						Pool.SetDirty(TrackIndex);
					}
				});
		}
	}

	SequenceBoundsCache.Reset();
	BuildSequenceSlotBounds();
}

bool UAnimSequenceTransformProviderDataInstance::IsSequenceValid(int32 SequenceIndex) const
{
	return SequenceSlots.IsActiveIndex(SequenceIndex)
		&& Sequences.IsValidIndex(SequenceIndex)
		&& Sequences[SequenceIndex].Sequence;
}

bool UAnimSequenceTransformProviderDataInstance::IsSequenceSlotActive(int32 SequenceIndex) const
{
	return SequenceSlots.IsActiveIndex(SequenceIndex);
}

TArray<FAnimSequenceTransformProviderRenderSequence> UAnimSequenceTransformProviderDataInstance::BuildRenderSequences() const
{
	TArray<FAnimSequenceTransformProviderRenderSequence> Entries = Super::BuildRenderSequences();
	for (int32 SequenceIndex = 0; SequenceIndex < Entries.Num(); ++SequenceIndex)
	{
		if (SequenceSlots.IsActiveIndex(SequenceIndex))
		{
			const FAnimSequenceSlotData& SlotData = SequenceSlots.GetData(SequenceIndex);
			Entries[SequenceIndex].Bounds = SlotData.Bounds;
			Entries[SequenceIndex].bBoundsPending = SlotData.bBoundsPending;
			Entries[SequenceIndex].BoundsGeneration = SlotData.BoundsGeneration;
			Entries[SequenceIndex].BoundsRevision = BoundsRevision;
			Entries[SequenceIndex].BoundsQuality = BoundsQuality;
		}
	}
	return Entries;
}

bool UAnimSequenceTransformProviderDataInstance::IsEnabled() const
{
	// An instance without tracks, a skinned asset, or active sequence slots cannot render.
	if (TrackPools.IsEmpty() || TrackPools[0].GetNumTracks() == 0 || !SkinnedAsset)
	{
		return false;
	}

	// Released slots are tombstones and are skipped; only live entries have to be playable. An
	// instance whose slots have all been released has nothing to drive the tracks with.
	if (!SequenceSlots.HasActiveTracks())
	{
		return false;
	}

	bool bAllActiveSlotsValid = true;
	SequenceSlots.EnumerateActiveTracks([this, &bAllActiveSlotsValid](int32 SequenceIndex)
	{
		bAllActiveSlotsValid &= Sequences.IsValidIndex(SequenceIndex) && Sequences[SequenceIndex].Sequence != nullptr;
	});

	return bAllActiveSlotsValid;
}

uint32 UAnimSequenceTransformProviderDataInstance::GetUniqueAnimationCount(const USkinnedAsset* /*SkinnedAsset*/) const
{
	return !TrackPools.IsEmpty() ? TrackPools[0].GetNumTracks() : 0;
}

uint32 UAnimSequenceTransformProviderDataInstance::GetSkinningDataOffset(int32 InstanceIndex, const FTransform& ComponentTransform, const FSkinnedMeshInstanceData& InstanceData) const
{
	const uint32 AnimationIndex = InstanceData.AnimationIndex;
	if (!TrackPools.IsEmpty() && AnimationIndex < uint32(TrackPools[0].GetNumTracks()))
	{
		return AnimationIndex * 2u;
	}

	return 0u;
}

bool UAnimSequenceTransformProviderDataInstance::HasAnimationBounds() const
{
	return SequenceBoundsUnion.SphereRadius > 0.0f;
}

bool UAnimSequenceTransformProviderDataInstance::GetAnimationBounds(uint32 /*TrackIndex*/, FRenderBounds& OutBounds) const
{
	if (SequenceBoundsUnion.SphereRadius <= 0.0f)
	{
		return false;
	}

	OutBounds = FRenderBounds(SequenceBoundsUnion);
	return true;
}

UTransformProviderData* UAnimSequenceTransformProviderDataInstance::GetRootTransformProvider()
{
	return ParentProvider;
}

bool UAnimSequenceTransformProviderDataInstance::IsCompiling() const
{
	if (ParentProvider && ParentProvider->IsCompiling())
	{
		return true;
	}

	return Super::IsCompiling();
}

FTransformProviderRenderProxy* UAnimSequenceTransformProviderDataInstance::CreateRenderProxy(FInstancedSkinningSceneExtensionProxy* SceneExtensionProxy) const
{
	if (IsValidFor(SceneExtensionProxy))
	{
		return new FAnimSequenceTransformProviderProxy(BuildRenderSequences(), SceneExtensionProxy, *RenderData, BoundsQuality, const_cast<UAnimSequenceTransformProviderDataInstance*>(this));
	}
	return nullptr;
}

void UAnimSequenceTransformProviderDataInstance::BeginDestroy()
{
	if (WorldTickEndHandle.IsValid())
	{
		FWorldDelegates::OnWorldTickEnd.Remove(WorldTickEndHandle);
		WorldTickEndHandle.Reset();
	}
	PendingBoundsResults.Reset();

	ENQUEUE_RENDER_COMMAND(AnimSequenceDataInstanceRelease)([RenderData = MoveTemp(RenderData)](FRHICommandList&) mutable
	{
		// Move destruction onto the render thread.
	});

	PlaybackTracker.Reset();
	Super::BeginDestroy();
}

void UAnimSequenceTransformProviderDataInstance::MarkOwnerRenderStateDirty()
{
	if (bPendingRenderStateDirty)
	{
		return;
	}

	if (!CachedOwnerComponent)
	{
		CachedOwnerComponent = GetTypedOuter<UInstancedSkinnedMeshComponent>();
	}

	if (CachedOwnerComponent)
	{
		CachedOwnerComponent->MarkRenderInstancesDirty();
		bPendingRenderStateDirty = true;
	}
}

void UAnimSequenceTransformProviderDataInstance::EnqueueBoundsFromRenderThread(TConstArrayView<FAnimSequenceTransformProviderBoundsResult> Results)
{
	check(IsInGameThread());
	if (HasAnyFlags(RF_BeginDestroyed | RF_FinishDestroyed))
	{
		return;
	}

	PendingBoundsResults.Append(Results.GetData(), Results.Num());

	if (!WorldTickEndHandle.IsValid())
	{
		WorldTickEndHandle = FWorldDelegates::OnWorldTickEnd.AddUObject(this, &UAnimSequenceTransformProviderDataInstance::DrainPendingBounds);
	}
}

void UAnimSequenceTransformProviderDataInstance::DrainPendingBounds(UWorld* World, ELevelTick TickType, float DeltaSeconds)
{
	check(IsInGameThread());

	FWorldDelegates::OnWorldTickEnd.Remove(WorldTickEndHandle);
	WorldTickEndHandle.Reset();

	TArray<FAnimSequenceTransformProviderBoundsResult> Results = MoveTemp(PendingBoundsResults);
	PendingBoundsResults.Reset();
	bool bAppliedAnyResult = false;

	for (const FAnimSequenceTransformProviderBoundsResult& Result : Results)
	{
		const int32 SlotIndex = Result.SequenceIndex;
		if (!IsSequenceValid(SlotIndex)
			|| Sequences[SlotIndex].Sequence != Result.Sequence.Get()
			|| Sequences[SlotIndex].RootMotionMode != Result.RootMotionMode
			|| SequenceSlots.GetData(SlotIndex).BoundsGeneration != Result.Generation
			|| !Result.bHasAcceptedShapes
			|| Result.Bounds.ContainsNaN()
			|| Result.Bounds.SphereRadius <= 0.0f)
		{
			continue;
		}

		FAnimSequenceSlotData SlotData = SequenceSlots.GetData(SlotIndex);
		SlotData.Bounds = SlotData.BoundsSampleStep == 0 ? Result.Bounds : SlotData.Bounds + Result.Bounds;
		SlotData.BoundsSampleStep = Result.SampleStep;
		SlotData.bBoundsPending = Result.SampleStep > 1;

		const bool bDirty = false;
		SequenceSlots.UpdateTrack(SlotIndex, SlotData, bDirty);
		if (Result.SampleStep <= 1u)
		{
			SequenceBoundsCache.Add(FAnimSequenceBoundsCacheKey{ Result.Sequence.Get(), Sequences[SlotIndex].RootMotionMode }, SlotData.Bounds);
		}
		bAppliedAnyResult = true;
	}

	if (bAppliedAnyResult)
	{
		MarkSequenceDataChanged();
	}
}

bool UAnimSequenceTransformProviderDataInstance::BuildSequenceSlotBounds()
{
	const FBoxSphereBounds PreviousBounds = SequenceBoundsUnion;

	SequenceBoundsUnion = BoundsQuality == EAnimSequenceBoundsQuality::Conservative
		? GetProvisionalBoundsSeed()
		: FBoxSphereBounds(ForceInit);

	bool bHasBounds = SequenceBoundsUnion.SphereRadius > 0.0f;
	SequenceSlots.EnumerateActiveTracks([this, &bHasBounds](int32 SlotIndex)
	{
		const FAnimSequenceSlotData& SlotData = SequenceSlots.GetData(SlotIndex);
		const FBoxSphereBounds SlotBounds = SlotData.Bounds.SphereRadius > 0.0f
			? SlotData.Bounds
			: GetProvisionalBoundsSeed();
		SequenceBoundsUnion = bHasBounds ? SequenceBoundsUnion + SlotBounds : SlotBounds;
		bHasBounds |= SlotBounds.SphereRadius > 0.0f;
	});

	return !SequenceBoundsUnion.Origin.Equals(PreviousBounds.Origin)
		|| !SequenceBoundsUnion.BoxExtent.Equals(PreviousBounds.BoxExtent)
		|| !FMath::IsNearlyEqual(SequenceBoundsUnion.SphereRadius, PreviousBounds.SphereRadius);
}

void UAnimSequenceTransformProviderDataInstance::MarkSequenceDataChanged()
{
	if (BuildSequenceSlotBounds())
	{
		MarkOwnerBoundsDirty();
	}

	MarkOwnerRenderStateDirty();
}

bool UAnimSequenceTransformProviderDataInstance::ShouldUseGpuBoundsRefinement() const
{
	return GetComputeBoundsMode() == EAnimSequenceBoundsComputeMode::GPU;
}

void UAnimSequenceTransformProviderDataInstance::SetBoundsPendingState(
	FAnimSequenceSlotData& SlotData,
	bool bNeedsRefinement,
	bool bForceNewGeneration)
{
	const bool bShouldBePending = bNeedsRefinement && ShouldUseGpuBoundsRefinement();
	if (!bShouldBePending)
	{
		SlotData.bBoundsPending = false;
		SlotData.BoundsGeneration = 0;
		return;
	}

	if (bForceNewGeneration || !SlotData.bBoundsPending || SlotData.BoundsGeneration == 0)
	{
		SlotData.BoundsGeneration = NextBoundsGeneration++;
	}
	SlotData.bBoundsPending = true;
}

FBoxSphereBounds UAnimSequenceTransformProviderDataInstance::GetProvisionalBoundsSeed() const
{
	if (ParentProvider && ParentProvider->CachedData.ConservativeBounds.SphereRadius > 0.0f)
	{
		return ParentProvider->CachedData.ConservativeBounds;
	}

	return SkinnedAsset ? SkinnedAsset->GetBounds() : FBoxSphereBounds(ForceInit);
}

bool UAnimSequenceTransformProviderDataInstance::ResolveSequenceBounds(
	UAnimSequence* Sequence,
	EAnimSequenceRootMotionMode RootMotionMode,
	FBoxSphereBounds& OutBounds,
	bool& bOutRequestRefinement)
{
	check(IsInGameThread());
	const bool bGpuMode = ShouldUseGpuBoundsRefinement();
	bOutRequestRefinement = false;

	if (const FBoxSphereBounds* CachedBounds = SequenceBoundsCache.Find(FAnimSequenceBoundsCacheKey{ Sequence, RootMotionMode }))
	{
		OutBounds = *CachedBounds;
		return true;
	}

	if (!bGpuMode && BuildSequenceBounds(Sequence, RootMotionMode, OutBounds))
	{
		return true;
	}

	OutBounds = GetProvisionalBoundsSeed();
	if (OutBounds.SphereRadius <= 0.0f)
	{
		UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: no bounds seed available for instance '%ls'.", *GetPathName());
		return false;
	}

	// CPU mode has no pass to resolve a pending fit, so a failed sweep keeps the conservative seed.
	bOutRequestRefinement = bGpuMode;
	return true;
}

bool UAnimSequenceTransformProviderDataInstance::BuildSequenceBounds(UAnimSequence* Sequence, EAnimSequenceRootMotionMode RootMotionMode, FBoxSphereBounds& OutBounds)
{
	check(IsInGameThread());
	if (!Sequence || !SkinnedAsset)
	{
		return false;
	}

	const FAnimSequenceBoundsCacheKey Key(Sequence, RootMotionMode);
	if (const FBoxSphereBounds* CachedBounds = SequenceBoundsCache.Find(Key))
	{
		OutBounds = *CachedBounds;
		return true;
	}

	FAnimSequenceBoundsSweepSettings Settings;
	Settings.TargetSampleRate = 0.0f;
	Settings.RootMotionMode = RootMotionMode;
	if (!::BuildAnimSequencePhysicsBounds(*Sequence, *SkinnedAsset, Settings, OutBounds))
	{
		return false;
	}

	SequenceBoundsCache.Add(Key, OutBounds);
	return true;
}

void UAnimSequenceTransformProviderDataInstance::MarkOwnerBoundsDirty()
{
	if (!CachedOwnerComponent)
	{
		CachedOwnerComponent = GetTypedOuter<UInstancedSkinnedMeshComponent>();
	}

	if (CachedOwnerComponent)
	{
		CachedOwnerComponent->MarkAnimationBoundsDirty();
	}
}

void UAnimSequenceTransformProviderDataInstance::InitLayerPools(bool bMarkDirty)
{
	const int32 NumLayers = Layers.Num();
	check(NumLayers >= 1);

	TrackPools.Reserve(NumLayers);

	while (TrackPools.Num() < NumLayers)
	{
		FAnimSequenceTrackPool& Pool = TrackPools.Emplace_GetRef();

		if (TrackPools.Num() > 1)
		{
			Pool.InitFrom(TrackPools[0], [](int32) { return FAnimSequenceTrackPackedData{}; });
		}
	}

	while (TrackPools.Num() > NumLayers)
	{
		TrackPools.Pop();
	}

	bTrackPoolsDirty = true;
	BuildBlendSpaceCaches();

	// Create, recreate, or destroy playback tracker based on parent setting.
	if (bEnableBlendTracking)
	{
		PlaybackTracker = MakePimpl<FPlaybackTracker>(Layers.Num());
	}
	else
	{
		PlaybackTracker.Reset();
	}

	if (bMarkDirty)
	{
		MarkOwnerRenderStateDirty();
	}
}

bool UAnimSequenceTransformProviderDataInstance::IsValidTrackAndLayer(int32 TrackIndex, int32 LayerIndex) const
{
	return TrackPools.IsValidIndex(LayerIndex) && TrackPools[LayerIndex].IsActiveIndex(TrackIndex);
}

bool UAnimSequenceTransformProviderDataInstance::IsAdditiveCompatible(int32 LayerIndex, const UAnimationAsset* Animation) const
{
	if (!Layers.IsValidIndex(LayerIndex) || !Animation)
	{
		return false;
	}

	const bool bAdditiveLayer = Layers[LayerIndex].BlendMode == EAnimSequenceTransformProviderLayerBlendMode::Additive;
	return Animation->IsValidAdditive() == bAdditiveLayer;
}

void UAnimSequenceTransformProviderDataInstance::BuildBlendSpaceCaches()
{
	BlendSpaceCaches.SetNum(BlendSpaces.Num());

	for (int32 BlendSpaceIndex = 0; BlendSpaceIndex < BlendSpaces.Num(); BlendSpaceIndex++)
	{
		FBlendSpaceCache& Cache = BlendSpaceCaches[BlendSpaceIndex];
		Cache.bValid = false;
		Cache.SampleToSequenceIndex.Reset();

		const UBlendSpace* BlendSpace = BlendSpaces[BlendSpaceIndex].BlendSpace;
		if (!BlendSpace)
		{
			continue;
		}

		const TArray<FBlendSample>& Samples = BlendSpace->GetBlendSamples();
		Cache.SampleToSequenceIndex.SetNum(Samples.Num());

		int32 NumSamplesFound = 0;

		for (int32 SampleIndex = 0; SampleIndex < Samples.Num(); SampleIndex++)
		{
			const UAnimSequence* SampleSequence = Cast<UAnimSequence>(Samples[SampleIndex].Animation);
			Cache.SampleToSequenceIndex[SampleIndex] = INDEX_NONE;

			if (SampleSequence)
			{
				// Blend spaces may only bind declared entries; user entries can be released underneath them.
				for (int32 SequenceIndex = 0; SequenceIndex < Sequences.Num(); SequenceIndex++)
				{
					if (!SequenceSlots.IsActiveIndex(SequenceIndex) || SequenceSlots.GetData(SequenceIndex).bUserAllocated)
					{
						continue;
					}

					if (Sequences[SequenceIndex].Sequence == SampleSequence)
					{
						// Samples pack the index into 16 bits, so anything beyond that cannot be addressed.
						if (SequenceIndex > FAnimSequenceTrackPackedData::MaxBlendSpaceSampleSequenceIndex)
						{
							UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: blend space '%ls' sample resolves to sequence %d which exceeds the %d packed sample limit.",
								*BlendSpace->GetPathName(), SequenceIndex, FAnimSequenceTrackPackedData::MaxBlendSpaceSampleSequenceIndex);
							break;
						}

						Cache.SampleToSequenceIndex[SampleIndex] = SequenceIndex;
						NumSamplesFound++;
						break;
					}
				}
			}
		}

		Cache.bValid = (NumSamplesFound == Samples.Num());
	}
}

void UAnimSequenceTransformProviderDataInstance::ResolveBlendSpaceSamples(FAnimSequenceTrackPackedData& Data) const
{
	const uint8 BlendSpaceIndex = Data.GetBlendSpaceIndex();

	if (!BlendSpaceCaches.IsValidIndex(BlendSpaceIndex) || !BlendSpaceCaches[BlendSpaceIndex].bValid)
	{
		Data.SetNumSamples(0);
		return;
	}

	const FBlendSpaceCache& Cache = BlendSpaceCaches[BlendSpaceIndex];
	const UBlendSpace* BlendSpace = BlendSpaces.IsValidIndex(BlendSpaceIndex) ? BlendSpaces[BlendSpaceIndex].BlendSpace.Get() : nullptr;
	if (!BlendSpace)
	{
		Data.SetNumSamples(0);
		return;
	}

	const FVector2f Position = Data.GetBlendSpacePosition();
	TArray<FBlendSampleData> SampleResults;
	int32 TriangulationIndex = 0;
	BlendSpace->GetSamplesFromBlendInput(FVector(Position.X, Position.Y, 0.0f), SampleResults, TriangulationIndex, false);

	if (SampleResults.IsEmpty())
	{
		Data.SetNumSamples(0);
		return;
	}

	const int32 NumSamples = FMath::Min(SampleResults.Num(), 3);
	Data.SetNumSamples(NumSamples);

	for (int32 SampleIndex = 0; SampleIndex < NumSamples; SampleIndex++)
	{
		const FBlendSampleData& Sample = SampleResults[SampleIndex];
		const int32 BlendSampleIndex = Sample.SampleDataIndex;

		uint16 SequenceIndex = 0;
		if (Cache.SampleToSequenceIndex.IsValidIndex(BlendSampleIndex))
		{
			SequenceIndex = Cache.SampleToSequenceIndex[BlendSampleIndex];
		}

		Data.SetSampleData(SampleIndex, SequenceIndex, FFloat16(Sample.GetClampedWeight()));
	}
}

void UAnimSequenceTransformProviderDataInstance::SubmitChanges()
{
	check(RenderData);

	// SubmitChanges is called during the ISKM instance data update. Guard against multiple concurrent updates.
	UE::TScopeLock Lock(SubmitChangesMutex);

	check(TrackPools.Num() == Layers.Num());
	CompleteSequenceReleaseFence();

	if (bNeedsPostLoadInit)
	{
		const double WorldTime = GetWorldTime();

		for (FAnimSequenceTrackPool& Pool : TrackPools)
		{
			Pool.EnumerateActiveTracks([&](int32 TrackIndex)
			{
				Pool.GetData(TrackIndex).PostLoad(WorldTime);
				Pool.SetDirty(TrackIndex);
			});
		}

		bNeedsPostLoadInit = false;
	}

	bPendingRenderStateDirty = false;

	// Resolve blend space triangulation for dirty blend space tracks
	for (int32 LayerIndex = 0; LayerIndex < TrackPools.Num(); LayerIndex++)
	{
		FAnimSequenceTrackPool& Pool = TrackPools[LayerIndex];
		Pool.EnumerateActiveTracks([&](int32 TrackIndex)
		{
			if (Pool.IsDirtyIndex(TrackIndex))
			{
				FAnimSequenceTrackPackedData& Data = Pool.GetData(TrackIndex);
				if (Data.IsBlendSpace())
				{
					ResolveBlendSpaceSamples(Data);
				}
			}
		});
	}

	const int32 NumLayers = Layers.Num();

	bool bAnyDirty = bTrackPoolsDirty || SequenceSlots.GetNumDirtyTracks() > 0;
	for (const FAnimSequenceTrackPool& Pool : TrackPools)
	{
		bAnyDirty |= Pool.GetNumDirtyTracks() > 0;
	}

	if (bAnyDirty)
	{
		FAnimSequenceSlotPool::FPatch SlotPatch = SequenceSlots.Finalize();

		TArray<FAnimSequenceTransformProviderRenderSequence> SlotEntries;
		SlotEntries.Reserve(SlotPatch.ActivateOps.Num());

		for (FAnimSequenceSlotPool::FPatch::FActivateOp& Op : SlotPatch.ActivateOps)
		{
			const FAnimSequenceTransformProviderSequence& Source = Sequences[Op.Index];
			const FAnimSequenceSlotData& SlotData = SequenceSlots.GetData(Op.Index);

			FAnimSequenceTransformProviderRenderSequence& Entry = SlotEntries.AddDefaulted_GetRef();
			Entry.Sequence = Source.Sequence;
			Entry.PlayRate = Source.PlayRate;
			Entry.Position = Source.Position;
			Entry.RootMotionMode = Source.RootMotionMode;
			Entry.Bounds = SlotData.Bounds;
			Entry.bBoundsPending = SlotData.bBoundsPending;
			Entry.BoundsGeneration = SlotData.BoundsGeneration;
			Entry.BoundsRevision = BoundsRevision;
			Entry.BoundsQuality = BoundsQuality;
		}

		TArray<FAnimSequenceTrackPool::FPatch> Patches;
		Patches.SetNumZeroed(NumLayers);

		TArray<FAnimSequenceTransformProviderRenderLayer> PatchLayers;
		PatchLayers.SetNum(NumLayers);

		for (int32 LayerIndex = 0; LayerIndex < NumLayers; LayerIndex++)
		{
			Patches[LayerIndex] = TrackPools[LayerIndex].Finalize([](FAnimSequenceTrackPackedData& Data)
			{
				Data.ResetPatchFlags();
			});

			PatchLayers[LayerIndex].Layer  = Layers[LayerIndex];
			PatchLayers[LayerIndex].Weight = Layers[LayerIndex].Weight;
		}

		bTrackPoolsDirty = false;

		ENQUEUE_RENDER_COMMAND(AnimSequenceDataInstanceSubmit)(
			[
				  &RenderData  = *RenderData
				, SlotPatch    = MoveTemp(SlotPatch)
				, SlotEntries  = MoveTemp(SlotEntries)
				, Patches      = MoveTemp(Patches)
				, InLayers     = MoveTemp(PatchLayers)
				, WorldTime    = GetWorldTime()
			](FRHICommandList&) mutable
		{
			RenderData.PatchSequenceSlots(SlotPatch, SlotEntries);
			RenderData.Patch(MoveTemp(Patches), MoveTemp(InLayers), WorldTime);
		});

		SignalSequenceReleaseFence();
	}
}

void UAnimSequenceTransformProviderDataInstance::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
	Ar.UsingCustomVersion(FUE5MainStreamObjectVersion::GUID);
	Super::Serialize(Ar);

	if (Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) >= FFortniteMainBranchObjectVersion::AnimSequenceTransformProviderLayers)
	{
		int32 NumLayers = TrackPools.Num();
		Ar << NumLayers;

		if (Ar.IsLoading())
		{
			TrackPools.SetNum(NumLayers);
		}

		for (int32 LayerIndex = 0; LayerIndex < NumLayers; LayerIndex++)
		{
			TrackPools[LayerIndex].Serialize(Ar);
		}
	}
	else
	{
		FAnimSequenceTrackPool LegacyPool;
		LegacyPool.Serialize(Ar);

		TrackPools.SetNum(1);
		TrackPools[0] = MoveTemp(LegacyPool);
	}

	if (Ar.CustomVer(FUE5MainStreamObjectVersion::GUID) >= FUE5MainStreamObjectVersion::AnimSequenceTransformProviderSequenceSlots)
	{
		SequenceSlots.Serialize(Ar);

		// Persisted so a reused generation can never make a stale readback look current.
		Ar << NextBoundsGeneration;
	}
	else if (Ar.IsLoading())
	{
		SequenceSlots.Empty();
		for (int32 SequenceIndex = 0; SequenceIndex < Sequences.Num(); ++SequenceIndex)
		{
			// Bounds are seeded in PostLoad, once the mesh and parent have finished loading.
			FAnimSequenceSlotData SlotData;
			SlotData.bUserAllocated = false;
			SequenceSlots.AllocateTrack(SlotData);
		}
	}
	else
	{
		checkf(false, TEXT("AnimSequenceTransformProvider: cannot save an instance below the sequence slot version."));
	}

	if (Ar.IsLoading())
	{
		InitLayerPools(false);
		BuildSequenceSlotBounds();
		bNeedsPostLoadInit = true;
	}
}

void UAnimSequenceTransformProviderDataInstance::PostLoad()
{
	const TArray<FAnimSequenceTransformProviderSequence> SerializedSequences = Sequences;
	Super::PostLoad();

	Sequences = SerializedSequences;

	if (SkinnedAsset)
	{
		SkinnedAsset->ConditionalPostLoad();
	}

	if (ParentProvider)
	{
		// Cooked bounds live on the parent, so it has to finish loading before they can be read.
		ParentProvider->ConditionalPostLoad();

		// The parent owns its declarations outright and may have changed while this instance was on
		// disk, so rebuild from it rather than trusting the serialized copy. User entries survive and
		// are remapped when a parent declaration now occupies their index.
		SetParentProvider(ParentProvider);
	}

	RefreshLoadedSequenceBounds();
}

void UAnimSequenceTransformProviderDataInstance::RefreshLoadedSequenceBounds()
{
	const FBoxSphereBounds ProvisionalBounds = GetProvisionalBoundsSeed();
	const bool bGpuMode = ShouldUseGpuBoundsRefinement();

	SequenceSlots.EnumerateActiveTracks([this, &ProvisionalBounds, bGpuMode](int32 SequenceIndex)
	{
		FAnimSequenceSlotData SlotData = SequenceSlots.GetData(SequenceIndex);
		bool bNeedsRefinement = false;

		const bool bHasCookedBounds = !SlotData.bUserAllocated
			&& ParentProvider
			&& ParentProvider->CachedData.SequenceBounds.IsValidIndex(SequenceIndex)
			&& ParentProvider->CachedData.SequenceBounds[SequenceIndex].SphereRadius > 0.0f;

		if (bHasCookedBounds)
		{
			SlotData.Bounds = ParentProvider->CachedData.SequenceBounds[SequenceIndex];
			SlotData.BoundsSampleStep = 1;
		}
		else
		{
			// Only the GPU path refines after the fact. CPU mode has to produce the fit inline or fall
			// back to the conservative seed, otherwise the pending flag would never be resolved.
			FBoxSphereBounds SweptBounds;
			const bool bBuiltInline = !bGpuMode &&
				Sequences.IsValidIndex(SequenceIndex) &&
				BuildSequenceBounds(Sequences[SequenceIndex].Sequence, Sequences[SequenceIndex].RootMotionMode, SweptBounds);

			SlotData.Bounds = bBuiltInline ? SweptBounds : ProvisionalBounds;
			SlotData.BoundsSampleStep = bBuiltInline ? 1 : 0;
			bNeedsRefinement = !bBuiltInline;
		}

		const bool bForceNewGeneration = false;
		SetBoundsPendingState(SlotData, bNeedsRefinement, bForceNewGeneration);
		SequenceSlots.UpdateTrack(SequenceIndex, SlotData);
	});

	BuildSequenceSlotBounds();
}

///////////////////////////////////////////////////////////////////////////////////////////////////

void UAnimSequenceTransformProviderDataInstance::SetLayerWeight(int32 TrackIndex, int32 LayerIndex, float Weight)
{
	if (!IsValidTrackAndLayer(TrackIndex, LayerIndex))
	{
		return;
	}

	TrackPools[LayerIndex].GetData(TrackIndex).SetLayerWeight(FMath::Clamp(Weight, 0.0f, 1.0f));
	TrackPools[LayerIndex].SetDirty(TrackIndex);
	MarkOwnerRenderStateDirty();
}

float UAnimSequenceTransformProviderDataInstance::GetLayerWeight(int32 TrackIndex, int32 LayerIndex) const
{
	if (!IsValidTrackAndLayer(TrackIndex, LayerIndex))
	{
		return 1.0f;
	}

	return TrackPools[LayerIndex].GetData(TrackIndex).GetLayerWeight();
}

///////////////////////////////////////////////////////////////////////////////////////////////////

bool UAnimSequenceTransformProviderDataInstance::IsValidSequenceInput(const UAnimSequence* Sequence, const FBoxSphereBounds& Bounds) const
{
	if (!IsValid(Sequence) || Bounds.ContainsNaN() || Bounds.SphereRadius <= 0.0f)
	{
		return false;
	}

	const USkeleton* SourceSkeleton = Sequence->GetSkeleton();
	const USkeleton* TargetSkeleton = SkinnedAsset ? SkinnedAsset->GetSkeleton() : nullptr;
	if (!SourceSkeleton || !TargetSkeleton || (SourceSkeleton != TargetSkeleton && !UE::Anim::FSkeletonRemappingRegistry::Get().GetRemapping(SourceSkeleton, TargetSkeleton).IsValid()))
	{
		UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: rejected sequence '%ls' due to incompatible skeletons (source '%ls', target '%ls').",
			*Sequence->GetPathName(),
			SourceSkeleton ? *SourceSkeleton->GetPathName() : TEXT("None"),
			TargetSkeleton ? *TargetSkeleton->GetPathName() : TEXT("None"));
		return false;
	}

	return true;
}

int32 UAnimSequenceTransformProviderDataInstance::AllocateSequence(const FAnimSequenceTransformProviderSequence& Sequence)
{
	UAnimSequence* SequenceAsset = Sequence.Sequence;
	FBoxSphereBounds EffectiveBounds;
	bool bBoundsPending = true;
	if (!ResolveSequenceBounds(SequenceAsset, Sequence.RootMotionMode, EffectiveBounds, bBoundsPending)
		|| !IsValidSequenceInput(SequenceAsset, EffectiveBounds))
	{
		return INDEX_NONE;
	}

	FAnimSequenceSlotData SlotData;
	SlotData.Bounds = EffectiveBounds;
	SlotData.BoundsSampleStep = 0;
	SlotData.bUserAllocated = true;

	const int32 SlotIndex = SequenceSlots.AllocateTrack(SlotData);

	if (SlotIndex > FAnimSequenceTrackPackedData::MaxSequenceIndex)
	{
		UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: sequence slot %d exceeds the %d packed track limit on instance '%ls'.",
			SlotIndex, FAnimSequenceTrackPackedData::MaxSequenceIndex, *GetPathName());
		SequenceSlots.DeallocateTrack(SlotIndex);
		return INDEX_NONE;
	}

	const bool bNeedsRefinement = bBoundsPending;
	const bool bForceNewGeneration = true;
	SetBoundsPendingState(SlotData, bNeedsRefinement, bForceNewGeneration);
	verify(SequenceSlots.UpdateTrack(SlotIndex, SlotData));

	if (Sequences.Num() <= SlotIndex)
	{
		Sequences.SetNum(SlotIndex + 1);
	}

	Sequences[SlotIndex] = Sequence;

	MarkSequenceDataChanged();
	return SlotIndex;
}

bool UAnimSequenceTransformProviderDataInstance::SetSequence(
	int32 SlotIndex,
	const FAnimSequenceTransformProviderSequence& Sequence)
{
	UAnimSequence* SequenceAsset = Sequence.Sequence;
	FBoxSphereBounds EffectiveBounds;
	bool bBoundsPending = true;
	if (!IsSequenceSlotActive(SlotIndex) ||
		!SequenceSlots.GetData(SlotIndex).bUserAllocated ||
		!ResolveSequenceBounds(SequenceAsset, Sequence.RootMotionMode, EffectiveBounds, bBoundsPending) ||
		!IsValidSequenceInput(SequenceAsset, EffectiveBounds))
	{
		return false;
	}

	QueueSequenceRelease(SlotIndex);

	FAnimSequenceSlotData SlotData;
	SlotData.Bounds = EffectiveBounds;
	SlotData.BoundsSampleStep = 0;
	SlotData.bUserAllocated = true;
	const bool bNeedsRefinement = bBoundsPending;
	const bool bForceNewGeneration = true;
	SetBoundsPendingState(SlotData, bNeedsRefinement, bForceNewGeneration);

	Sequences[SlotIndex] = Sequence;
	SequenceSlots.UpdateTrack(SlotIndex, SlotData);

	MarkSequenceDataChanged();
	return true;
}

bool UAnimSequenceTransformProviderDataInstance::DeallocateSequence(int32 SlotIndex)
{
	if (!IsSequenceSlotActive(SlotIndex) || !SequenceSlots.GetData(SlotIndex).bUserAllocated)
	{
		return false;
	}

#if !UE_BUILD_SHIPPING
	for (int32 LayerIndex = 0; LayerIndex < TrackPools.Num(); ++LayerIndex)
	{
		const FAnimSequenceTrackPool& Pool = TrackPools[LayerIndex];
		for (int32 TrackIndex = 0; TrackIndex < Pool.GetNumTracks(); ++TrackIndex)
		{
			if (Pool.IsActiveIndex(TrackIndex))
			{
				ensureMsgf(Pool.GetData(TrackIndex).GetSequenceIndex() != SlotIndex,
					TEXT("ASTP: sequence slot %d released while set on track %d layer %d"), SlotIndex, TrackIndex, LayerIndex);
			}
		}
	}
#endif

	QueueSequenceRelease(SlotIndex);
	Sequences[SlotIndex] = FAnimSequenceTransformProviderSequence();
	SequenceSlots.DeallocateTrack(SlotIndex);

	MarkSequenceDataChanged();
	return true;
}

void UAnimSequenceTransformProviderDataInstance::QueueSequenceRelease(int32 SlotIndex)
{
	if (UAnimSequence* OutgoingSequence = Sequences[SlotIndex].Sequence)
	{
		PendingSequenceReleases.Add(OutgoingSequence);
	}
}

void UAnimSequenceTransformProviderDataInstance::SignalSequenceReleaseFence()
{
	if (PendingSequenceReleases.Num() > 0)
	{
		// Only the entries queued so far are released by the command enqueued above. Entries
		// queued later must wait for a subsequent signal and fence.
		FencedReleaseCount = PendingSequenceReleases.Num();
		SequenceReleaseFence.BeginFence();
	}
}

void UAnimSequenceTransformProviderDataInstance::CompleteSequenceReleaseFence()
{
	if (SequenceReleaseFence.IsFenceComplete() && FencedReleaseCount > 0)
	{
		PendingSequenceReleases.RemoveAt(0, FencedReleaseCount);
		FencedReleaseCount = 0;
	}
}

int32 UAnimSequenceTransformProviderDataInstance::AllocateTrack()
{
	check(!TrackPools.IsEmpty());
	FAnimSequenceTrackPackedData DefaultData{};
	const int32 TrackIndex = TrackPools[0].AllocateTrack(DefaultData);

	if (TrackIndex != INDEX_NONE)
	{
		for (int32 LayerIndex = 1; LayerIndex < TrackPools.Num(); LayerIndex++)
		{
			TrackPools[LayerIndex].AllocateTrackAt(TrackIndex, DefaultData);
		}
		MarkOwnerRenderStateDirty();
	}

	return TrackIndex;
}

bool UAnimSequenceTransformProviderDataInstance::DeallocateTrack(int32 TrackIndex)
{
	bool bDeallocated = false;

	for (FAnimSequenceTrackPool& Pool : TrackPools)
	{
		bDeallocated |= Pool.DeallocateTrack(TrackIndex);
	}

	if (bDeallocated)
	{
		MarkOwnerRenderStateDirty();
	}

	return bDeallocated;
}

bool UAnimSequenceTransformProviderDataInstance::SetAutoPlayData(int32 TrackIndex, int32 LayerIndex, const FAnimSequenceTrackAutoPlayData& Data)
{
	if (!TrackPools.IsValidIndex(LayerIndex) ||
		!IsSequenceValid(Data.SequenceIndex) ||
		!IsAdditiveCompatible(LayerIndex, Sequences[Data.SequenceIndex].Sequence))
	{
		return false;
	}

	FAnimSequenceTrackPool& Pool = TrackPools[LayerIndex];

	if (Pool.IsActiveIndex(TrackIndex))
	{
		if (PlaybackTracker)
		{
			PlaybackTracker->SetSourceData(TrackIndex, LayerIndex, Pool.GetData(TrackIndex), Data.BlendTime, GetWorldTime());
		}

		if (Pool.UpdateTrack(TrackIndex, FAnimSequenceTrackPackedData::Pack(Data, GetWorldTime())))
		{
			MarkOwnerRenderStateDirty();
			return true;
		}
	}

	return false;
}

bool UAnimSequenceTransformProviderDataInstance::SetManualData(int32 TrackIndex, int32 LayerIndex, const FAnimSequenceTrackManualData& Data)
{
	if (!TrackPools.IsValidIndex(LayerIndex) ||
		!IsSequenceValid(Data.SequenceIndex) ||
		!IsAdditiveCompatible(LayerIndex, Sequences[Data.SequenceIndex].Sequence))
	{
		return false;
	}

	FAnimSequenceTrackPool& Pool = TrackPools[LayerIndex];

	if (Pool.IsActiveIndex(TrackIndex))
	{
		if (PlaybackTracker)
		{
			PlaybackTracker->SetSourceData(TrackIndex, LayerIndex, Pool.GetData(TrackIndex), Data.BlendTime, GetWorldTime());
		}

		if (Pool.UpdateTrack(TrackIndex, FAnimSequenceTrackPackedData::Pack(Data, GetSequencePlayLength(Data.SequenceIndex))))
		{
			MarkOwnerRenderStateDirty();
			return true;
		}
	}

	return false;
}

bool UAnimSequenceTransformProviderDataInstance::SetPlayRate(int32 TrackIndex, int32 LayerIndex, float PlayRate)
{
	if (!IsValidTrackAndLayer(TrackIndex, LayerIndex))
	{
		return false;
	}

	FAnimSequenceTrackPackedData& Data = TrackPools[LayerIndex].GetData(TrackIndex);
	if (Data.IsAutoPlay() || Data.IsBlendSpace())
	{
		Data.SetPlayRate(PlayRate, GetWorldTime());
		TrackPools[LayerIndex].SetDirty(TrackIndex);
		MarkOwnerRenderStateDirty();
		return true;
	}

	return false;
}

float UAnimSequenceTransformProviderDataInstance::GetPlayRate(int32 TrackIndex, int32 LayerIndex) const
{
	if (IsValidTrackAndLayer(TrackIndex, LayerIndex))
	{
		return TrackPools[LayerIndex].GetData(TrackIndex).GetPlayRate();
	}

	return 1.0f;
}

void UAnimSequenceTransformProviderDataInstance::DirtyTrackLayer(int32 TrackIndex, int32 LayerIndex)
{
	if (!IsValidTrackAndLayer(TrackIndex, LayerIndex))
	{
		return;
	}

	TrackPools[LayerIndex].SetDirty(TrackIndex);
	MarkOwnerRenderStateDirty();
}

bool UAnimSequenceTransformProviderDataInstance::SetLoopMode(int32 TrackIndex, int32 LayerIndex, EAnimSequenceTrackLoopMode LoopMode)
{
	if (!IsValidTrackAndLayer(TrackIndex, LayerIndex))
	{
		return false;
	}

	TrackPools[LayerIndex].GetData(TrackIndex).SetLoopMode(LoopMode);
	TrackPools[LayerIndex].SetDirty(TrackIndex);
	MarkOwnerRenderStateDirty();
	return true;
}

EAnimSequenceTrackLoopMode UAnimSequenceTransformProviderDataInstance::GetLoopMode(int32 TrackIndex, int32 LayerIndex) const
{
	if (IsValidTrackAndLayer(TrackIndex, LayerIndex))
	{
		return TrackPools[LayerIndex].GetData(TrackIndex).GetLoopMode();
	}

	return EAnimSequenceTrackLoopMode::Loop;
}

int32 UAnimSequenceTransformProviderDataInstance::GetSequenceIndex(int32 TrackIndex, int32 LayerIndex) const
{
	if (IsValidTrackAndLayer(TrackIndex, LayerIndex))
	{
		return TrackPools[LayerIndex].GetData(TrackIndex).GetSequenceIndex();
	}

	return INDEX_NONE;
}

EAnimSequenceTrackMode UAnimSequenceTransformProviderDataInstance::GetTrackMode(int32 TrackIndex, int32 LayerIndex) const
{
	if (!IsValidTrackAndLayer(TrackIndex, LayerIndex))
	{
		return EAnimSequenceTrackMode::Manual;
	}

	const FAnimSequenceTrackPackedData& Data = TrackPools[LayerIndex].GetData(TrackIndex);

	if (Data.IsBlendSpace())
	{
		return EAnimSequenceTrackMode::BlendSpace;
	}
	if (Data.IsAutoPlay())
	{
		return EAnimSequenceTrackMode::AutoPlay;
	}
	return EAnimSequenceTrackMode::Manual;
}

FAnimSequenceTrackPosition UAnimSequenceTransformProviderDataInstance::GetPosition(int32 TrackIndex, int32 LayerIndex) const
{
	if (!IsValidTrackAndLayer(TrackIndex, LayerIndex))
	{
		return {};
	}

	if (PlaybackTracker)
	{
		return PlaybackTracker->GetPosition(TrackIndex, LayerIndex, TrackPools[LayerIndex].GetData(TrackIndex), GetWorldTime(), Sequences);
	}

	// No tracker. Return position with Source = Target and no blend info.
	FAnimSequenceTrackPosition Result;
	const FAnimSequenceTrackPackedData& Data = TrackPools[LayerIndex].GetData(TrackIndex);

	if (Data.IsBlendSpace())
	{
		// Blend space has no single sequence — return raw time.
		Result.TargetPosition = static_cast<float>(Data.GetTimePosition(GetWorldTime()));
	}
	else
	{
		const int32 SeqIndex = Data.GetSequenceIndex();
		if (SeqIndex != INDEX_NONE && Sequences.IsValidIndex(SeqIndex))
		{
			Result.TargetPosition = FAnimSequenceTrackPackedData::WrapPosition(
				Data.GetLoopMode(),
				Data.GetTimePosition(GetWorldTime()),
				GetSequencePlayLength(SeqIndex));
		}
	}

	Result.SourcePosition = Result.TargetPosition;
	return Result;
}

bool UAnimSequenceTransformProviderDataInstance::SetBlendSpaceData(int32 TrackIndex, int32 LayerIndex, const FAnimSequenceTrackBlendSpaceData& InData)
{
	if (!IsValidTrackAndLayer(TrackIndex, LayerIndex))
	{
		return false;
	}

	const int32 BlendSpaceIndex = InData.BlendSpaceIndex;
	if (BlendSpaceIndex > FAnimSequenceTrackPackedData::MaxBlendSpaceIndex)
	{
		UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: blend space index %d exceeds the %d packed limit on instance '%ls'.",
			BlendSpaceIndex, FAnimSequenceTrackPackedData::MaxBlendSpaceIndex, *GetPathName());
		return false;
	}

	if (!BlendSpaces.IsValidIndex(BlendSpaceIndex) ||
		!BlendSpaceCaches.IsValidIndex(BlendSpaceIndex) ||
		!BlendSpaceCaches[BlendSpaceIndex].bValid ||
		 BlendSpaceCaches[BlendSpaceIndex].SampleToSequenceIndex.IsEmpty() ||
		!IsAdditiveCompatible(LayerIndex, BlendSpaces[BlendSpaceIndex].BlendSpace))
	{
		return false;
	}

	if (PlaybackTracker)
	{
		PlaybackTracker->SetSourceData(TrackIndex, LayerIndex, TrackPools[LayerIndex].GetData(TrackIndex), InData.BlendTime, GetWorldTime());
	}

	TrackPools[LayerIndex].UpdateTrack(TrackIndex, FAnimSequenceTrackPackedData::Pack(InData, GetWorldTime()));
	MarkOwnerRenderStateDirty();
	return true;
}

bool UAnimSequenceTransformProviderDataInstance::SetBlendSpacePosition(int32 TrackIndex, int32 LayerIndex, FVector2f Position)
{
	if (!IsValidTrackAndLayer(TrackIndex, LayerIndex))
	{
		return false;
	}

	FAnimSequenceTrackPackedData& Data = TrackPools[LayerIndex].GetData(TrackIndex);
	if (!Data.IsBlendSpace())
	{
		return false;
	}

	Data.SetBlendSpacePosition(Position);
	TrackPools[LayerIndex].SetDirty(TrackIndex);
	MarkOwnerRenderStateDirty();
	return true;
}

bool UAnimSequenceTransformProviderDataInstance::SetManualPosition(int32 TrackIndex, int32 LayerIndex, float Position)
{
	if (!IsValidTrackAndLayer(TrackIndex, LayerIndex))
	{
		return false;
	}

	FAnimSequenceTrackPackedData& Data = TrackPools[LayerIndex].GetData(TrackIndex);
	if (!Data.IsManual())
	{
		return false;
	}

	const int32 SeqIndex = Data.GetSequenceIndex();
	if (SeqIndex == INDEX_NONE || !Sequences.IsValidIndex(SeqIndex))
	{
		return false;
	}

	Data.SetManualPosition(FAnimSequenceTrackPackedData::WrapPosition(Data.GetLoopMode(), Position, GetSequencePlayLength(SeqIndex)));
	TrackPools[LayerIndex].SetDirty(TrackIndex);
	MarkOwnerRenderStateDirty();
	return true;
}

FVector2f UAnimSequenceTransformProviderDataInstance::GetBlendSpacePosition(int32 TrackIndex, int32 LayerIndex) const
{
	if (IsValidTrackAndLayer(TrackIndex, LayerIndex))
	{
		const FAnimSequenceTrackPackedData& PackedData = TrackPools[LayerIndex].GetData(TrackIndex);
		if (PackedData.IsBlendSpace())
		{
			return PackedData.GetBlendSpacePosition();
		}
	}

	return FVector2f::ZeroVector;
}

int32 UAnimSequenceTransformProviderDataInstance::GetBlendSpaceIndex(int32 TrackIndex, int32 LayerIndex) const
{
	if (!IsValidTrackAndLayer(TrackIndex, LayerIndex))
	{
		return INDEX_NONE;
	}

	const FAnimSequenceTrackPackedData& Data = TrackPools[LayerIndex].GetData(TrackIndex);
	if (!Data.IsBlendSpace())
	{
		return INDEX_NONE;
	}

	return TrackPools[LayerIndex].GetData(TrackIndex).GetBlendSpaceIndex();
}

#undef LOCTEXT_NAMESPACE

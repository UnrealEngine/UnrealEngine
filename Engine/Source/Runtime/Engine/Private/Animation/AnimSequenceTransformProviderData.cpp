// Copyright Epic Games, Inc. All Rights Reserved.

#include "Animation/AnimSequenceTransformProviderData.h"
#include "Skinning/AnimSequenceTransformProviderCommon.h"
#include "SkinningSceneExtensionProxy.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "GameFramework/Actor.h"
#include "Animation/SkeletonRemapping.h"
#include "Animation/SkeletonRemappingRegistry.h"
#include "Animation/AnimSequence.h"
#include "AnimSequenceBoundsSweep.h"
#include "Animation/Skeleton.h"
#include "Animation/BlendSpace.h"
#include "Animation/MirrorDataTable.h"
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

	constexpr uint32 MirrorPoseShift = BlendSpaceShift + BlendSpaceBits;
	constexpr uint32 MirrorPoseBits = 1;
	constexpr uint32 MirrorPoseMask = MakeBitMask(MirrorPoseBits);

	uint32 PackedBits;

	if (Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) >= FFortniteMainBranchObjectVersion::AnimSequenceTransformProviderLayers)
	{
		if (Ar.IsSaving())
		{
			PackedBits =
				(SequenceIndex & SequenceIndexMask)
				| ((LoopMode & LoopModeMask) << LoopModeShift)
				| ((bAutoPlay & AutoPlayMask) << AutoPlayShift)
				| ((bBlendSpace & BlendSpaceMask) << BlendSpaceShift)
				| ((bMirrorPose & MirrorPoseMask) << MirrorPoseShift);
		}

		Ar << PackedBits;

		if (Ar.IsLoading())
		{
			SequenceIndex = PackedBits & SequenceIndexMask;
			LoopMode = (PackedBits >> LoopModeShift) & LoopModeMask;
			bAutoPlay = (PackedBits >> AutoPlayShift) & AutoPlayMask;
			bBlendSpace = (PackedBits >> BlendSpaceShift) & BlendSpaceMask;
			bMirrorPose = (PackedBits >> MirrorPoseShift) & MirrorPoseMask;
			PatchFlags = static_cast<uint32>(EAnimSequenceTrackPatchFlags::All);
		}

		if (Ar.IsLoading() && bBlendSpace)
		{
			// Resolved samples are transient and rebuilt by SubmitChanges.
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
		bMirrorPose = 0;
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
		bPreviousPoseMirrored = false;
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

		if (EnumHasAnyFlags(Data.GetPatchFlags(), EAnimSequenceTrackPatchFlags::MirrorPose))
		{
			Source.SetPoseMirrored(Data.IsPoseMirrored());
			Target.SetPoseMirrored(Data.IsPoseMirrored());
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
	bPreviousPoseMirrored = Target.IsPoseMirrored();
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

TConstArrayView<FBoneIndexType> UE::AnimSequenceTransformProvider::GatherLODBones(
	const USkinnedAsset& SkinnedAsset,
	const FSkeletalMeshLODRenderData& LODRenderData,
	bool bIncludeSocketBones,
	const FAnimSequenceMirrorSnapshot& MirrorSnapshot,
	TArray<FBoneIndexType>& Scratch)
{
	const TConstArrayView<FBoneIndexType> RequiredBones = LODRenderData.RequiredBones;
	const USkeleton* Skeleton = SkinnedAsset.GetSkeleton();
	const bool bIncludeMirrorPartners = MirrorSnapshot.IsValid() && Skeleton;
	if (!bIncludeSocketBones && !bIncludeMirrorPartners)
	{
		return RequiredBones;
	}

	const FReferenceSkeleton& MeshRefSkeleton = SkinnedAsset.GetRefSkeleton();
	TBitArray<TInlineAllocator<32>> BoneMask(false, MeshRefSkeleton.GetNum());
	for (const FBoneIndexType BoneIndex : RequiredBones)
	{
		BoneMask[BoneIndex] = true;
	}

	// Required bones already include their parents, so walking up stops at the first bone that is present.
	TArray<FBoneIndexType, TInlineAllocator<64>> AddedBones;
	const auto AddBone = [&BoneMask, &AddedBones, &MeshRefSkeleton](int32 BoneIndex)
	{
		while (BoneIndex != INDEX_NONE && !BoneMask[BoneIndex])
		{
			BoneMask[BoneIndex] = true;
			AddedBones.Add(static_cast<FBoneIndexType>(BoneIndex));
			BoneIndex = MeshRefSkeleton.GetParentIndex(BoneIndex);
		}
	};

	if (bIncludeSocketBones)
	{
		TArray<FBoneIndexType> SocketBones;
		FSkinningSceneExtensionProxy::GetSocketBoneIndices(&SkinnedAsset, SocketBones);
		for (const FBoneIndexType BoneIndex : SocketBones)
		{
			AddBone(BoneIndex);
		}
	}

	if (bIncludeMirrorPartners)
	{
		// Mirroring a bone evaluates its partner's animation, so partners must be evaluated too.
		const FReferenceSkeleton& SkeletonRefSkeleton = Skeleton->GetReferenceSkeleton();
		const auto AddPartner = [&](FBoneIndexType BoneIndex)
		{
			const int32 PartnerMeshIndex = MirrorSnapshot.FindMirrorMeshBone(MeshRefSkeleton, SkeletonRefSkeleton, BoneIndex);
			if (PartnerMeshIndex != INDEX_NONE)
			{
				AddBone(PartnerMeshIndex);
			}
		};

		for (const FBoneIndexType BoneIndex : RequiredBones)
		{
			AddPartner(BoneIndex);
		}

		// Added bones grow while iterating so socket parents and partner chains also get partners.
		for (int32 AddedIndex = 0; AddedIndex < AddedBones.Num(); ++AddedIndex)
		{
			AddPartner(AddedBones[AddedIndex]);
		}
	}

	if (AddedBones.IsEmpty())
	{
		return RequiredBones;
	}

	Scratch.Reset(RequiredBones.Num() + AddedBones.Num());
	Scratch.Append(RequiredBones);
	Scratch.Append(AddedBones);
	Scratch.Sort();
	return Scratch;
}

void UE::AnimSequenceTransformProvider::GetRegisteredLODRange(
	const USkinnedAsset& SkinnedAsset,
	const FSkeletalMeshRenderData& RenderData,
	bool bIsNaniteMesh,
	int32& OutMinLODIndex,
	int32& OutEndLODIndex)
{
	OutMinLODIndex = bIsNaniteMesh ? 0 : SkinnedAsset.GetMinLodIdx();
	OutEndLODIndex = bIsNaniteMesh ? 1 : RenderData.LODRenderData.Num();
}

FAnimSequenceTransformProviderProxy::FAnimSequenceTransformProviderProxy(TConstArrayView<FAnimSequenceTransformProviderRenderSequence> InSequences, FInstancedSkinningSceneExtensionProxy* InSceneExtensionProxy, FAnimSequenceMirrorSnapshot&& InMirrorSnapshot, bool bInEnablePoseMirroring, EAnimSequenceBoundsQuality InBoundsQuality, UAnimSequenceTransformProviderDataInstance* InBoundsOwner)
	: Sequences(InSequences)
	, RenderData(new FAnimSequenceTransformProviderRenderData())
	, SceneExtensionProxy(InSceneExtensionProxy)
	, MirrorSnapshot(MoveTemp(InMirrorSnapshot))
	, bEnablePoseMirroring(bInEnablePoseMirroring)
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

FAnimSequenceTransformProviderProxy::FAnimSequenceTransformProviderProxy(TConstArrayView<FAnimSequenceTransformProviderRenderSequence> InSequences, FInstancedSkinningSceneExtensionProxy* InSceneExtensionProxy, FAnimSequenceTransformProviderRenderData& InRenderData, FAnimSequenceMirrorSnapshot&& InMirrorSnapshot, bool bInEnablePoseMirroring, EAnimSequenceBoundsQuality InBoundsQuality, UAnimSequenceTransformProviderDataInstance* InBoundsOwner)
	: Sequences(InSequences)
	, RenderData(&InRenderData)
	, SceneExtensionProxy(InSceneExtensionProxy)
	, MirrorSnapshot(MoveTemp(InMirrorSnapshot))
	, bEnablePoseMirroring(bInEnablePoseMirroring)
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
		Out.bMirrored = Entry.bMirrored;
		Out.Bounds = CachedData.SequenceBounds.IsValidIndex(SequenceIndex) ? CachedData.SequenceBounds[SequenceIndex] : FBoxSphereBounds(ForceInit);
		Out.BoundsRevision = BoundsRevision;
	}
	return Entries;
}

bool UAnimSequenceTransformProviderData::HasAnySequences() const
{
	return !Sequences.IsEmpty();
}

bool UAnimSequenceTransformProviderData::AreBlendSpaceMirrorsCompatible() const
{
	for (const FAnimSequenceTransformProviderBlendSpace& BlendSpaceEntry : BlendSpaces)
	{
		const UBlendSpace* BlendSpace = BlendSpaceEntry.BlendSpace;
		if (!BlendSpace)
		{
			continue;
		}

		for (const FBlendSample& Sample : BlendSpace->GetBlendSamples())
		{
			if (Sample.bMirror && (!MirrorDataTable || BlendSpace->GetMirrorDataTable() != MirrorDataTable))
			{
				return false;
			}
		}
	}

	return true;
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

bool UAnimSequenceTransformProviderData::IsValidFor(FInstancedSkinningSceneExtensionProxy* ExtensionProxy, const FAnimSequenceMirrorSnapshot& MirrorSnapshot) const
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

	if (!AreBlendSpaceMirrorsCompatible())
	{
		UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: provider '%ls' has mirrored Blend Space samples whose mirror table does not match the provider mirror table.", *GetPathName());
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
	// Checks the LOD range the renderer registers, with the same bone set it evaluates.
	const bool bIsNaniteMesh = MeshObject && MeshObject->IsNaniteMesh();
	int32 MinLODIndex = 0;
	int32 NumLODs = 0;
	UE::AnimSequenceTransformProvider::GetRegisteredLODRange(*SkinnedAsset, *RenderData, bIsNaniteMesh, MinLODIndex, NumLODs);
	const bool bIncludeSocketBones = ExtensionProxy->HasSocketsInBoneMap();

	FBoneLimitKey BoneLimitKey;
	BoneLimitKey.RenderData = RenderData;
	BoneLimitKey.MirrorSnapshotKey = MirrorSnapshot.Key;
	BoneLimitKey.MinLODIndex = MinLODIndex;
	BoneLimitKey.NumLODs = NumLODs;
	BoneLimitKey.MaxBonesPerGroup = MaxBonesPerGroup;
	for (int32 LODIndex = MinLODIndex; LODIndex < NumLODs; ++LODIndex)
	{
		BoneLimitKey.LODBoneCountHash = HashCombineFast(BoneLimitKey.LODBoneCountHash, uint32(RenderData->LODRenderData[LODIndex].RequiredBones.Num()));
	}

	// Socket bones can change without touching the key inputs, so checks that include them are not cached.
	if (bIncludeSocketBones || BoneLimitKey != ValidatedBoneLimitKey)
	{
		TArray<FBoneIndexType> LODBonesScratch;
		for (int32 LODIndex = MinLODIndex; LODIndex < NumLODs; ++LODIndex)
		{
			const int32 NumLODBones = UE::AnimSequenceTransformProvider::GatherLODBones(*SkinnedAsset, RenderData->LODRenderData[LODIndex], bIncludeSocketBones, MirrorSnapshot, LODBonesScratch).Num();
			if (NumLODBones > MaxBonesPerGroup)
			{
				UE_LOGF(LogAnimation, Error, "AnimSequenceTransformProvider: SkinnedAsset '%ls' in provider '%ls' LOD %d evaluates %d bones including sockets and mirror partners, which exceeds the maximum of %d%ls.",
					*SkinnedAsset->GetPathName(), *GetPathName(), LODIndex, NumLODBones, MaxBonesPerGroup,
					bHasMeshSpaceLayer ? TEXT(" (reduced due to mesh-space rotation layer)") : TEXT(""));
				return false;
			}
		}

		if (!bIncludeSocketBones)
		{
			ValidatedBoneLimitKey = BoneLimitKey;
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

	return true;
}

FTransformProviderRenderProxy* UAnimSequenceTransformProviderData::CreateRenderProxy(FInstancedSkinningSceneExtensionProxy* SceneExtensionProxy) const
{
	FAnimSequenceMirrorSnapshot MirrorSnapshot = FAnimSequenceMirrorSnapshot::Build(MirrorDataTable, SceneExtensionProxy->GetSkinnedAsset());
	if (IsValidFor(SceneExtensionProxy, MirrorSnapshot))
	{
		return new FAnimSequenceTransformProviderProxy(BuildRenderSequences(), SceneExtensionProxy, MoveTemp(MirrorSnapshot), bEnablePoseMirroring, BoundsQuality, nullptr);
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
	TFunctionRef<void(UAnimSequenceTransformProviderData*)> Action,
	EPropertyChangeType::Type ChangeType)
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
	}

	// Rerunning construction scripts on every drag update hitches the editor, so wait for the committed change.
	if (ChangeType != EPropertyChangeType::Interactive)
	{
		RebuildDependencies(Providers);
	}
}

void UAnimSequenceTransformProviderData::RebuildDependencies(TConstArrayView<UAnimSequenceTransformProviderData*> Providers)
{
	if (FUObjectThreadContext::Get().IsRoutingPostLoad || IsRunningCookCommandlet())
	{
		return;
	}

	TSet<AActor*> ActorsToRebuild;
	TArray<UInstancedSkinnedMeshComponent*> ComponentsToRefresh;
	TSet<UAnimSequenceTransformProviderData*> ProviderSet(Providers);
	ForEachObjectOfClass(UInstancedSkinnedMeshComponent::StaticClass(), [&ProviderSet, &ActorsToRebuild, &ComponentsToRefresh](UObject* Object)
	{
		UInstancedSkinnedMeshComponent* Component = CastChecked<UInstancedSkinnedMeshComponent>(Object);
		if (!IsValid(Component) || Component->IsTemplate())
		{
			return;
		}

		UAnimSequenceTransformProviderData* TransformProvider = Cast<UAnimSequenceTransformProviderData>(Component->GetTransformProvider());
		const UAnimSequenceTransformProviderDataInstance* Instance = Cast<UAnimSequenceTransformProviderDataInstance>(TransformProvider);
		const bool bReferencesProvider = ProviderSet.Contains(TransformProvider)
			|| (Instance && ProviderSet.Contains(Instance->ParentProvider));
		if (!bReferencesProvider)
		{
			return;
		}

		AActor* Owner = Component->GetOwner();
		const UWorld* World = Owner ? Owner->GetWorld() : nullptr;
		if (Owner && World && World->WorldType == EWorldType::Editor)
		{
			ActorsToRebuild.Add(Owner);
		}
		else
		{
			ComponentsToRefresh.Add(Component);
		}
	});

	for (AActor* Actor : ActorsToRebuild)
	{
		if (IsValid(Actor) && !Actor->IsTemplate())
		{
			Actor->RerunConstructionScripts();
		}
	}

	for (UInstancedSkinnedMeshComponent* Component : ComponentsToRefresh)
	{
		if (IsValid(Component))
		{
			Component->MarkRenderStateDirty();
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
		[this](const UAnimSequenceTransformProviderData* Provider)
		{
			return Provider->GetLayerStack() == this && !Provider->IsA<UAnimSequenceTransformProviderDataInstance>();
		},
		[this](UAnimSequenceTransformProviderData* Provider)
		{
			Provider->Layers = Layers;
		},
		PropertyChangedEvent.ChangeType);
}

void UAnimSequenceTransformProviderSequenceList::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	// Update authored providers. Existing instances remain unchanged snapshots.
	UAnimSequenceTransformProviderData::ForEachReferencingProvider(
		[this](const UAnimSequenceTransformProviderData* Provider)
		{
			return Provider->SequenceList == this && !Provider->IsA<UAnimSequenceTransformProviderDataInstance>();
		},
		[this](UAnimSequenceTransformProviderData* Provider)
		{
			Provider->Sequences = Sequences;
		},
		PropertyChangedEvent.ChangeType);
}

void UAnimSequenceTransformProviderBlendSpaceList::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	UAnimSequenceTransformProviderData::ForEachReferencingProvider(
		[this](const UAnimSequenceTransformProviderData* Provider)
		{
			return Provider->BlendSpaceList == this && !Provider->IsA<UAnimSequenceTransformProviderDataInstance>();
		},
		[this](UAnimSequenceTransformProviderData* Provider)
		{
			Provider->BlendSpaces = BlendSpaces;
		},
		PropertyChangedEvent.ChangeType);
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
	// Shared assets author provider assets. Instances retain their serialized snapshots.
	const bool bIsInstance = IsA<UAnimSequenceTransformProviderDataInstance>();

	if (!bIsInstance && SequenceList)
	{
		SequenceList->ConditionalPostLoad();
		Sequences = SequenceList->GetSequences();
	}

	if (!bIsInstance && LayerStack)
	{
		LayerStack->ConditionalPostLoad();
		Layers = LayerStack->GetLayers();
	}

	if (!bIsInstance && BlendSpaceList)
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

	// Sync authored providers from shared assets. Instances are immutable snapshots of this data.
	const bool bIsInstance = IsA<UAnimSequenceTransformProviderDataInstance>();

	++BoundsRevision;

	if (!IsTemplate() && !FUObjectThreadContext::Get().IsRoutingPostLoad)
	{
		MarkPackageDirty();
	}

#if WITH_EDITORONLY_DATA
	if (!bIsInstance && SequenceList)
	{
		Sequences = SequenceList->GetSequences();
	}

	if (!bIsInstance && LayerStack)
	{
		Layers = LayerStack->GetLayers();
	}

	if (!bIsInstance && BlendSpaceList)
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

	if (bIsInstance)
	{
		FObjectCacheContextScope ObjectCacheScope;
		for (UInstancedSkinnedMeshComponent* Component : ObjectCacheScope.GetContext().GetInstancedSkinnedMeshComponents(this))
		{
			if (Component && IsValid(Component) && Component->GetTransformProvider() == this)
			{
				Component->MarkRenderStateDirty();
			}
		}
	}
	else if (PropertyChangedEvent.ChangeType != EPropertyChangeType::Interactive)
	{
		// Rerunning construction scripts on every drag update hitches the editor, so wait for the committed change.
		UAnimSequenceTransformProviderData* Provider = this;
		RebuildDependencies(MakeArrayView(&Provider, 1));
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

#if WITH_EDITORONLY_DATA
	const TArray<FAnimSequenceTransformProviderSequence>& EffectiveSequences = SequenceList ? SequenceList->GetSequences() : Sequences;
	const TArray<FAnimSequenceTransformProviderBlendSpace>& EffectiveBlendSpaces = BlendSpaceList ? BlendSpaceList->GetBlendSpaces() : BlendSpaces;
#else
	const TArray<FAnimSequenceTransformProviderSequence>& EffectiveSequences = Sequences;
	const TArray<FAnimSequenceTransformProviderBlendSpace>& EffectiveBlendSpaces = BlendSpaces;
#endif
	const bool bHasMirroredSequence = EffectiveSequences.ContainsByPredicate([](const FAnimSequenceTransformProviderSequence& Entry)
	{
		return Entry.bMirrored;
	});
	const FAnimSequenceMirrorSnapshot MirrorSnapshot = FAnimSequenceMirrorSnapshot::Build(MirrorDataTable, SkinnedAsset);

	if (!HasAnySequences())
	{
		Context.AddError(FText::Format(LOCTEXT("NoSequences",
			"AnimSequenceTransformProvider {0} has no sequences to play."),
			FText::FromString(GetPathName())
		));
		Result = EDataValidationResult::Invalid;
	}

	if (!SkinnedAsset)
	{
		Context.AddError(FText::Format(LOCTEXT("NoSkinnedAsset",
			"AnimSequenceTransformProvider {0} has no skinned asset."),
			FText::FromString(GetPathName())
		));
		Result = EDataValidationResult::Invalid;
	}

	if (MirrorDataTable && !bEnablePoseMirroring)
	{
		// Mirrored Blend Space samples require the table even when nothing binds to them yet.
		const bool bHasMirroredBlendSample = EffectiveBlendSpaces.ContainsByPredicate([](const FAnimSequenceTransformProviderBlendSpace& Entry)
		{
			return Entry.BlendSpace && Entry.BlendSpace->GetBlendSamples().ContainsByPredicate([](const FBlendSample& Sample)
			{
				return Sample.bMirror;
			});
		});

		if (!bHasMirroredSequence && !bHasMirroredBlendSample)
		{
			Context.AddWarning(FText::Format(LOCTEXT("UnusedMirrorDataTable",
				"AnimSequenceTransformProvider {0} assigns mirror data table {1}, but Enable Pose Mirroring is off and no sequence is mirrored. Clear the table to avoid building unused mirror data."),
				FText::FromString(GetPathName()),
				FText::FromString(MirrorDataTable->GetPathName())
			));
		}
	}

	if (bHasMirroredSequence && SkinnedAsset && !MirrorSnapshot.IsValid())
	{
		Context.AddWarning(FText::Format(LOCTEXT("UnresolvedMirrorDataTable",
			"AnimSequenceTransformProvider {0} has mirrored sequences, but no mirror data table resolves against skinned asset {1}. Those sequences play unmirrored."),
			FText::FromString(GetPathName()),
			FText::FromString(SkinnedAsset->GetPathName())
		));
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
			TArray<FBoneIndexType> LODBonesScratch;
			for (const FSkeletalMeshLODRenderData& LODData : RenderData->LODRenderData)
			{
				if (LODData.RequiredBones.Num() > MaxBonesPerGroup)
				{
					Context.AddError(FText::Format(LOCTEXT("TooManyBones",
						"AnimSequenceTransformProvider {0} skinned asset {1} LOD has {2} bones which exceeds the maximum of {3}.{4}"),
						FText::FromString(GetPathName()),
						FText::FromString(SkinnedAsset->GetPathName()),
						FText::AsNumber(LODData.RequiredBones.Num()),
						FText::AsNumber(MaxBonesPerGroup),
						bHasMeshSpaceLayer ? LOCTEXT("MeshSpaceNote", " Limit is reduced due to mesh-space rotation layer.") : FText::GetEmpty()
					));
					Result = EDataValidationResult::Invalid;
				}
				else if (MirrorSnapshot.IsValid())
				{
					const int32 NumLODBones = UE::AnimSequenceTransformProvider::GatherLODBones(*SkinnedAsset, LODData, false, MirrorSnapshot, LODBonesScratch).Num();
					if (NumLODBones > MaxBonesPerGroup)
					{
						Context.AddError(FText::Format(LOCTEXT("TooManyBonesWithMirrorPartners",
							"AnimSequenceTransformProvider {0} skinned asset {1} LOD needs {2} bones including mirror partners from {3}, which exceeds the maximum of {4}."),
							FText::FromString(GetPathName()),
							FText::FromString(SkinnedAsset->GetPathName()),
							FText::AsNumber(NumLODBones),
							FText::FromString(MirrorDataTable->GetPathName()),
							FText::AsNumber(MaxBonesPerGroup)
						));
						Result = EDataValidationResult::Invalid;
					}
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

	// Mirrors the resolution rules instances use, so anything that fails proxy creation fails validation.
	for (int32 BlendSpaceIndex = 0; BlendSpaceIndex < EffectiveBlendSpaces.Num(); BlendSpaceIndex++)
	{
		const UBlendSpace* BlendSpace = EffectiveBlendSpaces[BlendSpaceIndex].BlendSpace;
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

		bool bReportedMirrorTable = false;
		for (int32 SampleIndex = 0; SampleIndex < Samples.Num(); ++SampleIndex)
		{
			const FBlendSample& Sample = Samples[SampleIndex];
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

			if (Sample.bMirror && !bReportedMirrorTable && (!MirrorDataTable || BlendSpace->GetMirrorDataTable() != MirrorDataTable))
			{
				bReportedMirrorTable = true;
				Context.AddError(FText::Format(LOCTEXT("BlendSpaceMirrorTableMismatch",
					"AnimSequenceTransformProvider {0} blend space {1} has mirrored samples, but its mirror data table does not match the provider's."),
					FText::FromString(GetPathName()),
					FText::FromString(BlendSpace->GetPathName())
				));
				Result = EDataValidationResult::Invalid;
			}

			const int32 SequenceIndex = EffectiveSequences.IndexOfByPredicate([SampleSequence, &Sample](const FAnimSequenceTransformProviderSequence& Entry)
			{
				return Entry.Sequence == SampleSequence && Entry.bMirrored == Sample.bMirror;
			});

			if (SequenceIndex == INDEX_NONE || SequenceIndex > FAnimSequenceTrackPackedData::MaxBlendSpaceSampleSequenceIndex)
			{
				Context.AddError(FText::Format(LOCTEXT("BlendSpaceSampleNotInSequences",
					"AnimSequenceTransformProvider {0} blend space {1} sample {2} ({3}, {4}) has no sequence entry with the same animation and mirror state."),
					FText::FromString(GetPathName()),
					FText::FromString(BlendSpace->GetPathName()),
					FText::AsNumber(SampleIndex),
					FText::FromString(SampleSequence->GetName()),
					Sample.bMirror ? LOCTEXT("SampleMirrored", "mirrored") : LOCTEXT("SampleUnmirrored", "unmirrored")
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
		AnimSequenceInstance->InitializeSnapshotFromProvider(ProviderData);
		return AnimSequenceInstance;
	}

	return nullptr;
}

void UAnimSequenceTransformProviderDataInstance::InitializeSnapshotFromProvider(UAnimSequenceTransformProviderData* ProviderData)
{
	check(ProviderData);
	check(SequenceSlots.GetNumTracks() == 0);

	ParentProvider = ProviderData;
	SkinnedAsset = ProviderData->SkinnedAsset;
	BoundsQuality = ProviderData->BoundsQuality;
	BoundsRevision = ProviderData->BoundsRevision;
	Layers = ProviderData->Layers;
	BlendSpaces = ProviderData->BlendSpaces;
	MirrorDataTable = ProviderData->MirrorDataTable;
	Sequences = ProviderData->Sequences;

	bEnablePoseMirroring = ProviderData->bEnablePoseMirroring;
	bEnableBlendTracking = ProviderData->bEnableBlendTracking;
	ConservativeBoundsSeed = SkinnedAsset ? SkinnedAsset->GetBounds() : FBoxSphereBounds(ForceInit);

	RefreshMirrorSnapshotKey();

	const bool bParentBoundsReady = !ProviderData->IsCompiling();
	for (int32 SequenceIndex = 0; SequenceIndex < Sequences.Num(); ++SequenceIndex)
	{
		const bool bHasCookedBounds = bParentBoundsReady
			&& ProviderData->CachedData.SequenceBounds.IsValidIndex(SequenceIndex)
			&& ProviderData->CachedData.SequenceBounds[SequenceIndex].SphereRadius > 0.0f;

		FAnimSequenceSlotData SlotData;
		SlotData.bUserAllocated = false;
		SlotData.Bounds = bHasCookedBounds ? ProviderData->CachedData.SequenceBounds[SequenceIndex] : FBoxSphereBounds(ForceInit);
		SlotData.BoundsSampleStep = bHasCookedBounds ? 1u : 0u;
		verify(SequenceSlots.AllocateTrack(SlotData) == SequenceIndex);
	}

	for (FAnimSequenceTransformProviderSequence& Sequence : Sequences)
	{
		if (Sequence.Sequence)
		{
			Sequence.Sequence->ConditionalPostLoad();
		}
	}

	for (FAnimSequenceTransformProviderBlendSpace& BlendSpace : BlendSpaces)
	{
		if (BlendSpace.BlendSpace)
		{
			BlendSpace.BlendSpace->ConditionalPostLoad();
		}
	}

	InitLayerPools(false);
	RefreshSnapshotSequenceBounds(false);
}

void UAnimSequenceTransformProviderDataInstance::ReconcileSnapshotDeclarationSlots()
{
	// Declarations beyond the pool, such as sequences added by an edit, need a slot. Within the pool, a
	// released slot keeps a null entry and stays a tombstone. No runtime API leaves an inactive slot
	// holding a sequence, so one that does was authored by an edit (for example, re-growing the list
	// after it shrank) and is a declaration again.
	const int32 NumRecordedSlots = SequenceSlots.GetNumTracks();
	for (int32 SequenceIndex = 0; SequenceIndex < Sequences.Num(); ++SequenceIndex)
	{
		const bool bIsNewDeclaration = SequenceIndex >= NumRecordedSlots;
		const bool bIsAuthoredDeclaration = !SequenceSlots.IsActiveIndex(SequenceIndex) && Sequences[SequenceIndex].Sequence;
		if (bIsNewDeclaration || bIsAuthoredDeclaration)
		{
			FAnimSequenceSlotData SlotData;
			SlotData.bUserAllocated = false;
			verify(SequenceSlots.AllocateTrackAt(SequenceIndex, SlotData) == SequenceIndex);
		}
	}
}

void UAnimSequenceTransformProviderDataInstance::RebuildSnapshotDerivedState()
{
	ReconcileSnapshotDeclarationSlots();
	SequenceBoundsCache.Reset();
	RefreshMirrorSnapshotKey();

	for (FAnimSequenceTransformProviderSequence& Sequence : Sequences)
	{
		if (Sequence.Sequence)
		{
			Sequence.Sequence->ConditionalPostLoad();
		}
	}

	for (FAnimSequenceTransformProviderBlendSpace& BlendSpace : BlendSpaces)
	{
		if (BlendSpace.BlendSpace)
		{
			BlendSpace.BlendSpace->ConditionalPostLoad();
		}
	}

	InitLayerPools(false);

	if (SequenceSlots.GetNumTracks() > Sequences.Num())
	{
		TArray<int32> InvalidActiveSlots;
		SequenceSlots.EnumerateActiveTracks([this, &InvalidActiveSlots](int32 SequenceIndex)
		{
			if (!Sequences.IsValidIndex(SequenceIndex))
			{
				InvalidActiveSlots.Add(SequenceIndex);
			}
		});

		for (const int32 SequenceIndex : InvalidActiveSlots)
		{
			SequenceSlots.DeallocateTrack(SequenceIndex);
		}

		if (!InvalidActiveSlots.IsEmpty())
		{
			UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: deactivated %d invalid sequence slots while loading instance '%ls'.", InvalidActiveSlots.Num(), *GetPathName());
		}
	}

	SequenceSlots.SetAllDirty();

	for (FAnimSequenceTrackPool& Pool : TrackPools)
	{
		Pool.SetAllDirty();
	}

	RefreshSnapshotSequenceBounds(true);
	bNeedsPostLoadInit = true;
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
			Entries[SequenceIndex].OppositeMirrorBounds = SlotData.OppositeMirrorBounds.Bounds;
			Entries[SequenceIndex].OppositeMirrorBoundsGeneration = SlotData.OppositeMirrorBounds.Generation;
			Entries[SequenceIndex].bOppositeMirrorBoundsPending = SlotData.OppositeMirrorBounds.bPending;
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
	return this;
}

bool UAnimSequenceTransformProviderDataInstance::IsCompiling() const
{
	return Super::IsCompiling();
}

FTransformProviderRenderProxy* UAnimSequenceTransformProviderDataInstance::CreateRenderProxy(FInstancedSkinningSceneExtensionProxy* SceneExtensionProxy) const
{
	for (int32 BlendSpaceIndex = 0; BlendSpaceIndex < BlendSpaces.Num(); ++BlendSpaceIndex)
	{
		if (!IsBlendSpaceResolved(BlendSpaceIndex))
		{
			UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: instance '%ls' has unresolved blend space %d. Validate the provider asset for details.", *GetPathName(), BlendSpaceIndex);
			return nullptr;
		}
	}

	FAnimSequenceMirrorSnapshot MirrorSnapshot = FAnimSequenceMirrorSnapshot::Build(MirrorDataTable, SceneExtensionProxy->GetSkinnedAsset());
	if (IsValidFor(SceneExtensionProxy, MirrorSnapshot))
	{
		// Results are validated against the key the live proxy fits with.
		MirrorSnapshotKey = MirrorSnapshot.Key;
		bCanMirror = MirrorSnapshot.IsValid();

		return new FAnimSequenceTransformProviderProxy(BuildRenderSequences(), SceneExtensionProxy, *RenderData, MoveTemp(MirrorSnapshot), bEnablePoseMirroring, BoundsQuality, const_cast<UAnimSequenceTransformProviderDataInstance*>(this));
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

	if (IsValid(CachedOwnerComponent))
	{
		CachedOwnerComponent->MarkRenderInstancesDirty();
		bPendingRenderStateDirty = true;
	}
}

void UAnimSequenceTransformProviderDataInstance::RecreateOwnerRenderState()
{
	if (!CachedOwnerComponent)
	{
		CachedOwnerComponent = GetTypedOuter<UInstancedSkinnedMeshComponent>();
	}

	if (IsValid(CachedOwnerComponent))
	{
		CachedOwnerComponent->MarkRenderStateDirty();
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
		const bool bResultMirrorSnapshotMatches = !Result.bMirrored || MirrorSnapshotKey == Result.MirrorSnapshotKey;
		if (!IsSequenceValid(SlotIndex)
			|| Sequences[SlotIndex].Sequence != Result.Sequence.Get()
			|| Sequences[SlotIndex].RootMotionMode != Result.RootMotionMode
			|| (Sequences[SlotIndex].bMirrored != Result.bMirrored && !bEnablePoseMirroring)
			|| !bResultMirrorSnapshotMatches
			|| !Result.bHasAcceptedShapes
			|| Result.Bounds.ContainsNaN()
			|| Result.Bounds.SphereRadius <= 0.0f)
		{
			continue;
		}

		FAnimSequenceSlotData SlotData = SequenceSlots.GetData(SlotIndex);
		const bool bOppositeMirror = Sequences[SlotIndex].bMirrored != Result.bMirrored;
		FBoxSphereBounds& Bounds = bOppositeMirror ? SlotData.OppositeMirrorBounds.Bounds : SlotData.Bounds;
		uint32& SampleStep = bOppositeMirror ? SlotData.OppositeMirrorBounds.SampleStep : SlotData.BoundsSampleStep;
		bool& bPending = bOppositeMirror ? SlotData.OppositeMirrorBounds.bPending : SlotData.bBoundsPending;
		const uint32 Generation = bOppositeMirror ? SlotData.OppositeMirrorBounds.Generation : SlotData.BoundsGeneration;
		if (Generation != Result.Generation)
		{
			continue;
		}

		Bounds = SampleStep == 0 ? Result.Bounds : Bounds + Result.Bounds;
		SampleStep = Result.SampleStep;
		bPending = Result.SampleStep > 1;

		const bool bDirty = false;
		SequenceSlots.UpdateTrack(SlotIndex, SlotData, bDirty);
		if (Result.SampleStep <= 1u)
		{
			SequenceBoundsCache.Add(
				FAnimSequenceBoundsCacheKey{ Result.Sequence.Get(), GetMirrorSnapshotKey(Result.bMirrored), Sequences[SlotIndex].RootMotionMode, Result.bMirrored },
				Bounds);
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

		if (bEnablePoseMirroring && SlotData.OppositeMirrorBounds.Bounds.SphereRadius > 0.0f)
		{
			SequenceBoundsUnion = bHasBounds ? SequenceBoundsUnion + SlotData.OppositeMirrorBounds.Bounds : SlotData.OppositeMirrorBounds.Bounds;
			bHasBounds = true;
		}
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
	SetBoundsPendingState(SlotData.bBoundsPending, SlotData.BoundsGeneration, bNeedsRefinement, bForceNewGeneration);
}

void UAnimSequenceTransformProviderDataInstance::SetBoundsPendingState(
	bool& bInOutPending,
	uint32& InOutGeneration,
	bool bNeedsRefinement,
	bool bForceNewGeneration)
{
	const bool bShouldBePending = bNeedsRefinement && ShouldUseGpuBoundsRefinement();
	if (!bShouldBePending)
	{
		bInOutPending = false;
		InOutGeneration = 0;
		return;
	}

	if (bForceNewGeneration || !bInOutPending || InOutGeneration == 0)
	{
		InOutGeneration = NextBoundsGeneration++;
	}
	bInOutPending = true;
}

void UAnimSequenceTransformProviderDataInstance::RefreshMirrorSnapshotKey()
{
	if (MirrorDataTable)
	{
		MirrorDataTable->ConditionalPostLoad();
	}

	if (USkeleton* Skeleton = SkinnedAsset ? SkinnedAsset->GetSkeleton() : nullptr)
	{
		Skeleton->ConditionalPostLoad();
	}

	const FAnimSequenceMirrorSnapshot MirrorSnapshot = FAnimSequenceMirrorSnapshot::Build(MirrorDataTable, SkinnedAsset);
	MirrorSnapshotKey = MirrorSnapshot.Key;
	bCanMirror = MirrorSnapshot.IsValid();
}

uint64 UAnimSequenceTransformProviderDataInstance::GetMirrorSnapshotKey(bool bMirrored) const
{
	return bMirrored ? MirrorSnapshotKey : 0;
}

void UAnimSequenceTransformProviderDataInstance::CommitSequenceSlot(
	int32 SlotIndex,
	const FAnimSequenceTransformProviderSequence& Sequence,
	FAnimSequenceSlotData& SlotData,
	bool bNeedsRefinement)
{
	const bool bForceNewGeneration = true;
	SetBoundsPendingState(SlotData, bNeedsRefinement, bForceNewGeneration);
	ResolveOppositeMirrorBounds(Sequence, SlotData.OppositeMirrorBounds);
	verify(SequenceSlots.UpdateTrack(SlotIndex, SlotData));

	if (Sequences.Num() <= SlotIndex)
	{
		Sequences.SetNum(SlotIndex + 1);
	}

	Sequences[SlotIndex] = Sequence;

	MarkSequenceDataChanged();
}

void UAnimSequenceTransformProviderDataInstance::ResolveOppositeMirrorBounds(
	const FAnimSequenceTransformProviderSequence& Source,
	FAnimSequenceSlotMirrorBounds& OutMirrorBounds)
{
	OutMirrorBounds = FAnimSequenceSlotMirrorBounds();
	if (!bEnablePoseMirroring || !Source.Sequence || !bCanMirror)
	{
		return;
	}

	bool bNeedsRefinement = false;
	if (!ResolveSequenceBounds(Source.Sequence, Source.RootMotionMode, !Source.bMirrored, OutMirrorBounds.Bounds, bNeedsRefinement))
	{
		OutMirrorBounds.Bounds = FBoxSphereBounds(ForceInitToZero);
		return;
	}

	SetBoundsPendingState(OutMirrorBounds.bPending, OutMirrorBounds.Generation, bNeedsRefinement, true);
}

FBoxSphereBounds UAnimSequenceTransformProviderDataInstance::GetProvisionalBoundsSeed() const
{
	return ConservativeBoundsSeed.SphereRadius > 0.0f
		? ConservativeBoundsSeed
		: (SkinnedAsset ? SkinnedAsset->GetBounds() : FBoxSphereBounds(ForceInit));
}

bool UAnimSequenceTransformProviderDataInstance::ResolveSequenceBounds(
	UAnimSequence* Sequence,
	EAnimSequenceRootMotionMode RootMotionMode,
	bool bMirrored,
	FBoxSphereBounds& OutBounds,
	bool& bOutRequestRefinement)
{
	check(IsInGameThread());
	const bool bGpuMode = ShouldUseGpuBoundsRefinement();
	bOutRequestRefinement = false;

	if (const FBoxSphereBounds* CachedBounds = SequenceBoundsCache.Find(FAnimSequenceBoundsCacheKey{ Sequence, GetMirrorSnapshotKey(bMirrored), RootMotionMode, bMirrored }))
	{
		OutBounds = *CachedBounds;
		return true;
	}

	if (!bGpuMode && BuildSequenceBounds(Sequence, RootMotionMode, bMirrored, OutBounds))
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

bool UAnimSequenceTransformProviderDataInstance::BuildSequenceBounds(UAnimSequence* Sequence, EAnimSequenceRootMotionMode RootMotionMode, bool bMirrored, FBoxSphereBounds& OutBounds)
{
	check(IsInGameThread());
	if (!Sequence || !SkinnedAsset)
	{
		return false;
	}

	// Look up with the cached key so hits skip building the snapshot; store under the key of the snapshot actually swept.
	const FAnimSequenceBoundsCacheKey LookupKey(Sequence, bMirrored ? MirrorSnapshotKey : 0, RootMotionMode, bMirrored);
	if (const FBoxSphereBounds* CachedBounds = SequenceBoundsCache.Find(LookupKey))
	{
		OutBounds = *CachedBounds;
		return true;
	}

	const FAnimSequenceMirrorSnapshot MirrorSnapshot = bMirrored ? FAnimSequenceMirrorSnapshot::Build(MirrorDataTable, SkinnedAsset) : FAnimSequenceMirrorSnapshot();
	const FAnimSequenceBoundsCacheKey Key(Sequence, MirrorSnapshot.Key, RootMotionMode, bMirrored);

	FAnimSequenceBoundsSweepSettings Settings;
	Settings.TargetSampleRate = 0.0f;
	Settings.RootMotionMode = RootMotionMode;
	Settings.bMirrored = bMirrored;
	Settings.MirrorSnapshot = &MirrorSnapshot;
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

	if (IsValid(CachedOwnerComponent))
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
			Pool.InitFrom(TrackPools[0], [](int32)
			{
				return FAnimSequenceTrackPackedData{};
			});
		}
	}

	while (TrackPools.Num() > NumLayers)
	{
		TrackPools.Pop();
	}

	bTrackPoolsDirty = true;
	BuildBlendSpaceCaches();

	// Create, recreate, or destroy the playback tracker based on the snapshot setting.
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
		Cache.SampleAnimations.Reset();
		Cache.SampleMirrored.Reset();

		const UBlendSpace* BlendSpace = BlendSpaces[BlendSpaceIndex].BlendSpace;
		if (!BlendSpace)
		{
			continue;
		}

		const TArray<FBlendSample>& Samples = BlendSpace->GetBlendSamples();
		Cache.SampleToSequenceIndex.SetNum(Samples.Num());
		Cache.SampleAnimations.SetNum(Samples.Num());
		Cache.SampleMirrored.SetNum(Samples.Num(), false);

		int32 NumSamplesFound = 0;

		for (int32 SampleIndex = 0; SampleIndex < Samples.Num(); SampleIndex++)
		{
			const UAnimSequence* SampleSequence = Cast<UAnimSequence>(Samples[SampleIndex].Animation);
			Cache.SampleToSequenceIndex[SampleIndex] = INDEX_NONE;
			Cache.SampleAnimations[SampleIndex] = Samples[SampleIndex].Animation;
			Cache.SampleMirrored[SampleIndex] = Samples[SampleIndex].bMirror;

			if (SampleSequence)
			{
				bool bFoundOtherMirrorState = false;
				bool bFoundMatchingMirrorState = false;

				// Blend spaces may only bind declared entries; user entries can be released underneath them.
				// The mirror state must match so the entry's bounds describe the sample's pose.
				for (int32 SequenceIndex = 0; SequenceIndex < Sequences.Num(); SequenceIndex++)
				{
					if (!SequenceSlots.IsActiveIndex(SequenceIndex) || SequenceSlots.GetData(SequenceIndex).bUserAllocated)
					{
						continue;
					}

					if (Sequences[SequenceIndex].Sequence == SampleSequence && Sequences[SequenceIndex].bMirrored != Samples[SampleIndex].bMirror)
					{
						bFoundOtherMirrorState = true;
						continue;
					}

					if (Sequences[SequenceIndex].Sequence == SampleSequence)
					{
						bFoundMatchingMirrorState = true;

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

				if (!bFoundMatchingMirrorState && bFoundOtherMirrorState)
				{
					UE_LOGF(LogAnimation, Warning, "AnimSequenceTransformProvider: blend space '%ls' sample %d uses sequence '%ls' %ls, but instance '%ls' only declares it %ls.",
						*BlendSpace->GetPathName(), SampleIndex, *SampleSequence->GetName(),
						Samples[SampleIndex].bMirror ? TEXT("mirrored") : TEXT("unmirrored"),
						*GetPathName(),
						Samples[SampleIndex].bMirror ? TEXT("unmirrored") : TEXT("mirrored"));
				}
			}
		}

		Cache.bValid = !Samples.IsEmpty() && NumSamplesFound == Samples.Num();
	}
}

bool UAnimSequenceTransformProviderDataInstance::IsBlendSpaceResolved(int32 BlendSpaceIndex) const
{
	const UBlendSpace* BlendSpace = BlendSpaces.IsValidIndex(BlendSpaceIndex) ? BlendSpaces[BlendSpaceIndex].BlendSpace.Get() : nullptr;
	if (!BlendSpace || !BlendSpaceCaches.IsValidIndex(BlendSpaceIndex) || !BlendSpaceCaches[BlendSpaceIndex].bValid)
	{
		return false;
	}

	// The cache is built from the samples at snapshot time; edits since then invalidate it.
	const FBlendSpaceCache& Cache = BlendSpaceCaches[BlendSpaceIndex];
	const TArray<FBlendSample>& Samples = BlendSpace->GetBlendSamples();
	if (Samples.Num() != Cache.SampleAnimations.Num() || Samples.Num() != Cache.SampleMirrored.Num())
	{
		return false;
	}

	for (int32 SampleIndex = 0; SampleIndex < Samples.Num(); ++SampleIndex)
	{
		if (Cache.SampleAnimations[SampleIndex].Get() != Samples[SampleIndex].Animation
			|| Cache.SampleMirrored[SampleIndex] != Samples[SampleIndex].bMirror)
		{
			return false;
		}
	}

	return true;
}

bool UAnimSequenceTransformProviderDataInstance::ResolveBlendSpaceSamples(FAnimSequenceTrackPackedData& Data) const
{
	const uint8 BlendSpaceIndex = Data.GetBlendSpaceIndex();
	if (!IsBlendSpaceResolved(BlendSpaceIndex))
	{
		return false;
	}

	const FBlendSpaceCache& Cache = BlendSpaceCaches[BlendSpaceIndex];
	const UBlendSpace* BlendSpace = BlendSpaces[BlendSpaceIndex].BlendSpace.Get();

	const FVector2f Position = Data.GetBlendSpacePosition();
	TArray<FBlendSampleData> SampleResults;
	int32 TriangulationIndex = 0;
	BlendSpace->GetSamplesFromBlendInput(FVector(Position.X, Position.Y, 0.0f), SampleResults, TriangulationIndex, false);

	if (SampleResults.IsEmpty())
	{
		return false;
	}

	const int32 NumSamples = FMath::Min(SampleResults.Num(), 3);
	Data.SetNumSamples(NumSamples);

	for (int32 SampleIndex = 0; SampleIndex < NumSamples; SampleIndex++)
	{
		const FBlendSampleData& Sample = SampleResults[SampleIndex];
		const int32 BlendSampleIndex = Sample.SampleDataIndex;

		if (!Cache.SampleToSequenceIndex.IsValidIndex(BlendSampleIndex))
		{
			return false;
		}

		const uint16 SequenceIndex = Cache.SampleToSequenceIndex[BlendSampleIndex];
		Data.SetSampleData(SampleIndex, SequenceIndex, FFloat16(Sample.GetClampedWeight()));
	}

	return true;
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
			Pool.EnumerateActiveTracks([&Pool, WorldTime](int32 TrackIndex)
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
					FAnimSequenceTrackPackedData ResolvedData = Data;
					if (ResolveBlendSpaceSamples(ResolvedData))
					{
						Data = ResolvedData;
					}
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
			Entry.bMirrored = Source.bMirrored;
			Entry.Bounds = SlotData.Bounds;
			Entry.bBoundsPending = SlotData.bBoundsPending;
			Entry.BoundsGeneration = SlotData.BoundsGeneration;
			Entry.BoundsRevision = BoundsRevision;
			Entry.OppositeMirrorBounds = SlotData.OppositeMirrorBounds.Bounds;
			Entry.OppositeMirrorBoundsGeneration = SlotData.OppositeMirrorBounds.Generation;
			Entry.bOppositeMirrorBoundsPending = SlotData.OppositeMirrorBounds.bPending;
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

		// Transaction archives omit the runtime counter. Other in-place restores must not roll it back
		// while an earlier render-thread bounds request may still be in flight.
		if (!Ar.IsTransacting())
		{
			uint32 SerializedNextBoundsGeneration = NextBoundsGeneration;
			Ar << SerializedNextBoundsGeneration;
			if (Ar.IsLoading())
			{
				NextBoundsGeneration = FMath::Max(NextBoundsGeneration, SerializedNextBoundsGeneration);
			}
		}
	}
	else if (Ar.IsLoading())
	{
		SequenceSlots.Empty();
		for (int32 SequenceIndex = 0; SequenceIndex < Sequences.Num(); ++SequenceIndex)
		{
			// Bounds are seeded after the snapshot dependencies finish loading.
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
		bNeedsPostLoadInit = true;
	}
}

void UAnimSequenceTransformProviderDataInstance::PostLoad()
{
	Super::PostLoad();

	if (SkinnedAsset)
	{
		SkinnedAsset->ConditionalPostLoad();
	}

	ConservativeBoundsSeed = SkinnedAsset ? SkinnedAsset->GetBounds() : FBoxSphereBounds(ForceInit);

	RebuildSnapshotDerivedState();
}

void UAnimSequenceTransformProviderDataInstance::PostDuplicate(EDuplicateMode::Type DuplicateMode)
{
	Super::PostDuplicate(DuplicateMode);
	CachedOwnerComponent = nullptr;
	PendingBoundsResults.Reset();
	WorldTickEndHandle.Reset();
	ConservativeBoundsSeed = SkinnedAsset ? SkinnedAsset->GetBounds() : FBoxSphereBounds(ForceInit);
	RebuildSnapshotDerivedState();
}

#if WITH_EDITOR
void UAnimSequenceTransformProviderDataInstance::RebuildEditedSnapshot()
{
	CachedOwnerComponent = nullptr;
	PendingBoundsResults.Reset();
	ConservativeBoundsSeed = SkinnedAsset ? SkinnedAsset->GetBounds() : FBoxSphereBounds(ForceInit);
	RebuildSnapshotDerivedState();
	MarkOwnerRenderStateDirty();
	MarkOwnerBoundsDirty();
}

void UAnimSequenceTransformProviderDataInstance::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);
	RebuildEditedSnapshot();
}

void UAnimSequenceTransformProviderDataInstance::PostEditUndo()
{
	Super::PostEditUndo();
	RebuildEditedSnapshot();
}
#endif

void UAnimSequenceTransformProviderDataInstance::RefreshSnapshotSequenceBounds(bool bResetExistingBounds)
{
	const FBoxSphereBounds ProvisionalBounds = GetProvisionalBoundsSeed();
	const bool bGpuMode = ShouldUseGpuBoundsRefinement();

	SequenceSlots.EnumerateActiveTracks([this, &ProvisionalBounds, bGpuMode, bResetExistingBounds](int32 SequenceIndex)
	{
		FAnimSequenceSlotData SlotData = SequenceSlots.GetData(SequenceIndex);
		const bool bRefreshBounds = bResetExistingBounds || SlotData.Bounds.SphereRadius <= 0.0f;
		const bool bRefreshMirrorBounds = bEnablePoseMirroring
			&& (bRefreshBounds || SlotData.OppositeMirrorBounds.Bounds.SphereRadius <= 0.0f);
		if (!bRefreshBounds && !bRefreshMirrorBounds)
		{
			return;
		}

		if (bRefreshBounds)
		{
			SlotData.Bounds = FBoxSphereBounds(ForceInit);
			SlotData.BoundsGeneration = 0;
			SlotData.BoundsSampleStep = 0;
			SlotData.bBoundsPending = false;
			SlotData.OppositeMirrorBounds = FAnimSequenceSlotMirrorBounds();

			FBoxSphereBounds SweptBounds;
			const bool bBuiltInline = !bGpuMode
				&& Sequences.IsValidIndex(SequenceIndex)
				&& BuildSequenceBounds(Sequences[SequenceIndex].Sequence, Sequences[SequenceIndex].RootMotionMode, Sequences[SequenceIndex].bMirrored, SweptBounds);

			SlotData.Bounds = bBuiltInline ? SweptBounds : ProvisionalBounds;
			SlotData.BoundsSampleStep = bBuiltInline ? 1u : 0u;
			SetBoundsPendingState(SlotData, !bBuiltInline, false);
		}

		if (bRefreshMirrorBounds && Sequences.IsValidIndex(SequenceIndex))
		{
			ResolveOppositeMirrorBounds(Sequences[SequenceIndex], SlotData.OppositeMirrorBounds);
		}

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
	if (!ResolveSequenceBounds(SequenceAsset, Sequence.RootMotionMode, Sequence.bMirrored, EffectiveBounds, bBoundsPending)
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

	CommitSequenceSlot(SlotIndex, Sequence, SlotData, bBoundsPending);
	return SlotIndex;
}

bool UAnimSequenceTransformProviderDataInstance::AllocateSequenceAt(
	int32 SlotIndex,
	const FAnimSequenceTransformProviderSequence& Sequence)
{
	if (SlotIndex < 0 || SlotIndex > FAnimSequenceTrackPackedData::MaxSequenceIndex || SequenceSlots.IsActiveIndex(SlotIndex))
	{
		return false;
	}

	UAnimSequence* SequenceAsset = Sequence.Sequence;
	FBoxSphereBounds EffectiveBounds;
	bool bBoundsPending = true;
	if (!ResolveSequenceBounds(SequenceAsset, Sequence.RootMotionMode, Sequence.bMirrored, EffectiveBounds, bBoundsPending)
		|| !IsValidSequenceInput(SequenceAsset, EffectiveBounds))
	{
		return false;
	}

	FAnimSequenceSlotData SlotData;
	SlotData.Bounds = EffectiveBounds;
	SlotData.BoundsSampleStep = 0;
	SlotData.bUserAllocated = true;
	if (SequenceSlots.AllocateTrackAt(SlotIndex, SlotData) == INDEX_NONE)
	{
		return false;
	}

	CommitSequenceSlot(SlotIndex, Sequence, SlotData, bBoundsPending);
	return true;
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
		!ResolveSequenceBounds(SequenceAsset, Sequence.RootMotionMode, Sequence.bMirrored, EffectiveBounds, bBoundsPending) ||
		!IsValidSequenceInput(SequenceAsset, EffectiveBounds))
	{
		return false;
	}

	QueueSequenceRelease(SlotIndex);

	FAnimSequenceSlotData SlotData;
	SlotData.Bounds = EffectiveBounds;
	SlotData.BoundsSampleStep = 0;
	SlotData.bUserAllocated = true;
	CommitSequenceSlot(SlotIndex, Sequence, SlotData, bBoundsPending);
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

void UAnimSequenceTransformProviderDataInstance::SetMirrorDataTable(UMirrorDataTable* InMirrorDataTable)
{
	if (MirrorDataTable == InMirrorDataTable)
	{
		return;
	}

	MirrorDataTable = InMirrorDataTable;
	SequenceBoundsCache.Reset();
	RefreshMirrorSnapshotKey();
	RefreshSnapshotSequenceBounds(true);
	MarkOwnerBoundsDirty();
	RecreateOwnerRenderState();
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

bool UAnimSequenceTransformProviderDataInstance::SetTrackMirrored(int32 TrackIndex, bool bMirrored)
{
	if (bMirrored && (!bEnablePoseMirroring || !bCanMirror))
	{
		return false;
	}

	if (TrackPools.IsEmpty() || !TrackPools[0].IsActiveIndex(TrackIndex))
	{
		return false;
	}

	// Only the base layer's pose mirror state is evaluated.
	FAnimSequenceTrackPool& BasePool = TrackPools[0];
	BasePool.GetData(TrackIndex).SetPoseMirrored(bMirrored);
	BasePool.SetDirty(TrackIndex);

	MarkOwnerRenderStateDirty();
	return true;
}

bool UAnimSequenceTransformProviderDataInstance::IsTrackMirrored(int32 TrackIndex) const
{
	return !TrackPools.IsEmpty()
		&& TrackPools[0].IsActiveIndex(TrackIndex)
		&& TrackPools[0].GetData(TrackIndex).IsPoseMirrored();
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

	if (!BlendSpaces.IsValidIndex(BlendSpaceIndex)
		|| !BlendSpaceCaches.IsValidIndex(BlendSpaceIndex)
		|| !IsAdditiveCompatible(LayerIndex, BlendSpaces[BlendSpaceIndex].BlendSpace))
	{
		return false;
	}

	FAnimSequenceTrackPackedData PackedData = FAnimSequenceTrackPackedData::Pack(InData, GetWorldTime());
	if (!ResolveBlendSpaceSamples(PackedData))
	{
		return false;
	}

	if (PlaybackTracker)
	{
		PlaybackTracker->SetSourceData(TrackIndex, LayerIndex, TrackPools[LayerIndex].GetData(TrackIndex), InData.BlendTime, GetWorldTime());
	}

	TrackPools[LayerIndex].UpdateTrack(TrackIndex, PackedData);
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

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Animation/AnimSequenceTransformProviderData.h"
#include "SkinningSceneExtensionProxy.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Animation/SkeletonRemapping.h"
#include "Animation/SkeletonRemappingRegistry.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "SceneInterface.h"
#include "UObject/AnimObjectVersion.h"
#include "UObject/UObjectThreadContext.h"
#include "ObjectCacheContext.h"

#if WITH_EDITOR
#include "Animation/AnimBank.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Misc/PackageName.h"
#endif

///////////////////////////////////////////////////////////////////////////////////////////////////

static TAutoConsoleVariable<bool> CVarAnimSequenceTransformProviderBlending(
	TEXT("r.AnimSequenceTransformProvider.Blending"),
	true,
	TEXT(""),
	ECVF_Scalability | ECVF_RenderThreadSafe
);

///////////////////////////////////////////////////////////////////////////////////////////////////

static float GetAnimSequenceTrackLoopedPosition(float Position, float TrackLength)
{
	if (TrackLength >= 0.0f)
	{
		Position = TrackLength == 0.0f ? 0.0f : FMath::Fmod(Position, TrackLength);

		// Returns a negative range if input is negative.
		if (Position < 0.0f)
		{
			Position += TrackLength;
		}
	}
	return Position;
}

void FAnimSequenceTrackPackedData::Tick(float SequenceLength, float DeltaTime)
{
	if (bAutoPlay)
	{
		PreviousPosition = Position;
		Position += PlayRate * DeltaTime;
		bHasPreviousPosition = false;
		Wrap(SequenceLength);
	}
}

void FAnimSequenceTrackPackedData::Wrap(float SequenceLength)
{
	const EAnimSequenceTrackLoopMode LoopModeEnum = GetLoopMode();

	if (LoopModeEnum == EAnimSequenceTrackLoopMode::Loop)
	{
		Position = GetAnimSequenceTrackLoopedPosition(Position, SequenceLength);
		PreviousPosition = GetAnimSequenceTrackLoopedPosition(PreviousPosition, SequenceLength);
	}
	else
	{
		Position = FMath::Clamp(Position, 0.0f, SequenceLength);
		PreviousPosition = FMath::Clamp(PreviousPosition, 0.0f, SequenceLength);
	}
}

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

	constexpr uint32 HasPreviousPositionShift = AutoPlayShift + AutoPlayBits;
	constexpr uint32 HasPreviousPositionBits = 1;
	constexpr uint32 HasPreviousPositionMask = MakeBitMask(HasPreviousPositionBits);

	uint32 PackedBits;
	if (Ar.IsSaving())
	{
		PackedBits =
			(SequenceIndex & SequenceIndexMask)
			| ((LoopMode & LoopModeMask) << LoopModeShift)
			| ((bAutoPlay & AutoPlayMask) << AutoPlayShift)
			| ((bHasPreviousPosition & HasPreviousPositionMask) << HasPreviousPositionShift);
		Ar << PackedBits;
		Ar << Position;

		if (bAutoPlay)
		{
			Ar << PlayRate;
			Ar << BlendTime;
		}
		else
		{
			Ar << PreviousPosition;
		}
	}
	else
	{
		Ar << PackedBits;
		SequenceIndex = PackedBits & SequenceIndexMask;
		LoopMode = (PackedBits >> LoopModeShift) & LoopModeMask;
		bAutoPlay = (PackedBits >> AutoPlayShift) & AutoPlayMask;
		bHasPreviousPosition = (PackedBits >> HasPreviousPositionShift) & HasPreviousPositionMask;
		PatchFlags = 0;
		Ar << Position;

		if (bAutoPlay)
		{
			Ar << PlayRate;
			Ar << BlendTime;
			PreviousPosition = 0.0f;
		}
		else
		{
			Ar << PreviousPosition;
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////

void FAnimSequenceTrackRenderData::Patch(const FAnimSequenceTrackPackedData& Data, bool bWasActive)
{
	// Only patching specific flags.
	if (Data.GetPatchFlags() != EAnimSequenceTrackPatchFlags::None)
	{
		if (EnumHasAnyFlags(Data.GetPatchFlags(), EAnimSequenceTrackPatchFlags::PlayRate))
		{
			Source.SetPlayRate(Data.GetPlayRate());
			Target.SetPlayRate(Data.GetPlayRate());
		}

		if (EnumHasAnyFlags(Data.GetPatchFlags(), EAnimSequenceTrackPatchFlags::LoopMode))
		{
			Source.SetLoopMode(Data.GetLoopMode());
			Target.SetLoopMode(Data.GetLoopMode());
		}

		Source.ResetPatchFlags();
		Target.ResetPatchFlags();
	}
	// Patching the entire struct. Starts a new animation.
	else
	{
		if (Data.GetBlendTime() <= 0.0f || !bWasActive)
		{
			Source = Data;
		}
		else if (BlendWeight > 0.0f)
		{
			Source = Target;
		}

		BlendWeight = 0.0f;
		Target = Data;
	}
}

void FAnimSequenceTrackRenderData::Tick(float SourceSequenceLength, float TargetSequenceLength, float DeltaTime)
{
	Source.Tick(SourceSequenceLength, DeltaTime);
	Source.Wrap(SourceSequenceLength);

	Target.Tick(TargetSequenceLength, DeltaTime);
	Target.Wrap(TargetSequenceLength);

	const float BlendTime = Target.GetBlendTime();

	if (BlendTime > 0.0f && BlendWeight < 1.0f)
	{
		BlendWeight += DeltaTime / BlendTime;

		if (BlendWeight >= 1.0f)
		{
			BlendWeight = 0.0f;
			Source = Target;
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////

FAnimSequenceTransformProviderRenderData::~FAnimSequenceTransformProviderRenderData()
{
	check(Proxies.Num() == 0);
}

void FAnimSequenceTransformProviderRenderData::InsertProxy(FInstancedSkinningSceneExtensionProxy* Proxy)
{
	Proxies.FindOrAdd(Proxy);
}

void FAnimSequenceTransformProviderRenderData::RemoveProxy(FInstancedSkinningSceneExtensionProxy* Proxy)
{
	Proxies.Remove(Proxy);
}

void FAnimSequenceTransformProviderRenderData::Patch(FAnimSequenceTrackPool::FPatch&& Patch)
{
	if (Patch.GetNumTracks() != Tracks.GetNumTracks())
	{
		for (FInstancedSkinningSceneExtensionProxy* Proxy : Proxies)
		{
			Proxy->SetUniqueAnimationCount(Patch.GetNumTracks());
		}
	}

	Tracks.Patch<FAnimSequenceTrackPackedData>(MoveTemp(Patch), [](FAnimSequenceTrackRenderData& Dst, const FAnimSequenceTrackPackedData& Src, bool bWasActive)
	{
		Dst.Patch(Src, bWasActive);
	});
}

///////////////////////////////////////////////////////////////////////////////////////////////////

FAnimSequenceTransformProviderProxy::FAnimSequenceTransformProviderProxy(TConstArrayView<FAnimSequenceTransformProviderSequence> InSequences, FInstancedSkinningSceneExtensionProxy* InSceneExtensionProxy)
	: Sequences(InSequences)
	, TrackAllocator(new FAnimSequenceTrackRenderPool)
	, Tracks(TrackAllocator.Get())
	, SceneExtensionProxy(InSceneExtensionProxy)
{
	TrackAllocator->Reserve(Sequences.Num());

	for (int32 SequenceIndex = 0; SequenceIndex < Sequences.Num(); ++SequenceIndex)
	{
		const FAnimSequenceTransformProviderSequence& Sequence = Sequences[SequenceIndex];

		FAnimSequenceTrackAutoPlayData Data;
		Data.SequenceIndex = SequenceIndex;
		Data.LoopMode = Sequence.LoopMode;
		Data.PlayRate = Sequence.PlayRate;

		TrackAllocator->AllocateTrack(FAnimSequenceTrackPackedData::Pack(Data));
	}
}

FAnimSequenceTransformProviderProxy::FAnimSequenceTransformProviderProxy(TConstArrayView<FAnimSequenceTransformProviderSequence> InSequences, FInstancedSkinningSceneExtensionProxy* InSceneExtensionProxy, FAnimSequenceTransformProviderRenderData& InRenderData)
	: Sequences(InSequences)
	, RenderData(&InRenderData)
	, Tracks(&InRenderData.Tracks)
	, SceneExtensionProxy(InSceneExtensionProxy)
{
}

void FAnimSequenceTransformProviderProxy::CreateRenderThreadResources(FSceneInterface& Scene, FRHICommandListBase& RHICmdList)
{
	if (RenderData)
	{
		RenderData->InsertProxy(SceneExtensionProxy);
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
		RenderData->RemoveProxy(SceneExtensionProxy);
	}

	if (AnimSequenceTransformProvider)
	{
		AnimSequenceTransformProvider->UnregisterProxy(this);
		AnimSequenceTransformProvider = nullptr;
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////

bool UAnimSequenceTransformProviderData::IsEnabled() const
{
	if (Sequences.IsEmpty())
	{
		return false;
	}

	for (const FAnimSequenceTransformProviderSequence& Sequence : Sequences)
	{
		if (Sequence.Sequence == nullptr)
		{
			return false;
		}
	}

	return bEnabled;
}

const FGuid& UAnimSequenceTransformProviderData::GetTransformProviderID() const
{
	static FGuid AnimSequenceGPUProviderId(ANIM_SEQUENCE_GPU_TRANSFORM_PROVIDER_GUID);
	static FGuid AnimSequenceCPUProviderId(ANIM_SEQUENCE_CPU_TRANSFORM_PROVIDER_GUID);

	static const auto AnimSequenceGPUVar = IConsoleManager::Get().FindTConsoleVariableDataBool(TEXT("r.AnimSequenceTransformProvider.GPU"));
	if (AnimSequenceGPUVar && AnimSequenceGPUVar->GetValueOnAnyThread() == 1)
	{
		return AnimSequenceGPUProviderId;
	}
	else
	{
		return AnimSequenceCPUProviderId;
	}
}

uint32 UAnimSequenceTransformProviderData::GetUniqueAnimationCount() const
{
	return Sequences.Num();
}

bool UAnimSequenceTransformProviderData::UsesSkeletonBatching() const
{
	return false;
}

bool UAnimSequenceTransformProviderData::HasAnimationBounds() const
{
	return false;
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

	return DestroyFence.IsFenceComplete();
}

bool UAnimSequenceTransformProviderData::IsValidFor(FInstancedSkinningSceneExtensionProxy* ExtensionProxy) const
{
	if (!SkinnedAsset || !ExtensionProxy->GetSkinnedAsset())
	{
		UE_LOG(LogAnimation, Warning, TEXT("AnimSequenceTransformProvider: null skinned asset for provider '%s'"), *GetPathName());
		return false;
	}

	if (SkinnedAsset != ExtensionProxy->GetSkinnedAsset())
	{
		UE_LOG(LogAnimation, Warning, TEXT("AnimSequenceTransformProvider: SkinnedAsset '%s' in provider '%s' doesn't match SkinnedAsset on InstancedSkinnedMesh: '%s'"),
			*SkinnedAsset->GetPathName(), *GetPathName(), *ExtensionProxy->GetSkinnedAsset()->GetPathName());
		return false;
	}

	for (const FAnimSequenceTransformProviderSequence& Sequence : Sequences)
	{
		if (Sequence.Sequence == nullptr)
		{
			UE_LOG(LogAnimation, Warning, TEXT("AnimSequenceTransformProvider: Invalid null sequence in provider '%s' for skinned asset '%s'"),
				*GetPathName(),
				*SkinnedAsset->GetPathName());
			return false;
		}

		const USkeleton* SourceSkeleton = Sequence.Sequence->GetSkeleton();
		const USkeleton* TargetSkeleton = SkinnedAsset->GetSkeleton();

		if (SourceSkeleton == nullptr)
		{
			UE_LOG(LogAnimation, Warning, TEXT("AnimSequenceTransformProvider: Sequence '%s' has no skeleton, cannot use with skinned asset '%s'"),
				*Sequence.Sequence->GetPathName(),
				*SkinnedAsset->GetPathName());
			return false;
		}

		if (TargetSkeleton == nullptr)
		{
			UE_LOG(LogAnimation, Warning, TEXT("AnimSequenceTransformProvider: Skinned asset '%s' has no skeleton, cannot use with sequence '%s'"),
				*SkinnedAsset->GetPathName(),
				*Sequence.Sequence->GetPathName());
			return false;
		}

		if (SourceSkeleton != TargetSkeleton)
		{
			const FSkeletonRemapping& SkeletonRemapping = UE::Anim::FSkeletonRemappingRegistry::Get().GetRemapping(SourceSkeleton, TargetSkeleton);

			if (!SkeletonRemapping.IsValid())
			{
				UE_LOG(LogAnimation, Warning, TEXT("AnimSequenceTransformProvider: Incompatible skeletons: sequence '%s' uses skeleton '%s', but skinned asset '%s' uses skeleton '%s' with no valid remapping"),
					*Sequence.Sequence->GetPathName(),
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
	if (IsValidFor(SceneExtensionProxy))
	{
		return new FAnimSequenceTransformProviderProxy(Sequences, SceneExtensionProxy);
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

const TArray<FAnimSequenceTransformProviderSequence>& UAnimSequenceTransformProviderData::GetSequences() const
{
	return Sequences;
}

#if WITH_EDITOR

void UAnimSequenceTransformProviderData::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (IsTemplate() || FUObjectThreadContext::Get().IsRoutingPostLoad)
	{
		return;
	}

	// Propagate Sequences changes to all instances
	FObjectCacheContextScope ObjectCacheScope;
	for (UInstancedSkinnedMeshComponent* Component : ObjectCacheScope.GetContext().GetInstancedSkinnedMeshComponents(GetRootTransformProvider()))
	{
		if (Component && IsValid(Component))
		{
			// Sync instance data if it's a child of this provider
			if (UAnimSequenceTransformProviderDataInstance* Instance = Cast<UAnimSequenceTransformProviderDataInstance>(Component->GetTransformProvider()))
			{
				if (Instance->Parent == this)
				{
					Instance->Initialize(this);
				}
			}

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
		UE_LOG(LogAnimation, Warning, TEXT("CreateFromAnimBankData: Asset already exists at %s"), *NewAssetPath);
		return nullptr;
	}

	UPackage* NewPackage = CreatePackage(*NewAssetPath);
	if (!NewPackage)
	{
		return nullptr;
	}

	UAnimSequenceTransformProviderData* NewProviderData = NewObject<UAnimSequenceTransformProviderData>(
		NewPackage,
		*NewAssetName,
		RF_Public | RF_Standalone);

	if (!NewProviderData)
	{
		return nullptr;
	}

	for (const FAnimBankItem& BankItem : InAnimBankData->AnimBankItems)
	{
		FAnimSequenceTransformProviderSequence Sequence;
		if (BankItem.BankAsset)
		{
			const TArray<FAnimBankSequence>& BankSequences = BankItem.BankAsset->Sequences;
			if (BankSequences.IsValidIndex(BankItem.SequenceIndex))
			{
				const FAnimBankSequence& BankSequence = BankSequences[BankItem.SequenceIndex];
				Sequence.Sequence = BankSequence.Sequence;
				Sequence.LoopMode = BankSequence.bLooping ? EAnimSequenceTrackLoopMode::Loop : EAnimSequenceTrackLoopMode::Clamp;
				Sequence.PlayRate = BankSequence.PlayRate;
			}
		}
		NewProviderData->Sequences.Add(Sequence);
	}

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
		UE_LOG(LogAnimation, Warning, TEXT("CreateFromAnimBankData: Asset already exists at %s"), *NewAssetPath);
		return nullptr;
	}

	UPackage* NewPackage = CreatePackage(*NewAssetPath);
	if (!NewPackage)
	{
		return nullptr;
	}

	UAnimSequenceTransformProviderData* NewProviderData = NewObject<UAnimSequenceTransformProviderData>(
		NewPackage,
		*NewAssetName,
		RF_Public | RF_Standalone);

	if (!NewProviderData)
	{
		return nullptr;
	}

	for (const FAnimBankSequence& BankSequence : InAnimBank->Sequences)
	{
		FAnimSequenceTransformProviderSequence Sequence;
		Sequence.Sequence = BankSequence.Sequence;
		Sequence.LoopMode = BankSequence.bLooping ? EAnimSequenceTrackLoopMode::Loop : EAnimSequenceTrackLoopMode::Clamp;
		Sequence.PlayRate = BankSequence.PlayRate;
		NewProviderData->Sequences.Add(Sequence);
	}

	NewProviderData->MarkPackageDirty();
	FAssetRegistryModule::AssetCreated(NewProviderData);
	return NewProviderData;
}

#endif // WITH_EDITOR

///////////////////////////////////////////////////////////////////////////////////////////////////

UAnimSequenceTransformProviderDataInstance* UAnimSequenceTransformProviderDataInstance::CreateAnimSequenceTransformProviderDataInstance(UAnimSequenceTransformProviderData* ProviderData, UInstancedSkinnedMeshComponent* Owner)
{
	if (IsValid(ProviderData) && IsValid(Owner))
	{
		UAnimSequenceTransformProviderDataInstance* AnimSequenceInstance = NewObject<UAnimSequenceTransformProviderDataInstance>(Owner);
		AnimSequenceInstance->Initialize(ProviderData);
		return AnimSequenceInstance;
	}

	return nullptr;
}

bool UAnimSequenceTransformProviderDataInstance::IsEnabled() const
{
	return Tracks.GetNumTracks() != 0 && Super::IsEnabled();
}

uint32 UAnimSequenceTransformProviderDataInstance::GetUniqueAnimationCount() const
{
	return Tracks.GetNumTracks();
}

uint32 UAnimSequenceTransformProviderDataInstance::GetSkinningDataOffset(int32 InstanceIndex, const FTransform& ComponentTransform, const FSkinnedMeshInstanceData& InstanceData) const
{
	const uint32 AnimationIndex = InstanceData.AnimationIndex;
	if (AnimationIndex < uint32(Tracks.GetNumTracks()))
	{
		return AnimationIndex * 2u;
	}

	return 0u;
}

UTransformProviderData* UAnimSequenceTransformProviderDataInstance::GetRootTransformProvider()
{
	return Parent ? Parent->GetRootTransformProvider() : this;
}

FTransformProviderRenderProxy* UAnimSequenceTransformProviderDataInstance::CreateRenderProxy(FInstancedSkinningSceneExtensionProxy* SceneExtensionProxy) const
{
	if (IsValidFor(SceneExtensionProxy))
	{
		return new FAnimSequenceTransformProviderProxy(Sequences, SceneExtensionProxy, *RenderData);
	}
	return nullptr;
}

void UAnimSequenceTransformProviderDataInstance::BeginDestroy()
{
	ENQUEUE_RENDER_COMMAND(AnimSequenceDataInstanceRelease)([RenderData = MoveTemp(RenderData)](FRHICommandList&) mutable
	{
		// Move destruction onto the render thread.
	});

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

void UAnimSequenceTransformProviderDataInstance::SubmitChanges()
{
	check(RenderData);

	// SubmitChanges is called during the ISKM instance data update. Guard against multiple concurrent updates.
	UE::TScopeLock Lock(SubmitChangesMutex);

	bPendingRenderStateDirty = false;

	if (Tracks.GetNumDirtyTracks() > 0)
	{
		FAnimSequenceTrackPool::FPatch Patch = Tracks.Finalize([] (FAnimSequenceTrackPackedData& Data)
		{
			Data.ResetPatchFlags();
		});

		ENQUEUE_RENDER_COMMAND(AnimSequenceDataInstanceSubmit)([&RenderData = *RenderData, Patch = MoveTemp(Patch)](FRHICommandList&) mutable
		{
			RenderData.Patch(MoveTemp(Patch));
		});
	}
}

void UAnimSequenceTransformProviderDataInstance::Initialize(UAnimSequenceTransformProviderData* ProviderData)
{
	SkinnedAsset = ProviderData->SkinnedAsset;
	Parent    = ProviderData;
	Sequences = ProviderData->Sequences;
	bEnabled  = ProviderData->bEnabled;
}

void UAnimSequenceTransformProviderDataInstance::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FAnimObjectVersion::GUID);
	Super::Serialize(Ar);
	Tracks.Serialize(Ar);

	if (Ar.IsLoading())
	{
		check(RenderData);
		RenderData->Tracks = Tracks;
		if (Parent)
		{
			Initialize(Parent);
		}
	}
}

int32 UAnimSequenceTransformProviderDataInstance::AllocateAutoPlayTrack(const FAnimSequenceTrackAutoPlayData& Data)
{
	FAnimSequenceTrackPackedData PackedData = FAnimSequenceTrackPackedData::Pack(Data);

	if (Sequences.IsValidIndex(Data.SequenceIndex))
	{
		PackedData.Wrap(GetSequencePlayLength(Data.SequenceIndex));
		int32 TrackIndex = Tracks.AllocateTrack(PackedData);
		if (TrackIndex != INDEX_NONE)
		{
			MarkOwnerRenderStateDirty();
		}
		return TrackIndex;
	}

	return INDEX_NONE;
}

int32 UAnimSequenceTransformProviderDataInstance::AllocateManualTrack(const FAnimSequenceTrackManualData& Data)
{
	FAnimSequenceTrackPackedData PackedData = FAnimSequenceTrackPackedData::Pack(Data);

	if (Sequences.IsValidIndex(Data.SequenceIndex))
	{
		PackedData.Wrap(GetSequencePlayLength(Data.SequenceIndex));
		int32 TrackIndex = Tracks.AllocateTrack(PackedData);
		if (TrackIndex != INDEX_NONE)
		{
			MarkOwnerRenderStateDirty();
		}
		return TrackIndex;
	}

	return INDEX_NONE;
}

bool UAnimSequenceTransformProviderDataInstance::UpdateAutoPlayTrack(int32 TrackIndex, const FAnimSequenceTrackAutoPlayData& Data)
{
	FAnimSequenceTrackPackedData PackedData = FAnimSequenceTrackPackedData::Pack(Data);

	if (Sequences.IsValidIndex(Data.SequenceIndex))
	{
		PackedData.Wrap(GetSequencePlayLength(Data.SequenceIndex));
		if (Tracks.UpdateTrack(TrackIndex, PackedData))
		{
			MarkOwnerRenderStateDirty();
			return true;
		}
	}

	return false;
}

bool UAnimSequenceTransformProviderDataInstance::UpdateManualTrack(int32 TrackIndex, const FAnimSequenceTrackManualData& Data)
{
	FAnimSequenceTrackPackedData PackedData = FAnimSequenceTrackPackedData::Pack(Data);

	if (Sequences.IsValidIndex(Data.SequenceIndex))
	{
		PackedData.Wrap(GetSequencePlayLength(Data.SequenceIndex));
		if (Tracks.UpdateTrack(TrackIndex, PackedData))
		{
			MarkOwnerRenderStateDirty();
			return true;
		}
	}

	return false;
}

bool UAnimSequenceTransformProviderDataInstance::DeallocateTrack(int32 TrackIndex)
{
	if (Tracks.DeallocateTrack(TrackIndex))
	{
		MarkOwnerRenderStateDirty();
		return true;
	}
	return false;
}

bool UAnimSequenceTransformProviderDataInstance::SetLoopMode(int32 TrackIndex, EAnimSequenceTrackLoopMode LoopMode)
{
	if (Tracks.IsActiveIndex(TrackIndex))
	{
		Tracks.GetData(TrackIndex).SetLoopMode(LoopMode);
		Tracks.SetDirty(TrackIndex);
		MarkOwnerRenderStateDirty();
		return true;
	}

	return false;
}

bool UAnimSequenceTransformProviderDataInstance::SetPlayRate(int32 TrackIndex, float PlayRate)
{
	if (Tracks.IsActiveIndex(TrackIndex))
	{
		Tracks.GetData(TrackIndex).SetPlayRate(PlayRate);
		Tracks.SetDirty(TrackIndex);
		MarkOwnerRenderStateDirty();
		return true;
	}

	return false;
}

float UAnimSequenceTransformProviderDataInstance::GetPlayRate(int32 TrackIndex) const
{
	if (Tracks.IsActiveIndex(TrackIndex))
	{
		return Tracks.GetData(TrackIndex).GetPlayRate();
	}
	return 1.0f;
}

EAnimSequenceTrackLoopMode UAnimSequenceTransformProviderDataInstance::GetLoopMode(int32 TrackIndex) const
{
	if (Tracks.IsActiveIndex(TrackIndex))
	{
		return Tracks.GetData(TrackIndex).GetLoopMode();
	}
	return EAnimSequenceTrackLoopMode::Loop;
}

int32 UAnimSequenceTransformProviderDataInstance::GetTrackSequenceIndex(int32 TrackIndex) const
{
	if (Tracks.IsActiveIndex(TrackIndex))
	{
		return Tracks.GetData(TrackIndex).GetSequenceIndex();
	}
	return INDEX_NONE;
}

// Copyright Epic Games, Inc. All Rights Reserved.

#include "Animation/AnimSequenceTransformProviderData.h"
#include "SkinningSceneExtensionProxy.h"
#include "Components/InstancedSkinnedMeshComponent.h"
#include "Animation/SkeletonRemapping.h"
#include "Animation/SkeletonRemappingRegistry.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "SceneInterface.h"
#include "UObject/UObjectThreadContext.h"
#include "UObject/FortniteMainBranchObjectVersion.h"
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

#define LOCTEXT_NAMESPACE "AnimSequenceTranformProviderData"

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

	constexpr uint32 HasPreviousPositionShift = AutoPlayShift + AutoPlayBits;
	constexpr uint32 HasPreviousPositionBits = 1;
	constexpr uint32 HasPreviousPositionMask = MakeBitMask(HasPreviousPositionBits);

	uint32 PackedBits;
	if (Ar.IsSaving())
	{
		const uint8 bManual = !bAutoPlay;

		PackedBits =
			(SequenceIndex & SequenceIndexMask)
			| ((LoopMode & LoopModeMask) << LoopModeShift)
			| ((bAutoPlay & AutoPlayMask) << AutoPlayShift)
			| ((bManual & bHasPreviousPosition & HasPreviousPositionMask) << HasPreviousPositionShift);
		Ar << PackedBits;

		if (bAutoPlay)
		{
			Ar << Auto.Position;
			Ar << Auto.PlayRate;
			Ar << Auto.BlendTime;
		}
		else
		{
			Ar << Manual.Position;
			Ar << Manual.PreviousPosition;
		}
	}
	else
	{
		Ar << PackedBits;
		SequenceIndex = PackedBits & SequenceIndexMask;
		LoopMode = (PackedBits >> LoopModeShift) & LoopModeMask;
		bAutoPlay = (PackedBits >> AutoPlayShift) & AutoPlayMask;
		bHasPreviousPosition = (PackedBits >> HasPreviousPositionShift) & HasPreviousPositionMask;
		PatchFlags = static_cast<uint32>(EAnimSequenceTrackPatchFlags::All);

		if (Ar.CustomVer(FFortniteMainBranchObjectVersion::GUID) >= FFortniteMainBranchObjectVersion::AnimSequenceTrackTimestamps)
		{
			if (bAutoPlay)
			{
				Ar << Auto.Position;
				Ar << Auto.PlayRate;
				Ar << Auto.BlendTime;
				Auto.PreviousPosition = Auto.Position;
			}
			else
			{
				Ar << Manual.Position;
				Ar << Manual.PreviousPosition;
			}
		}
		else
		{
			float Position;
			Ar << Position;

			if (bAutoPlay)
			{
				Auto.Position = Position;
				Auto.PreviousPosition = Auto.Position;
				Ar << Auto.PlayRate;
				Ar << Auto.BlendTime;
			}
			else
			{
				Manual.Position = Position;
				Ar << Manual.PreviousPosition;
			}
		}
	}
}

///////////////////////////////////////////////////////////////////////////////////////////////////

void FAnimSequenceTrackRenderData::Patch(const FAnimSequenceTrackPackedData& Data, double WorldTime, bool bWasActive)
{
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
	// Patching the entire struct. Starts a new animation.
	else
	{
		if (Data.GetBlendTime() <= 0.0f || !bWasActive || !CVarAnimSequenceTransformProviderBlending.GetValueOnRenderThread())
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

	Source.ResetPatchFlags();
	Target.ResetPatchFlags();
}

void FAnimSequenceTrackRenderData::Tick(float DeltaTime, float SourcePosition, float TargetPosition)
{
	const float BlendTime = Target.GetBlendTime();

	if (BlendTime > 0.0f && BlendWeight < 1.0f && CVarAnimSequenceTransformProviderBlending.GetValueOnRenderThread())
	{
		BlendWeight += DeltaTime / BlendTime;

		if (BlendWeight >= 1.0f)
		{
			BlendWeight = 0.0f;
			Source = Target;
		}
	}

	Source.Tick(SourcePosition);
	Target.Tick(TargetPosition);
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

void FAnimSequenceTransformProviderRenderData::Patch(FAnimSequenceTrackPool::FPatch&& Patch, double WorldTime)
{
	if (Patch.GetNumTracks() != Tracks.GetNumTracks())
	{
		for (FInstancedSkinningSceneExtensionProxy* Proxy : Proxies)
		{
			Proxy->SetUniqueAnimationCount(Patch.GetNumTracks());
		}
	}

	Tracks.Patch<FAnimSequenceTrackPackedData>(MoveTemp(Patch), [WorldTime](FAnimSequenceTrackRenderData& Dst, const FAnimSequenceTrackPackedData& Src, bool bWasActive)
	{
		Dst.Patch(Src, WorldTime, bWasActive);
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
		Data.Position = Sequence.Position;
		Data.PlayRate = Sequence.PlayRate;

		TrackAllocator->AllocateTrack(FAnimSequenceTrackPackedData::Pack(Data, 0.0));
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

	// Any disabled parent in the chain disables the child.
	for (const UAnimSequenceTransformProviderData* Current = this; Current; Current = Current->ParentProvider)
	{
		if (!Current->bEnabled)
		{
			return false;
		}
	}

	return true;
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
	return CachedData.SequenceBounds.Num() > 0;
}

bool UAnimSequenceTransformProviderData::GetAnimationBounds(uint32 AnimationIndex, FRenderBounds& OutBounds) const
{
	if (AnimationIndex < uint32(CachedData.SequenceBounds.Num()))
	{
		OutBounds = CachedData.SequenceBounds[AnimationIndex];
		return true;
	}
	return false;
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

USkinnedAsset* UAnimSequenceTransformProviderData::GetSkinnedAsset() const
{
	return SkinnedAsset;
}

const TArray<FAnimSequenceTransformProviderSequence>& UAnimSequenceTransformProviderData::GetSequences() const
{
	return Sequences;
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
		return 0.0;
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
	constexpr int32 MaxDepth = 8;
	int32 Depth = 0;
	UAnimSequenceTransformProviderData* Current = this;
	for (; Current->ParentProvider && Depth < MaxDepth; ++Depth)
	{
		Current = Current->ParentProvider;
	}
	ensureMsgf(Depth != MaxDepth, TEXT("UAnimSequenceTransformProvider '%s' either has too deep of a hierarchy or is a circular reference."), *GetPathName());
	return Current;
}

void UAnimSequenceTransformProviderData::SetParentProvider(UAnimSequenceTransformProviderData* ProviderData)
{
	ParentProvider = ProviderData;

	if (ParentProvider)
	{
		Sequences = ProviderData->Sequences;
	}
	else
	{
		Sequences.Empty();
	}
}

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
}

void UAnimSequenceTransformProviderData::PreSave(FObjectPreSaveContext SaveContext)
{
	Super::PreSave(SaveContext);

	if (ParentProvider)
	{
		Sequences.Empty();
	}
}

void UAnimSequenceTransformProviderData::PostSaveRoot(FObjectPostSaveRootContext SaveContext)
{
	Super::PostSaveRoot(SaveContext);

	if (ParentProvider)
	{
		Sequences = ParentProvider->GetSequences();
	}
}

void UAnimSequenceTransformProviderData::PostLoad()
{
	Super::PostLoad();

	if (ParentProvider && IsValid(ParentProvider))
	{
		Sequences = ParentProvider->GetSequences();
	}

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

	if (!IsTemplate() && !FUObjectThreadContext::Get().IsRoutingPostLoad)
	{
		MarkPackageDirty();
	}

	if (PropertyChangedEvent.GetPropertyName() == GET_MEMBER_NAME_CHECKED(UAnimSequenceTransformProviderData, ParentProvider))
	{
		if (ParentProvider)
		{
			if (UAnimSequenceTransformProviderDataInstance* Provider = Cast<UAnimSequenceTransformProviderDataInstance>(ParentProvider))
			{
				FMessageDialog::Open(
					EAppMsgType::Ok,
					NSLOCTEXT("AnimSequenceTransformProvider", "ParentNotInstance", "AnimSequenceTransformProviderDataInstance cannot be set as a parent.")
				);
				ParentProvider = nullptr;
			}

			UAnimSequenceTransformProviderData* Current = ParentProvider;
			while (Current)
			{
				if (Current == this)
				{
					FMessageDialog::Open(
						EAppMsgType::Ok,
						NSLOCTEXT("AnimSequenceTransformProvider", "CircularReferences", "Setting this parent provider creates a circular reference.")
					);
					ParentProvider = nullptr;
					break;
				}
				Current = Current->ParentProvider;
			}
		}

		SetParentProvider(ParentProvider);
	}

	// Propagate Sequences changes to all children.
	TArray<TPair<int32, UAnimSequenceTransformProviderData*>> ChildrenByDepth;

	ForEachObjectOfClass(UAnimSequenceTransformProviderData::StaticClass(), [&ChildrenByDepth](UObject* Obj)
	{
		if (UAnimSequenceTransformProviderData* Provider = Cast<UAnimSequenceTransformProviderData>(Obj))
		{
			if (Provider->ParentProvider)
			{
				int32 Depth = 0;
				UAnimSequenceTransformProviderData* Current = Provider->ParentProvider;
				while (Current)
				{
					++Depth;
					Current = Current->ParentProvider;
				}
				ChildrenByDepth.Emplace(Depth, Provider);
			}
		}
	});

	ChildrenByDepth.Sort([](const auto& A, const auto& B) { return A.Key < B.Key; });

	for (const auto& Pair : ChildrenByDepth)
	{
		Pair.Value->SetParentProvider(Pair.Value->ParentProvider);
		Pair.Value->BeginCacheDerivedData(GetTargetPlatformManagerRef().GetRunningTargetPlatform());
	}

	BeginCacheDerivedData(GetTargetPlatformManagerRef().GetRunningTargetPlatform());

	// Mark render state dirty for components which reference it.
	FObjectCacheContextScope ObjectCacheScope;
	for (UInstancedSkinnedMeshComponent* Component : ObjectCacheScope.GetContext().GetInstancedSkinnedMeshComponents(GetRootTransformProvider()))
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
		UE_LOG(LogAnimation, Warning, TEXT("CreateFromAnimBankData: Asset already exists at %s"), *NewAssetPath);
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
	NewProviderData->MarkPackageDirty();
	FAssetRegistryModule::AssetCreated(NewProviderData);
	return NewProviderData;
}

EDataValidationResult UAnimSequenceTransformProviderData::IsDataValid(FDataValidationContext& Context) const
{
	EDataValidationResult Result = Super::IsDataValid(Context);

	for (const FAnimSequenceTransformProviderSequence& Sequence : Sequences)
	{
		if (Sequence.Sequence == nullptr)
		{
			Context.AddError(FText::Format(LOCTEXT("NullSequence",
				"AnimSequenceTransformProvider {0} invalid null sequence."),
				FText::FromString(GetPathName())
			));
			Result = EDataValidationResult::Invalid;
			continue;
		}

		const USkeleton* SourceSkeleton = Sequence.Sequence->GetSkeleton();

		if (SourceSkeleton == nullptr)
		{
			Context.AddError(FText::Format(LOCTEXT("NullSourceSkeleton",
				"AnimSequenceTransformProvider {0} sequence {1} has a null skeleton."),
				FText::FromString(GetPathName()),
				FText::FromString(Sequence.Sequence->GetPathName())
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
						FText::FromString(Sequence.Sequence->GetPathName()),
						FText::FromString(SourceSkeleton->GetPathName()),
						FText::FromString(SkinnedAsset->GetPathName())
					));
					Result = EDataValidationResult::Invalid;
					continue;
				}
			}
		}
	}

	return Result;
}

#endif // WITH_EDITOR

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

void UAnimSequenceTransformProviderDataInstance::SetParentProvider(UAnimSequenceTransformProviderData* ProviderData)
{
	Super::SetParentProvider(ProviderData);

	if (ProviderData)
	{
		SkinnedAsset = ProviderData->SkinnedAsset;
		bEnabled     = ProviderData->bEnabled;
	}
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

bool UAnimSequenceTransformProviderDataInstance::HasAnimationBounds() const
{
	return ParentProvider->CachedData.SequenceBounds.Num() > 0;
}

bool UAnimSequenceTransformProviderDataInstance::GetAnimationBounds(uint32 TrackIndex, FRenderBounds& OutBounds) const
{
	if (Tracks.IsActiveIndex(TrackIndex))
	{
		const int32 SequenceIndex = Tracks.GetData(TrackIndex).GetSequenceIndex();
		if (SequenceIndex < ParentProvider->CachedData.SequenceBounds.Num())
		{
			OutBounds = ParentProvider->CachedData.SequenceBounds[SequenceIndex];
			return true;
		}
	}
	return false;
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

	if (bNeedsPostLoadInit)
	{
		const double WorldTime = GetWorldTime();

		Tracks.EnumerateActiveTracks([&](int32 TrackIndex)
		{
			Tracks.GetData(TrackIndex).PostLoad(WorldTime);
			Tracks.SetDirty(TrackIndex);
		});

		bNeedsPostLoadInit = false;
	}

	bPendingRenderStateDirty = false;

	if (Tracks.GetNumDirtyTracks() > 0)
	{
		FAnimSequenceTrackPool::FPatch Patch = Tracks.Finalize([] (FAnimSequenceTrackPackedData& Data)
		{
			Data.ResetPatchFlags();
		});

		ENQUEUE_RENDER_COMMAND(AnimSequenceDataInstanceSubmit)([&RenderData = *RenderData, Patch = MoveTemp(Patch), WorldTime = GetWorldTime()](FRHICommandList&) mutable
		{
			RenderData.Patch(MoveTemp(Patch), WorldTime);
		});
	}
}

void UAnimSequenceTransformProviderDataInstance::Serialize(FArchive& Ar)
{
	Ar.UsingCustomVersion(FFortniteMainBranchObjectVersion::GUID);
	Super::Serialize(Ar);
	Tracks.Serialize(Ar);

	if (Ar.IsLoading())
	{
		bNeedsPostLoadInit = true;
	}
}

int32 UAnimSequenceTransformProviderDataInstance::AllocateAutoPlayTrack(const FAnimSequenceTrackAutoPlayData& Data)
{
	if (Sequences.IsValidIndex(Data.SequenceIndex))
	{
		int32 TrackIndex = Tracks.AllocateTrack(FAnimSequenceTrackPackedData::Pack(Data, GetWorldTime()));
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
	if (Sequences.IsValidIndex(Data.SequenceIndex))
	{
		int32 TrackIndex = Tracks.AllocateTrack(FAnimSequenceTrackPackedData::Pack(Data, GetSequencePlayLength(Data.SequenceIndex)));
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
	if (Sequences.IsValidIndex(Data.SequenceIndex))
	{
		if (Tracks.UpdateTrack(TrackIndex, FAnimSequenceTrackPackedData::Pack(Data, GetWorldTime())))
		{
			MarkOwnerRenderStateDirty();
			return true;
		}
	}

	return false;
}

bool UAnimSequenceTransformProviderDataInstance::UpdateManualTrack(int32 TrackIndex, const FAnimSequenceTrackManualData& Data)
{
	if (Sequences.IsValidIndex(Data.SequenceIndex))
	{
		if (Tracks.UpdateTrack(TrackIndex, FAnimSequenceTrackPackedData::Pack(Data, GetSequencePlayLength(Data.SequenceIndex))))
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
		FAnimSequenceTrackPackedData& Data = Tracks.GetData(TrackIndex);
		if (Data.IsAutoPlay())
		{
			Data.SetPlayRate(PlayRate, GetWorldTime());
			Tracks.SetDirty(TrackIndex);
			MarkOwnerRenderStateDirty();
			return true;
		}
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

int32 UAnimSequenceTransformProviderDataInstance::GetSequenceIndex(int32 TrackIndex) const
{
	if (Tracks.IsActiveIndex(TrackIndex))
	{
		return Tracks.GetData(TrackIndex).GetSequenceIndex();
	}

	return INDEX_NONE;
}

float UAnimSequenceTransformProviderDataInstance::GetPosition(int32 TrackIndex) const
{
	if (Tracks.IsActiveIndex(TrackIndex))
	{
		const FAnimSequenceTrackPackedData& PackedData = Tracks.GetData(TrackIndex);
		const float SequenceLength = GetSequencePlayLength(PackedData.GetSequenceIndex());
		return PackedData.GetPosition(GetWorldTime(), SequenceLength);
	}

	return 0.0f;
}

#undef LOCTEXT_NAMESPACE
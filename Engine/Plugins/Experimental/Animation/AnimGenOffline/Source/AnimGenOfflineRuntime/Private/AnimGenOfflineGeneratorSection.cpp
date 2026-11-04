// Copyright Epic Games, Inc. All Rights Reserved.

#include "AnimGenOfflineGeneratorSection.h"
#include "AnimGenOfflineCharacterCondition.h"
#include "AnimGenOfflineGeneratorTrack.h"
#include "AnimGenOfflineFrameData.h"
#include "AnimGenOfflinePoseGenerator.h"
#include "AnimGenOfflineGeneratorComponentTypes.h"
#include "AnimGenOfflineLog.h"
#include "AnimMixerComponentTypes.h"
#include "Logging/StructuredLog.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "MovieSceneTracksComponentTypes.h"
#include "MovieScene.h"
#include "MovieSceneSequence.h"
#include "EvaluationVM/EvaluationVM.h"
#include "EvaluationVM/Tasks/DecompressionTools.h"
#include "AnimGenOfflineVersion.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(AnimGenOfflineGeneratorSection)

#define LOCTEXT_NAMESPACE "AnimGenOfflineGeneratorSection"

UAnimGenOfflineGeneratorSection::UAnimGenOfflineGeneratorSection(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	BlendType = EMovieSceneBlendType::Absolute;
	EvalOptions.CompletionMode = EMovieSceneCompletionMode::RestoreState;

	const UMovieSceneSequence* OuterSequence = GetTypedOuter<UMovieSceneSequence>();
	if (OuterSequence && OuterSequence->GetMovieScene())
	{
		const FFrameRate TickResolution = OuterSequence->GetMovieScene()->GetTickResolution();
		const FFrameRate DisplayRate = OuterSequence->GetMovieScene()->GetDisplayRate();
		const FFrameTime EndTime = ConvertFrameTime(FFrameTime(5), DisplayRate, TickResolution);
		SectionRange.Value = TRange<FFrameNumber>(FFrameNumber(0), EndTime.FrameNumber);
	}

	MixedAnimationTarget = TInstancedStruct<FMovieSceneMixedAnimationTarget>::Make();
	UAnimGenOfflineGeneratorSection::CacheChannelProxy();
}

void UAnimGenOfflineGeneratorSection::Serialize(FArchive& Ar)
{
#if WITH_EDITORONLY_DATA
	UAnimGenOfflinePoseGenerator* PoseGeneratorBackup = PoseGenerator;
	UAnimGenOfflineTrajectoryGenerator* TrajectoryGeneratorBackup = TrajectoryGenerator;
	const FSoftObjectPath OutputAssetBackup = OutputAsset;
#endif

	// Scope guard: restore any backed up stripped data on exit.
	bool bProcessedDataOnCook = false;
	ON_SCOPE_EXIT
		{
			if (bProcessedDataOnCook)
			{
#if WITH_EDITORONLY_DATA
				PoseGenerator = PoseGeneratorBackup;
				TrajectoryGenerator = TrajectoryGeneratorBackup;
				PoseGeneratorBackup = nullptr;
				TrajectoryGeneratorBackup = nullptr;
#endif
			}

#if WITH_EDITORONLY_DATA
			if (Ar.IsSaving() && Ar.IsPersistent())
			{
				OutputAsset = OutputAssetBackup;
			}
#endif
		};

	// Strip out the pose and trajectory generators on cook. The values were already captured at the top of the function.
#if WITH_EDITOR
	if (Ar.IsSaving() && Ar.IsCooking())
	{
		bProcessedDataOnCook = true;
		PoseGenerator = nullptr;
		TrajectoryGenerator = nullptr;
	}
#endif

	// Only mirror into the path on a package save. The transaction buffer also saves, and the recorded
	// bytes would keep an empty OutputAsset that undo then restores.
#if WITH_EDITORONLY_DATA
	if (Ar.IsSaving() && Ar.IsPersistent())
	{
		OutputAssetPath = OutputAsset.ToString();
		OutputAsset.Reset();
	}
#endif

	Super::Serialize(Ar);
	Ar.UsingCustomVersion(UE::AnimGenOffline::FAnimGenOfflineVersion::GUID);
}

#if WITH_EDITOR
bool UAnimGenOfflineGeneratorSection::Modify(bool bAlwaysMarkDirty)
{
	const bool bSavedToTransactionBuffer = Super::Modify(bAlwaysMarkDirty);

#if WITH_EDITORONLY_DATA
	// Sequencer resolves the owner of every registered channel to this section, so a key add, move, delete,
	// paste or key editor edit never reaches the generator that stores the channel. Record it here as well.
	if (PoseGenerator)
	{
		// Older assets and generators created with NewObject may lack RF_Transactional, which makes Modify do nothing.
		PoseGenerator->SetFlags(RF_Transactional);
		PoseGenerator->Modify(bAlwaysMarkDirty);
	}
#endif

	return bSavedToTransactionBuffer;
}
#endif

void UAnimGenOfflineGeneratorSection::PostLoad()
{
	Super::PostLoad();
	if (HasExplicitMainMesh() && AnimSequence && !AnimSequenceCharacterIdentity.IsEmpty())
	{
		UAnimGenOfflineCharacterCondition::Install(*this, *this, AnimSequenceCharacterIdentity);
	}
	OutputAsset = OutputAssetPath;

#if WITH_EDITORONLY_DATA
	// Clamp the separately serialized active index against Variations and refresh mirrored data if the index changes.
	// PostLoad retains the saved animation. A changed selection requires another bake before it matches the restored mirror.
	if (Variations.IsEmpty())
	{
		ActiveVariationIndex = 0;
		BakedVariationIndex = 0;
	}
	else
	{
		const int32 ClampedVariationIndex = FMath::Clamp(ActiveVariationIndex, 0, Variations.Num() - 1);
		if (ClampedVariationIndex != ActiveVariationIndex)
		{
			UE_LOGFMT(LogAnimGenOffline, Warning,
				"UAnimGenOfflineGeneratorSection::PostLoad() - Active variation index {ActiveVariationIndex} is outside the {NumVariations} stored variations of '{SectionName}'. Clamping to {ClampedVariationIndex}, switch variations or regenerate to re-bake the animation.",
				ActiveVariationIndex, Variations.Num(), GetName(), ClampedVariationIndex);
			ActiveVariationIndex = ClampedVariationIndex;
			FrameData = Variations[ClampedVariationIndex].FrameData;
			FootContactDebugData = Variations[ClampedVariationIndex].FootContactDebugData;

			// The selected variation no longer matches the stored animation. Clear its bake index so the picker can bake it again.
			BakedVariationIndex = INDEX_NONE;
		}
		else if (!Variations.IsValidIndex(BakedVariationIndex))
		{
			BakedVariationIndex = INDEX_NONE;
		}
	}
#endif

	CacheChannelProxy();
#if WITH_EDITOR
	UpdateGenerationWarnings();
#endif
}

#if WITH_EDITOR
void UAnimGenOfflineGeneratorSection::SetNeedsRegenerate(bool bInNeedsRegenerate)
{
	bNeedsRegenerate = bInNeedsRegenerate;
	if (bInNeedsRegenerate)
	{
		InputEditSerial++;
		UpdateGenerationWarnings();
	}
}

FAnimGenOfflineMainMeshConfigurationState UAnimGenOfflineGeneratorSection::CaptureMainMeshConfiguration() const
{
	FAnimGenOfflineMainMeshConfigurationState State;
	State.MainMeshBinding = MainMeshBinding;
	State.MainMeshLocator = MainMeshLocator;
	State.MainMeshToActor = MainMeshToActor;
	State.InputEditSerial = InputEditSerial;
	State.bHasExplicitMainMesh = bHasExplicitMainMesh;
	State.bMainMeshRequiresBake = bMainMeshRequiresBake;
	State.bNeedsRegenerate = bNeedsRegenerate;
	return State;
}

void UAnimGenOfflineGeneratorSection::RestoreMainMeshConfiguration(const FAnimGenOfflineMainMeshConfigurationState& State)
{
	MainMeshBinding = State.MainMeshBinding;
	MainMeshLocator = State.MainMeshLocator;
	MainMeshToActor = State.MainMeshToActor;
	InputEditSerial = State.InputEditSerial;
	bHasExplicitMainMesh = State.bHasExplicitMainMesh;
	bMainMeshRequiresBake = State.bMainMeshRequiresBake;
	bNeedsRegenerate = State.bNeedsRegenerate;
	UpdateGenerationWarnings();
	MarkAsChanged();
}

void UAnimGenOfflineGeneratorSection::UpdateGenerationWarnings()
{
	GenerationWarnings.Reset();
	bGenerationBlocked = false;
	if (PoseGenerator)
	{
		PoseGenerator->AnalyzeWarnings(*this, GenerationWarnings);
	}
	if (GenerationWarnings.IsEmpty())
	{
		GenerationWarningText = FText::GetEmpty();
		return;
	}
	TArray<FText> Messages;
	Messages.Reserve(GenerationWarnings.Num());
	for (const FAnimGenOfflineGenerationWarning& Warning : GenerationWarnings)
	{
		bGenerationBlocked |= Warning.bBlocksGeneration;
		Messages.Add(Warning.Message);
	}
	GenerationWarningText = FText::Join(FText::FromString(TEXT("\n")), Messages);
}

TConstArrayView<FAnimGenOfflineGenerationWarning> UAnimGenOfflineGeneratorSection::GetGenerationWarnings() const
{
	return GenerationWarnings;
}

const FText& UAnimGenOfflineGeneratorSection::GetGenerationWarningText() const
{
	return GenerationWarningText;
}

bool UAnimGenOfflineGeneratorSection::CanGenerateAnimation() const
{
	return PoseGenerator != nullptr && !bGenerationBlocked;
}

void UAnimGenOfflineGeneratorSection::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FProperty* Property = PropertyChangedEvent.Property;
	if (!Property)
	{
		return;
	}

	if (Property->GetFName() == GetPoseGeneratorPropertyName())
	{
		CacheChannelProxy();
	}

	UpdateGenerationWarnings();
	OnPostEditChangeProperty().Broadcast(PropertyChangedEvent);
}

void UAnimGenOfflineGeneratorSection::PostEditChangeChainProperty(FPropertyChangedChainEvent& PropertyChangedEvent)
{
	// Edits inside PoseGenerator arrive with the property chain head pointing at PoseGenerator.
	// Use the edited leaf to distinguish nested property changes from generator replacement.
	const FEditPropertyChain::TDoubleLinkedListNode* HeadNode = PropertyChangedEvent.PropertyChain.GetHead();
	const FEditPropertyChain::TDoubleLinkedListNode* TailNode = PropertyChangedEvent.PropertyChain.GetTail();
	if (HeadNode && TailNode && HeadNode != TailNode
		&& HeadNode->GetValue() && HeadNode->GetValue()->GetFName() == GetPoseGeneratorPropertyName())
	{
		FProperty* LeafProperty = TailNode->GetValue();
		FProperty* MemberProperty = HeadNode->GetNextNode() ? HeadNode->GetNextNode()->GetValue() : LeafProperty;
		PropertyChangedEvent.Property = LeafProperty;
		PropertyChangedEvent.MemberProperty = MemberProperty;
		PropertyChangedEvent.PropertyChain.SetActivePropertyNode(LeafProperty);
		PropertyChangedEvent.PropertyChain.SetActiveMemberPropertyNode(MemberProperty);
	}

	Super::PostEditChangeChainProperty(PropertyChangedEvent);
}

void UAnimGenOfflineGeneratorSection::PostEditUndo()
{
	Super::PostEditUndo();
	if (HasExplicitMainMesh() && AnimSequence && !AnimSequenceCharacterIdentity.IsEmpty())
	{
		UAnimGenOfflineCharacterCondition::Install(*this, *this, AnimSequenceCharacterIdentity);
	}

#if WITH_EDITORONLY_DATA
	ReconciledTargetChannelKeys.Reset();

	// Restore a missing export target from the saved output path after undo, using the same recovery as PostLoad.
	if (OutputAsset.IsNull() && !OutputAssetPath.IsEmpty())
	{
		OutputAsset = OutputAssetPath;
	}
#endif
	UpdateGenerationWarnings();
}
#endif

EMovieSceneChannelProxyType UAnimGenOfflineGeneratorSection::CacheChannelProxy()
{
	FMovieSceneChannelProxyData Channels;

	// Always add a weight channel.
#if WITH_EDITOR
	FMovieSceneChannelMetaData MetaData("Weight", LOCTEXT("WeightChannelName", "Weight"));
	MetaData.bCanCollapseToTrack = false;
	Channels.Add(Weight, MetaData, TMovieSceneExternalValue<float>());
#else
	Channels.Add(Weight);
#endif

	// Let the generator register its channels.
#if WITH_EDITORONLY_DATA
	if (PoseGenerator)
	{
		PoseGenerator->RegisterChannels(Channels);
	}
#endif

	ChannelProxy = MakeShared<FMovieSceneChannelProxy>(MoveTemp(Channels));
	return EMovieSceneChannelProxyType::Dynamic;
}

#if WITH_EDITOR
UAnimGenOfflinePoseGenerator* UAnimGenOfflineGeneratorSection::GetPoseGenerator() const
{
	return PoseGenerator.Get();
}

UAnimGenOfflineTrajectoryGenerator* UAnimGenOfflineGeneratorSection::GetTrajectoryGenerator() const
{
	return TrajectoryGenerator.Get();
}

void UAnimGenOfflineGeneratorSection::SetSourceCharacterFavoriteId(FName InFavoriteId)
{
	Modify();
	SourceCharacterFavoriteId = InFavoriteId;
}

FName UAnimGenOfflineGeneratorSection::GetSourceCharacterFavoriteId() const
{
	return SourceCharacterFavoriteId;
}
#endif

UAnimSequence* UAnimGenOfflineGeneratorSection::GetAnimSequence() const
{
	return AnimSequence.Get();
}

const FString& UAnimGenOfflineGeneratorSection::GetAnimSequenceCharacterIdentity() const
{
	return AnimSequenceCharacterIdentity;
}

UMovieScene* UAnimGenOfflineGeneratorSection::GetMovieScene() const
{
	// The outer chain reaches the movie scene whether or not the owning track has an object binding.
	return GetTypedOuter<UMovieScene>();
}

float UAnimGenOfflineGeneratorSection::GetDurationInSeconds() const
{
	const TRange<FFrameNumber> Range = GetRange();
	if (!GetMovieScene() || !Range.HasLowerBound() || !Range.HasUpperBound())
	{
		return -1.0f;
	}

	const int32 StartFrame = Range.GetLowerBoundValue().Value;
	const int32 EndFrame = Range.GetUpperBoundValue().Value;
	const int32 DurationInFrames = EndFrame - StartFrame;

	return GetMovieScene()->GetTickResolution().AsSeconds(DurationInFrames);
}

bool UAnimGenOfflineGeneratorSection::GetIncludeInBatchExport() const
{
	return bIncludeInBatchExport;
}

bool UAnimGenOfflineGeneratorSection::GetExportStartAtOrigin() const
{
	return bStartAtOrigin;
}

const FSoftObjectPath& UAnimGenOfflineGeneratorSection::GetExportOutputAssetPath() const
{
	return OutputAsset;
}

const FString& UAnimGenOfflineGeneratorSection::GetOutputAssetPath() const
{
	return OutputAssetPath;
}

void UAnimGenOfflineGeneratorSection::CreateAnimSequence()
{
	if (!AnimSequence)
	{
		AnimSequence = NewObject<UAnimSequence>(this);
	}
}

void UAnimGenOfflineGeneratorSection::SetAnimSequence(UAnimSequence& InAnimSequence)
{
#if WITH_EDITORONLY_DATA
	SetAnimSequence(InAnimSequence, FrameData.CharacterIdentity);
#else
	SetAnimSequence(InAnimSequence, FString());
#endif
}

void UAnimGenOfflineGeneratorSection::SetAnimSequence(UAnimSequence& InAnimSequence, const FString& CharacterIdentity)
{
	check(IsInGameThread());
	check(InAnimSequence.GetOuter() == this);
#if WITH_EDITOR
	check(!InAnimSequence.IsCompressedDataOutOfDate());
#endif
#if WITH_EDITOR
	UAnimSequence* PreviousAnimation = AnimSequence;
#endif
	bMainMeshRequiresBake = false;
	AnimSequenceCharacterIdentity = CharacterIdentity;
	if (HasExplicitMainMesh())
	{
		UAnimGenOfflineCharacterCondition::Install(*this, *this, AnimSequenceCharacterIdentity);
	}
	AnimSequence = &InAnimSequence;
	MarkAsChanged();
#if WITH_EDITOR
	if (PreviousAnimation != nullptr && PreviousAnimation != &InAnimSequence)
	{
		OnAnimationRetired().Broadcast(PreviousAnimation);
	}
#endif
}

#if WITH_EDITOR
UAnimGenOfflineGeneratorSection::FAnimationRetired& UAnimGenOfflineGeneratorSection::OnAnimationRetired()
{
	static FAnimationRetired Delegate;
	return Delegate;
}

void UAnimGenOfflineGeneratorSection::ClearAnimSequence()
{
	check(IsInGameThread());
	UAnimSequence* PreviousAnimation = AnimSequence;
	AnimSequence = nullptr;
	AnimSequenceCharacterIdentity.Reset();
	MarkAsChanged();
	if (PreviousAnimation != nullptr)
	{
		OnAnimationRetired().Broadcast(PreviousAnimation);
	}
}
#endif

void UAnimGenOfflineGeneratorSection::SetExportOutputAssetPath(const FSoftObjectPath& InOutputAsset)
{
	OutputAsset = InOutputAsset;
	OutputAssetPath = InOutputAsset.ToString();
}

void UAnimGenOfflineGeneratorSection::SetStartAtOrigin(bool bStartFirstFrameAtOrigin)
{
	bStartAtOrigin = bStartFirstFrameAtOrigin;
}

void UAnimGenOfflineGeneratorSection::SetIncludeInBatchExport(bool bExportAnimEnabled)
{
	bIncludeInBatchExport = bExportAnimEnabled;
}

bool UAnimGenOfflineGeneratorSection::CheckIfCanExportAnimSequence() const
{
#if WITH_EDITORONLY_DATA
	return bIncludeInBatchExport && !bMainMeshRequiresBake && FrameData.IsValid() && AnimSequence && !OutputAssetPath.IsEmpty();
#else
	return false;
#endif
}

float UAnimGenOfflineGeneratorSection::GetTotalWeightValue(FFrameTime InTime) const
{
	float ManualWeight = 1.0f;
	Weight.Evaluate(InTime, ManualWeight);
	return ManualWeight * EvaluateEasing(InTime);
}

#if WITH_EDITORONLY_DATA
FAnimGenOfflineFrameData& UAnimGenOfflineGeneratorSection::GetFrameData()
{
	return FrameData;
}

const FAnimGenOfflineFrameData& UAnimGenOfflineGeneratorSection::GetFrameData() const
{
	return FrameData;
}

TSoftObjectPtr<UIKRetargeter>& UAnimGenOfflineGeneratorSection::GetRetargeter()
{
	return Retargeter;
}

TSoftObjectPtr<UIKRetargeter>& UAnimGenOfflineGeneratorSection::GetReverseRetargeter()
{
	return ReverseRetargeter;
}
#endif

#if WITH_EDITORONLY_DATA
void UAnimGenOfflineGeneratorSection::SetFootContactDebugData(FAnimGenOfflineFootContactDebugData InFootContactDebugData)
{
	FootContactDebugData = MoveTemp(InFootContactDebugData);
}

const FAnimGenOfflineFootContactDebugData& UAnimGenOfflineGeneratorSection::GetFootContactDebugData() const
{
	return FootContactDebugData;
}

void UAnimGenOfflineGeneratorSection::ClearFootContactDebugData()
{
	FootContactDebugData.Reset();
}

void UAnimGenOfflineGeneratorSection::SetTargetPoseData(FAnimGenOfflineTargetPoseData InData)
{
	TargetPoseData = MoveTemp(InData);
}

const FAnimGenOfflineTargetPoseData& UAnimGenOfflineGeneratorSection::GetTargetPoseData() const
{
	return TargetPoseData;
}

void UAnimGenOfflineGeneratorSection::ClearTargetPoseData()
{
	TargetPoseData.Reset();
}

void UAnimGenOfflineGeneratorSection::SetTargetTransformKeyframes(TArray<FAnimGenOfflineTargetTransformKeyframe>&& InKeyframes)
{
	TargetPoseData.TransformKeyframes = MoveTemp(InKeyframes);
}

void UAnimGenOfflineGeneratorSection::ClearTargetTransformKeyframes()
{
	TargetPoseData.TransformKeyframes.Reset();
}

const FAnimGenOfflineTargetTransformKeyframe* UAnimGenOfflineGeneratorSection::FindTargetTransformKeyframe(FFrameNumber KeyTick) const
{
	return TargetPoseData.TransformKeyframes.FindByPredicate(
		[KeyTick](const FAnimGenOfflineTargetTransformKeyframe& Keyframe)
		{
			return Keyframe.KeyTick == KeyTick;
		});
}

bool UAnimGenOfflineGeneratorSection::SetTargetTransformKeyframe(FFrameNumber KeyTick, const FTransform& NewTransform)
{
	FAnimGenOfflineTargetTransformKeyframe* Keyframe =
		const_cast<FAnimGenOfflineTargetTransformKeyframe*>(FindTargetTransformKeyframe(KeyTick));
	if (Keyframe == nullptr)
	{
		return false;
	}
	Keyframe->Transform = NewTransform;
	return true;
}

void UAnimGenOfflineGeneratorSection::SetRetargetedCharacterMesh(USkeletalMesh* Mesh)
{
	RetargetedCharacterMesh = Mesh;

	// Every fresh bake includes the retargeter IK pass and records true.
	// A false stored stamp makes the existing output require regeneration.
	MarkRetargetedWithIK();
}

const TSoftObjectPtr<USkeletalMesh>& UAnimGenOfflineGeneratorSection::GetRetargetedCharacterMesh() const
{
	return RetargetedCharacterMesh;
}

bool UAnimGenOfflineGeneratorSection::GetRetargetedWithIK() const
{
	return bRetargetedWithIK;
}

void UAnimGenOfflineGeneratorSection::MarkRetargetedWithIK()
{
	bRetargetedWithIK = true;
}

bool UAnimGenOfflineGeneratorSection::MarkTargetPoseTickForRecapture(FFrameNumber KeyTick)
{
	if (TargetPoseData.PendingRecaptureTicks.Contains(KeyTick))
	{
		return false;
	}
	TargetPoseData.PendingRecaptureTicks.Add(KeyTick);
	return true;
}

bool UAnimGenOfflineGeneratorSection::IsTargetPoseTickPendingRecapture(FFrameNumber KeyTick) const
{
	return TargetPoseData.PendingRecaptureTicks.Contains(KeyTick);
}

TMap<uint8, TMap<FKeyHandle, int32>>& UAnimGenOfflineGeneratorSection::GetReconciledTargetChannelKeys()
{
	return ReconciledTargetChannelKeys;
}

bool UAnimGenOfflineGeneratorSection::ShouldShowFootContacts() const
{
	return bShowFootContacts;
}

bool UAnimGenOfflineGeneratorSection::ShouldShowRetargetDebug() const
{
	return bShowRetargetDebug;
}
#endif // WITH_EDITORONLY_DATA

UObject* UAnimGenOfflineGeneratorSection::GetSourceObject() const
{
#if WITH_EDITORONLY_DATA
	return PoseGenerator.Get();
#else
	return nullptr;
#endif
}

UObject* UAnimGenOfflineGeneratorSection::ResolveSkeletalMeshComponentBinding(UObject* InObject)
{
	// Check if we are bound directly to a skeletal mesh component.
	USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(InObject);
	if (SkeletalMeshComponent)
	{
		return SkeletalMeshComponent;
	}

	// Then check to see if we are controlling an actor. If so use its first skeletal mesh component.
	const AActor* Actor = Cast<AActor>(InObject);
	if (!Actor)
	{
		if (const UChildActorComponent* ChildActorComponent = Cast<UChildActorComponent>(InObject))
		{
			Actor = ChildActorComponent->GetChildActor();
		}
	}
	if (Actor)
	{
		return Actor->FindComponentByClass<USkeletalMeshComponent>();
	}
	return nullptr;
}

void UAnimGenOfflineGeneratorSection::SetDurationInSeconds(double Duration)
{
	const TRange<FFrameNumber> CurrentRange = GetRange();
	if (!CurrentRange.HasLowerBound() || !GetMovieScene())
	{
		return;
	}

	const FFrameRate TickResolution = GetMovieScene()->GetTickResolution();
	const int32 DurationInTicks = TickResolution.AsFrameTime(Duration).FloorToFrame().Value;
	const FFrameNumber StartFrame = CurrentRange.GetLowerBoundValue();
	const FFrameNumber NewEndFrame = StartFrame + DurationInTicks;
	SetRange(TRange<FFrameNumber>(StartFrame, NewEndFrame));
}

#if WITH_EDITOR
FAnimGenOfflineGeneratorSectionOnPostEditProperty& UAnimGenOfflineGeneratorSection::OnPostEditChangeProperty()
{
	return PostEditPropertyDelegate;
}

FName UAnimGenOfflineGeneratorSection::GetPoseGeneratorPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UAnimGenOfflineGeneratorSection, PoseGenerator);
}

FName UAnimGenOfflineGeneratorSection::GetTrajectoryGeneratorPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UAnimGenOfflineGeneratorSection, TrajectoryGenerator);
}

FName UAnimGenOfflineGeneratorSection::GetRetargeterPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UAnimGenOfflineGeneratorSection, Retargeter);
}

FName UAnimGenOfflineGeneratorSection::GetReverseRetargeterPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UAnimGenOfflineGeneratorSection, ReverseRetargeter);
}

FName UAnimGenOfflineGeneratorSection::GetOutputAssetPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UAnimGenOfflineGeneratorSection, OutputAsset);
}

FName UAnimGenOfflineGeneratorSection::GetIncludeInBatchExportPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UAnimGenOfflineGeneratorSection, bIncludeInBatchExport);
}

FName UAnimGenOfflineGeneratorSection::GetStartAtOriginPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UAnimGenOfflineGeneratorSection, bStartAtOrigin);
}

FName UAnimGenOfflineGeneratorSection::GetShowFootContactsPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UAnimGenOfflineGeneratorSection, bShowFootContacts);
}

FName UAnimGenOfflineGeneratorSection::GetShowRetargetDebugPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UAnimGenOfflineGeneratorSection, bShowRetargetDebug);
}
#endif // WITH_EDITOR

bool UAnimGenOfflineGeneratorSection::OwnsCharacterActor() const
{
	return bOwnsCharacterActor;
}

void UAnimGenOfflineGeneratorSection::SetOwnsCharacterActor(bool bInOwnsActor)
{
	if (bOwnsCharacterActor != bInOwnsActor)
	{
		Modify();
		bOwnsCharacterActor = bInOwnsActor;
	}
	if (UAnimGenOfflineGeneratorTrack* Track = GetTypedOuter<UAnimGenOfflineGeneratorTrack>())
	{
		if (Track->bOwnsCharacterActor != bInOwnsActor)
		{
			Track->Modify();
			Track->bOwnsCharacterActor = bInOwnsActor;
		}
	}
	if (!bInOwnsActor)
	{
		if (UMovieScene* MovieScene = GetMovieScene())
		{
			const FGuid ActorBinding = GetBindingGuid();
			if (ActorBinding.IsValid())
			{
				MovieScene->TagBinding("AnimGenOfflineAdoptedActor", UE::MovieScene::FFixedObjectBindingID(ActorBinding, MovieSceneSequenceID::Root));
			}
		}
	}
}

bool UAnimGenOfflineGeneratorSection::RequiresMainMeshBake() const
{
	return bMainMeshRequiresBake;
}

bool UAnimGenOfflineGeneratorSection::HasExplicitMainMesh() const
{
	return bHasExplicitMainMesh;
}

const FMovieSceneObjectBindingID& UAnimGenOfflineGeneratorSection::GetMainMeshBinding() const
{
	return MainMeshBinding;
}

const FAnimGenOfflineComponentLocator& UAnimGenOfflineGeneratorSection::GetMainMeshLocator() const
{
	return MainMeshLocator;
}

const FTransform& UAnimGenOfflineGeneratorSection::GetMainMeshToActor() const
{
	return MainMeshToActor;
}

void UAnimGenOfflineGeneratorSection::ConfigureMainMesh(const FGuid& ComponentBinding, const FAnimGenOfflineComponentLocator& Locator, const FTransform& ComponentToActor)
{
	ApplyMainMeshConfiguration(UE::MovieScene::FRelativeObjectBindingID(ComponentBinding), Locator, ComponentToActor);
}

void UAnimGenOfflineGeneratorSection::ApplyMainMeshConfiguration(const FMovieSceneObjectBindingID& ComponentBinding,
	const FAnimGenOfflineComponentLocator& Locator, const FTransform& ComponentToActor)
{
	const auto UpdateSection = [&ComponentBinding, &Locator, &ComponentToActor](UAnimGenOfflineGeneratorSection& Section)
	{
		const bool bTargetChanged = !Section.bHasExplicitMainMesh || Section.MainMeshLocator != Locator || !Section.MainMeshToActor.Equals(ComponentToActor);
		if (!bTargetChanged && Section.MainMeshBinding == ComponentBinding)
		{
			return;
		}
		Section.Modify();
		Section.bHasExplicitMainMesh = true;
		Section.MainMeshBinding = ComponentBinding;
		Section.MainMeshLocator = Locator;
		Section.MainMeshToActor = ComponentToActor;
		if (bTargetChanged)
		{
			Section.bMainMeshRequiresBake |= Section.AnimSequence != nullptr;
#if WITH_EDITOR
			Section.SetNeedsRegenerate(true);
#endif
		}
		Section.MarkAsChanged();
	};
	UAnimGenOfflineGeneratorTrack* OwnerTrack = GetTypedOuter<UAnimGenOfflineGeneratorTrack>();
	TArray<UAnimGenOfflineGeneratorTrack*, TInlineAllocator<4>> CharacterTracks;
	if (OwnerTrack)
	{
		CharacterTracks.Add(OwnerTrack);
		if (const UMovieScene* MovieScene = GetMovieScene())
		{
			for (const FMovieSceneBinding& Binding : MovieScene->GetBindings())
			{
				if (!Binding.GetTracks().Contains(OwnerTrack))
				{
					continue;
				}
				for (UMovieSceneTrack* Track : Binding.GetTracks())
				{
					UAnimGenOfflineGeneratorTrack* CharacterTrack = Cast<UAnimGenOfflineGeneratorTrack>(Track);
					if (CharacterTrack && CharacterTrack != OwnerTrack)
					{
						CharacterTracks.Add(CharacterTrack);
					}
				}
				break;
			}
		}
	}
	for (UAnimGenOfflineGeneratorTrack* Track : CharacterTracks)
	{
		if (!Track)
		{
			continue;
		}
		if (Track->MainMeshBinding != ComponentBinding || Track->MainMeshLocator != Locator || !Track->MainMeshToActor.Equals(ComponentToActor))
		{
			Track->Modify();
			Track->MainMeshBinding = ComponentBinding;
			Track->MainMeshLocator = Locator;
			Track->MainMeshToActor = ComponentToActor;
			Track->MarkAsChanged();
		}
		for (UMovieSceneSection* TrackSection : Track->GetAllSections())
		{
			if (UAnimGenOfflineGeneratorSection* Section = Cast<UAnimGenOfflineGeneratorSection>(TrackSection))
			{
				UpdateSection(*Section);
			}
		}
	}
	UpdateSection(*this);
}

void UAnimGenOfflineGeneratorSection::GetReferencedBindings(TArray<FGuid>& OutBindings)
{
	Super::GetReferencedBindings(OutBindings);
	if (bHasExplicitMainMesh && MainMeshBinding.IsValid())
	{
		OutBindings.Add(MainMeshBinding.GetGuid());
	}
}

void UAnimGenOfflineGeneratorSection::OnBindingIDsUpdated(const TMap<UE::MovieScene::FFixedObjectBindingID, UE::MovieScene::FFixedObjectBindingID>& OldFixedToNewFixedMap,
	FMovieSceneSequenceID LocalSequenceID, TSharedRef<UE::MovieScene::FSharedPlaybackState> SharedPlaybackState)
{
	Super::OnBindingIDsUpdated(OldFixedToNewFixedMap, LocalSequenceID, SharedPlaybackState);
	if (bHasExplicitMainMesh)
	{
		const UE::MovieScene::FFixedObjectBindingID FixedBinding = MainMeshBinding.ResolveToFixed(LocalSequenceID, SharedPlaybackState);
		if (const UE::MovieScene::FFixedObjectBindingID* NewBinding = OldFixedToNewFixedMap.Find(FixedBinding))
		{
			const FMovieSceneObjectBindingID UpdatedBinding = NewBinding->ConvertToRelative(LocalSequenceID, SharedPlaybackState);
			ApplyMainMeshConfiguration(UpdatedBinding, MainMeshLocator, MainMeshToActor);
			SetOwnsCharacterActor(bOwnsCharacterActor);
		}
	}
}

void UAnimGenOfflineGeneratorSection::ImportEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& InParams,
                                                       FImportedEntity* OutImportedEntity)
{
	using namespace UE::MovieScene;
	using namespace UE::AnimGenOffline;

	const FGuid ObjectBindingID = bHasExplicitMainMesh ? MainMeshBinding.GetGuid() : InParams.GetObjectBindingID();
	if (!ObjectBindingID.IsValid() || bMainMeshRequiresBake)
	{
		return;
	}

	if (bHasExplicitMainMesh)
	{
		const UAnimGenOfflineCharacterCondition* Condition = Cast<UAnimGenOfflineCharacterCondition>(ConditionContainer.Condition);
		if (!Condition || !Condition->IsForSource(*this) || !Condition->RequiresGeneratedAnimation() ||
			AnimSequenceCharacterIdentity.IsEmpty() || Condition->GetExpectedIdentity() != AnimSequenceCharacterIdentity)
		{
			return;
		}
	}

	const FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();
	const FAnimGenOfflineGeneratorComponentTypes* AnimGenOfflineComponents = FAnimGenOfflineGeneratorComponentTypes::Get();
	const FMovieSceneTracksComponentTypes* TrackComponents = FMovieSceneTracksComponentTypes::Get();
	const FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();

	FAnimGenOfflineGeneratorComponentData ComponentData;
	ComponentData.AnimSequence = AnimSequence;
	ComponentData.StartFrame = GetInclusiveStartFrame();
#if WITH_EDITORONLY_DATA
	ComponentData.bEvalInPlace = PoseGenerator
		? PoseGenerator->GetAnimateInPlace()
		: false;
#else
	ComponentData.bEvalInPlace = false;
#endif

	TSharedPtr<FAnimGenOfflineGeneratorEvalTask> EvalTask = MakeShared<FAnimGenOfflineGeneratorEvalTask>();
	EvalTask->ComponentData = ComponentData;

	OutImportedEntity->AddBuilder(
		FEntityBuilder()
		.Add(AnimGenOfflineComponents->Generator, ComponentData)
		.Add(BuiltInComponents->GenericObjectBinding, ObjectBindingID)
		.AddConditional(BuiltInComponents->BoundObjectResolver, ResolveSkeletalMeshComponentBinding, !bHasExplicitMainMesh)
		.AddConditional(BuiltInComponents->WeightChannel, &Weight, Weight.HasAnyData())
		.AddTag(TrackComponents->Tags.AnimMixerPoseProducer)
		.Add(AnimMixerComponents->Priority, MixedAnimationPriority)
		.Add(AnimMixerComponents->Target, MixedAnimationTarget)
		.Add(AnimMixerComponents->Task, EvalTask)
		.Add(AnimMixerComponents->NodeDesc, FAnimMixerNodeDescPtr())
	);
}

#if WITH_EDITOR
void UAnimGenOfflineGeneratorSection::SetPoseGenerator(UAnimGenOfflinePoseGenerator* InGenerator, bool bTriggerPropertyChangedEvent)
{
	PoseGenerator = InGenerator;
	if (PoseGenerator)
	{
		// RF_Transactional lets the generator's own property mutations (e.g. foot contact
		// debug data) participate in undo. NewObject does not set this by default.
		PoseGenerator->SetFlags(RF_Transactional);
		PoseGenerator->Init();
	}
	UpdateGenerationWarnings();

	// Trigger the property changed event.
	if (bTriggerPropertyChangedEvent)
	{
		FPropertyChangedEvent PropertyChangedEvent(FindFieldChecked<FProperty>(StaticClass(), GetPoseGeneratorPropertyName()),
			EPropertyChangeType::ValueSet);
		PostEditChangeProperty(PropertyChangedEvent);
	}
}

void UAnimGenOfflineGeneratorSection::SetTrajectoryGenerator(UAnimGenOfflineTrajectoryGenerator* InGenerator, bool bTriggerPropertyChangedEvent)
{
	TrajectoryGenerator = InGenerator;

	// Trigger the property changed event.
	if (bTriggerPropertyChangedEvent)
	{
		FPropertyChangedEvent PropertyChangedEvent(FindFieldChecked<FProperty>(StaticClass(), GetTrajectoryGeneratorPropertyName()),
			EPropertyChangeType::ValueSet);
		PostEditChangeProperty(PropertyChangedEvent);
	}
}
#endif

FGuid UAnimGenOfflineGeneratorSection::GetBindingGuid() const
{
	const UMovieSceneTrack* Track = GetTypedOuter<UMovieSceneTrack>();
	if (!Track)
	{
		return FGuid();
	}

	FGuid Guid = Track->FindObjectBindingGuid();
	if (Guid.IsValid())
	{
		return Guid;
	}

	if (const UMovieScene* MovieScene = Track->GetTypedOuter<UMovieScene>())
	{
		if (!MovieScene->FindTrackBinding(*Track, Guid))
		{
			return FGuid();
		}
		return Guid;
	}

	return FGuid();
}

#if WITH_EDITORONLY_DATA
void UAnimGenOfflineGeneratorSection::SetFrameData(const FAnimGenOfflineFrameData& NewData)
{
	FrameData = NewData;
}

void UAnimGenOfflineGeneratorSection::SetFrameData(FAnimGenOfflineFrameData&& NewData)
{
	FrameData = MoveTemp(NewData);
}

void UAnimGenOfflineGeneratorSection::SetGeneratedVariations(TArray<FAnimGenOfflineGeneratedVariation> InVariations, int32 InActiveVariationIndex)
{
	Variations = MoveTemp(InVariations);
	ActiveVariationIndex = Variations.IsEmpty() ? 0 : FMath::Clamp(InActiveVariationIndex, 0, Variations.Num() - 1);
	if (!Variations.IsEmpty())
	{
		FrameData = Variations[ActiveVariationIndex].FrameData;
		FootContactDebugData = Variations[ActiveVariationIndex].FootContactDebugData;
	}

	// Callers commit a set only once the entry they mark active has been baked, so the animation matches
	// the new index rather than whichever one the previous set had active. Moot for an empty set.
	BakedVariationIndex = ActiveVariationIndex;
}

const TArray<FAnimGenOfflineGeneratedVariation>& UAnimGenOfflineGeneratorSection::GetGeneratedVariations() const
{
	return Variations;
}

int32 UAnimGenOfflineGeneratorSection::GetNumGeneratedVariations() const
{
	return Variations.Num();
}

int32 UAnimGenOfflineGeneratorSection::GetActiveVariationIndex() const
{
	return ActiveVariationIndex;
}

bool UAnimGenOfflineGeneratorSection::SetActiveVariationIndex(int32 InVariationIndex)
{
	if (!Variations.IsValidIndex(InVariationIndex))
	{
		return false;
	}

	ActiveVariationIndex = InVariationIndex;
	FrameData = Variations[InVariationIndex].FrameData;
	FootContactDebugData = Variations[InVariationIndex].FootContactDebugData;
	return true;
}

void UAnimGenOfflineGeneratorSection::SetBakedVariationIndex(int32 InVariationIndex)
{
	BakedVariationIndex = InVariationIndex;
}

int32 UAnimGenOfflineGeneratorSection::GetBakedVariationIndex() const
{
	return BakedVariationIndex;
}

void UAnimGenOfflineGeneratorSection::ClearGeneratedVariations()
{
	Variations.Reset();
	ActiveVariationIndex = 0;
	BakedVariationIndex = 0;
}
#endif

double FAnimGenOfflineGeneratorComponentData::MapTimeToSectionSeconds(FFrameTime InPosition, FFrameRate InFrameRate) const
{
	return InFrameRate.AsSeconds(InPosition - StartFrame);
}

void FAnimGenOfflineGeneratorEvalTask::Execute(UE::UAF::FEvaluationVM& VM) const
{
	using namespace UE::UAF;
	using namespace UE::MovieScene;
	using namespace UE::Anim;

	UAnimSequence* AnimSequence = ComponentData.AnimSequence;
	if (!AnimSequence)
	{
		constexpr bool bIsAdditive = false;
		FKeyframeState ReferenceKeyframe = VM.MakeReferenceKeyframe(bIsAdditive);
		VM.PushValue(KEYFRAME_STACK_NAME, MakeUnique<FKeyframeState>(MoveTemp(ReferenceKeyframe)));
		return;
	}

	FKeyframeState Keyframe = VM.MakeUninitializedKeyframe(false);

	const float AnimationTime = CurrentTime;
	const float PreviousAnimationTime = PreviousTime;

	FDeltaTimeRecord DeltaTime;
	DeltaTime.Set(PreviousAnimationTime, AnimationTime - PreviousAnimationTime);
	const FAnimExtractContext ExtractionContext(static_cast<double>(AnimationTime), false, DeltaTime, false);
	const bool bUseRawData = FDecompressionTools::ShouldUseRawData(AnimSequence, ExtractionContext);

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Bones))
	{
		FDecompressionTools::GetAnimationPose(AnimSequence, ExtractionContext, Keyframe.Pose, bUseRawData);

		if (ComponentData.bEvalInPlace)
		{
			const int32 RootIndex = Keyframe.Pose.GetRefPose().GetLODBoneIndexFromSkeletonBoneIndex(0);
			if (RootIndex != INDEX_NONE)
			{
				Keyframe.Pose.LocalTransformsView[RootIndex] = FTransform::Identity;
			}
		}
	}

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Curves))
	{
		FDecompressionTools::GetAnimationCurves(AnimSequence, ExtractionContext, Keyframe.Curves, bUseRawData);
	}

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Attributes))
	{
		FDecompressionTools::GetAnimationAttributes(AnimSequence, ExtractionContext, Keyframe.Pose.GetRefPose(), Keyframe.Attributes, bUseRawData);
	}

	VM.PushValue(KEYFRAME_STACK_NAME, MakeUnique<FKeyframeState>(MoveTemp(Keyframe)));
}

#undef LOCTEXT_NAMESPACE

// Copyright Epic Games, Inc. All Rights Reserved.

#include "KimodoPoseGenerator.h"
#include "AnimGenOfflineMovementSource.h"
#include "AnimGenOfflineVersion.h"
#include "Serialization/Archive.h"
#include "ControlRig.h"
#include "ControlRigAssetReference.h"
#include "Rigs/RigHierarchy.h"
#include "ReferenceSkeleton.h"
#include "Units/Execution/RigUnit_BeginExecution.h"
#include "AnimGenOfflineGeneratorSection.h"
#include "AnimGenOfflineHelpers.h"
#include "AnimGenOfflineModule.h"
#include "MovieScene.h"
#include "Channels/MovieSceneChannelProxy.h"

#define LOCTEXT_NAMESPACE "KimodoPoseGenerator"

// Preset property values for one quality level of the Kimodo model.
struct FKimodoQualityPreset
{
	int32 DiffusionSteps = 50;
	bool bPostProcessing = true;
	float RootMargin = 0.04f;
	bool bEnableCfg = true;
	float CfgTextWeight = 2.0f;
	float CfgConstraintWeight = 2.0f;
};

// Maps a preset quality level to the property values for this model.
static const FKimodoQualityPreset& GetQualityPreset(EAnimGenOfflineQualityLevel InQualityLevel)
{
	static const FKimodoQualityPreset LowPreset = {
		.DiffusionSteps = 20, .bPostProcessing = false, .RootMargin = 0.04f, .bEnableCfg = false, .CfgTextWeight = 2.0f, .CfgConstraintWeight = 2.0f
	};
	static const FKimodoQualityPreset MediumPreset = {
		.DiffusionSteps = 50, .bPostProcessing = true, .RootMargin = 0.04f, .bEnableCfg = true, .CfgTextWeight = 2.0f, .CfgConstraintWeight = 2.0f
	};
	static const FKimodoQualityPreset HighPreset = {
		.DiffusionSteps = 100, .bPostProcessing = true, .RootMargin = 0.04f, .bEnableCfg = true, .CfgTextWeight = 2.0f, .CfgConstraintWeight = 2.0f
	};

	switch (InQualityLevel)
	{
	case EAnimGenOfflineQualityLevel::Low:
		{
			return LowPreset;
		}
	case EAnimGenOfflineQualityLevel::Medium:
		{
			return MediumPreset;
		}
	case EAnimGenOfflineQualityLevel::High:
		{
			return HighPreset;
		}
	}

	checkNoEntry();
	return MediumPreset;
}

// Counts the keys of a target channel that reach the generator per prompt segment, which starts at its SegmentStartFrames entry.
// Keys outside the section are not sent. A key on the end frame snaps to the last model frame.
static void CountTargetKeysPerSegment(const FMovieSceneAudioTriggerChannel& Channel, FFrameRate TickResolution, FFrameNumber StartTick,
	FFrameRate ModelFrameRate, int32 NumFrames, TConstArrayView<int32> SegmentStartFrames, TArrayView<int32> OutSegmentKeyCounts)
{
	for (int32& SegmentKeyCount : OutSegmentKeyCounts)
	{
		SegmentKeyCount = 0;
	}
	for (const FFrameNumber& KeyTime : Channel.GetTimes())
	{
		const int32 FrameIndex = FFrameRate::TransformTime(FFrameTime(KeyTime - StartTick), TickResolution, ModelFrameRate).RoundToFrame().Value;
		if (NumFrames <= 0 || FrameIndex < 0 || FrameIndex > NumFrames)
		{
			continue;
		}
		const int32 ModelFrame = FMath::Min(FrameIndex, NumFrames - 1);
		int32 SegmentIndex = SegmentStartFrames.Num() - 1;
		while (SegmentIndex > 0 && SegmentStartFrames[SegmentIndex] > ModelFrame)
		{
			--SegmentIndex;
		}
		if (OutSegmentKeyCounts.IsValidIndex(SegmentIndex))
		{
			++OutSegmentKeyCounts[SegmentIndex];
		}
	}
}

void UKimodoPoseGenerator::AnalyzeWarnings(const UAnimGenOfflineGeneratorSection& Section,
	TArray<FAnimGenOfflineGenerationWarning>& OutWarnings) const
{
	Super::AnalyzeWarnings(Section, OutWarnings);
	AnalyzeLengthWarnings(Section, OutWarnings);
	AnalyzeTargetKeyWarnings(Section, OutWarnings);
}

void UKimodoPoseGenerator::AnalyzeTargetKeyWarnings(const UAnimGenOfflineGeneratorSection& Section,
	TArray<FAnimGenOfflineGenerationWarning>& OutWarnings) const
{
	const UMovieScene* MovieScene = Section.GetTypedOuter<UMovieScene>();
	const TRange<FFrameNumber> Range = Section.GetRange();
	if (!MovieScene || !Range.HasLowerBound() || !Range.HasUpperBound())
	{
		return;
	}
	const FFrameRate ModelFrameRate = GetModelFrameRate();
	const int32 NumFrames = UE::AnimGenOffline::FAnimGenOfflineHelpers::CalcNumFramesForRange(MovieScene, Range, ModelFrameRate);
	if (NumFrames <= 0)
	{
		return;
	}

	// The model generates one chunk per prompt segment with only the targets inside it, so the key limit holds per segment.
	TArray<FString> SegmentDescriptions;
	TArray<int32> SegmentNumFrames;
	GetAnimDescriptionSegments(Section, SegmentDescriptions, SegmentNumFrames);
	if (SegmentNumFrames.IsEmpty())
	{
		SegmentNumFrames.Add(NumFrames);
	}
	const int32 NumSegments = SegmentNumFrames.Num();
	TArray<int32> SegmentStartFrames;
	SegmentStartFrames.SetNumUninitialized(NumSegments);
	int32 NextStartFrame = 0;
	for (int32 SegmentIndex = 0; SegmentIndex < NumSegments; ++SegmentIndex)
	{
		SegmentStartFrames[SegmentIndex] = NextStartFrame;
		NextStartFrame += SegmentNumFrames[SegmentIndex];
	}
	TArray<int32> SegmentKeyCounts;
	SegmentKeyCounts.SetNumZeroed(NumSegments);
	FNumberFormattingOptions SecondsFormat;
	SecondsFormat.MinimumFractionalDigits = 1;
	SecondsFormat.MaximumFractionalDigits = 2;
	const double FramesPerSecond = ModelFrameRate.AsDecimal();

	// Every trigger channel of the generator is a pose target channel, except the target transform channel, which has no limit.
	const FMovieSceneChannelProxy& Proxy = Section.GetChannelProxy();
	const TArrayView<FMovieSceneAudioTriggerChannel*> TargetChannels = Proxy.GetChannels<FMovieSceneAudioTriggerChannel>();
	const TArrayView<const FMovieSceneChannelMetaData> TargetMetaData = Proxy.GetMetaData<FMovieSceneAudioTriggerChannel>();
	for (int32 ChannelIndex = 0; ChannelIndex < TargetChannels.Num() && ChannelIndex < TargetMetaData.Num(); ++ChannelIndex)
	{
		const FMovieSceneAudioTriggerChannel* Channel = TargetChannels[ChannelIndex];
		if (!Channel || Channel == &TargetTransformChannel)
		{
			continue;
		}
		CountTargetKeysPerSegment(*Channel, MovieScene->GetTickResolution(), Range.GetLowerBoundValue(), ModelFrameRate, NumFrames,
			SegmentStartFrames, SegmentKeyCounts);
		for (int32 SegmentIndex = 0; SegmentIndex < NumSegments; ++SegmentIndex)
		{
			const int32 NumKeys = SegmentKeyCounts[SegmentIndex];
			if (NumKeys <= MaxTargetKeysPerChannel)
			{
				continue;
			}
			FAnimGenOfflineGenerationWarning& Warning = OutWarnings.AddDefaulted_GetRef();
			Warning.Code = Channel == &TargetPoseChannel ? FName("Kimodo.TooManyTargetPoses") : FName("Kimodo.TooManyEffectorTargets");
			Warning.Message = NumSegments == 1
				? FText::Format(LOCTEXT("TooManyTargetKeys", "The {0} target channel has {1} keys in this section. More than {2} keys in one target channel degrade the quality of the generated animation. Remove some of its keys."),
					TargetMetaData[ChannelIndex].DisplayText, FText::AsNumber(NumKeys), FText::AsNumber(MaxTargetKeysPerChannel))
				: FText::Format(LOCTEXT("TooManyTargetKeysInSegment", "The {0} target channel has {1} keys in prompt segment {2}, {3} s to {4} s after the section start. Kimodo generates each prompt segment on its own, and more than {5} keys of one target channel in a segment degrade the quality of the generated animation. Remove some of its keys, or move some of them into another segment."),
					TargetMetaData[ChannelIndex].DisplayText, FText::AsNumber(NumKeys), FText::AsNumber(SegmentIndex + 1),
					FText::AsNumber(SegmentStartFrames[SegmentIndex] / FramesPerSecond, &SecondsFormat),
					FText::AsNumber((SegmentStartFrames[SegmentIndex] + SegmentNumFrames[SegmentIndex]) / FramesPerSecond, &SecondsFormat),
					FText::AsNumber(MaxTargetKeysPerChannel));
			Warning.ChannelName = TargetMetaData[ChannelIndex].Name;
			Warning.NumChannelKeys = NumKeys;
		}
	}
}

void UKimodoPoseGenerator::AnalyzeLengthWarnings(const UAnimGenOfflineGeneratorSection& Section,
	TArray<FAnimGenOfflineGenerationWarning>& OutWarnings) const
{
	const UMovieScene* MovieScene = Section.GetTypedOuter<UMovieScene>();
	const TRange<FFrameNumber> Range = Section.GetRange();
	const int32 NumFrames = MovieScene && Range.HasLowerBound() && Range.HasUpperBound()
		? UE::AnimGenOffline::FAnimGenOfflineHelpers::CalcNumFramesForRange(MovieScene, Range, GetModelFrameRate()) : 0;
	if (NumFrames < 2)
	{
		OutWarnings.Add({FName("Kimodo.SectionTooShort"),
			LOCTEXT("SectionTooShort", "Kimodo requires at least 2 frames at 30 fps. Extend this section to enable generation."), true});
		return;
	}

	// A request returns a fixed number of frames across its variations, so a longer section cannot generate at all.
	const int32 MaxFramesPerRequest = UE::AnimGenOffline::FAnimGenOfflineModule::GetMaxFramesPerRequest();
	if (NumFrames > MaxFramesPerRequest)
	{
		OutWarnings.Add({FName("Kimodo.SectionTooLong"),
			FText::Format(LOCTEXT("SectionTooLong", "This section is {0} frames at 30 fps, more than the {1} frames one generation can return. Shorten this section to enable generation."),
				FText::AsNumber(NumFrames), FText::AsNumber(MaxFramesPerRequest)), true});
		return;
	}
	const int32 MaxVariationsForFrames = FMath::Max(1, MaxFramesPerRequest / NumFrames);
	if (NumVariations > MaxVariationsForFrames)
	{
		OutWarnings.Add({FName("Kimodo.VariationsReduced"),
			FText::Format(LOCTEXT("VariationsReduced", "{0} variations of {1} frames exceed the {2} frames one generation can return. Only {3} variations will be generated."),
				FText::AsNumber(NumVariations), FText::AsNumber(NumFrames), FText::AsNumber(MaxFramesPerRequest), FText::AsNumber(MaxVariationsForFrames)), false});
	}

	// Post processing is what pins target poses, so without it the animation only approximates them.
	if (!GetPostProcessing() && !Section.GetTargetPoseData().PoseKeyframes.IsEmpty())
	{
		OutWarnings.Add({FName("Kimodo.TargetsWithoutPostProcessing"),
			LOCTEXT("TargetsWithoutPostProcessing", "Post processing is off, so the animation only approximates the target poses of this section. Use Medium or High quality, or turn post processing on, to pin them."), false});
	}
	// GetAnimDescriptionSegments splits segments to MaxPromptSegmentFrames, so this guard only warns if a segment escapes the split.
	if (NumFrames <= MaxPromptSegmentFrames)
	{
		return;
	}
	TArray<FString> Descriptions;
	TArray<int32> SegmentNumFrames;
	GetAnimDescriptionSegments(Section, Descriptions, SegmentNumFrames);
	OutWarnings.Reserve(OutWarnings.Num() + SegmentNumFrames.Num());
	for (int32 SegmentIndex = 0; SegmentIndex < SegmentNumFrames.Num(); ++SegmentIndex)
	{
		if (SegmentNumFrames[SegmentIndex] > MaxPromptSegmentFrames)
		{
			OutWarnings.Add({FName("Kimodo.AnimationTooLong"),
				FText::Format(LOCTEXT("AnimationTooLong", "Kimodo animation part {0} is {1} frames, longer than 10 seconds (300 frames at 30 fps). Animation quality will degrade heavily."),
					FText::AsNumber(SegmentIndex + 1), FText::AsNumber(SegmentNumFrames[SegmentIndex])), false});
		}
	}
}

void UKimodoPoseGenerator::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);
	if (Ar.IsLoading() && Ar.IsPersistent() && !Ar.IsTransacting() && !(Ar.GetPortFlags() & PPF_Duplicate)
		&& Ar.CustomVer(UE::AnimGenOffline::FAnimGenOfflineVersion::GUID) < UE::AnimGenOffline::FAnimGenOfflineVersion::MovementSource)
	{
		MovementSource = bFollowSequencerTrajectory_DEPRECATED
			? EAnimGenOfflineMovementSource::Sequencer : EAnimGenOfflineMovementSource::GeneratedAnimation;
	}
}

void UKimodoPoseGenerator::PostLoad()
{
	Super::PostLoad();

	// Keep the read only driven property rows truthful, including for data saved
	// before quality levels existed.
	ApplyQualityPreset();
}

void UKimodoPoseGenerator::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.GetPropertyName();
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UKimodoPoseGenerator, QualityMode) ||
		PropertyName == GET_MEMBER_NAME_CHECKED(UKimodoPoseGenerator, QualityLevel))
	{
		ApplyQualityPreset();
	}
}

void UKimodoPoseGenerator::RegisterChannels(FMovieSceneChannelProxyData& Channels)
{
	static FMovieSceneChannelMetaData TargetPoseMetaData("TargetPoseChannel", LOCTEXT("TargetPoseChannelName", "Full Body"), GetPoseTargetsGroupText());
	TargetPoseMetaData.bCanCollapseToTrack = false;
	TargetPoseMetaData.SortOrder = 0;
	Channels.Add(TargetPoseChannel, TargetPoseMetaData, TMovieSceneExternalValue<bool>());

	// Trajectory mode ignores sparse Target Transform constraints, so hide the channel row while it is
	// selected. The keys stay stored and the row returns when Generated Animation is selected.
	static FMovieSceneChannelMetaData TargetTransformMetaData("TargetTransformChannel", LOCTEXT("TargetTransformChannelName", "Target Transform"));
	TargetTransformMetaData.bCanCollapseToTrack = false;
	TargetTransformMetaData.bEnabled = GetMovementSource() == EAnimGenOfflineMovementSource::GeneratedAnimation;
	Channels.Add(TargetTransformChannel, TargetTransformMetaData, TMovieSceneExternalValue<bool>());

	// Pose target channels share one Sequencer group.
	static FMovieSceneChannelMetaData HipsMetaData("HipsTargetChannel", LOCTEXT("HipsTargetChannelName", "Hips"), GetPoseTargetsGroupText());
	HipsMetaData.bCanCollapseToTrack = false;
	HipsMetaData.SortOrder = 1;
	Channels.Add(HipsTargetChannel, HipsMetaData, TMovieSceneExternalValue<bool>());

	static FMovieSceneChannelMetaData LeftHandMetaData("LeftHandTargetChannel", LOCTEXT("LeftHandTargetChannelName", "Left Hand"), GetPoseTargetsGroupText());
	LeftHandMetaData.bCanCollapseToTrack = false;
	LeftHandMetaData.SortOrder = 2;
	Channels.Add(LeftHandTargetChannel, LeftHandMetaData, TMovieSceneExternalValue<bool>());

	static FMovieSceneChannelMetaData RightHandMetaData("RightHandTargetChannel", LOCTEXT("RightHandTargetChannelName", "Right Hand"), GetPoseTargetsGroupText());
	RightHandMetaData.bCanCollapseToTrack = false;
	RightHandMetaData.SortOrder = 3;
	Channels.Add(RightHandTargetChannel, RightHandMetaData, TMovieSceneExternalValue<bool>());

	static FMovieSceneChannelMetaData LeftFootMetaData("LeftFootTargetChannel", LOCTEXT("LeftFootTargetChannelName", "Left Foot"), GetPoseTargetsGroupText());
	LeftFootMetaData.bCanCollapseToTrack = false;
	LeftFootMetaData.SortOrder = 4;
	Channels.Add(LeftFootTargetChannel, LeftFootMetaData, TMovieSceneExternalValue<bool>());

	static FMovieSceneChannelMetaData RightFootMetaData("RightFootTargetChannel", LOCTEXT("RightFootTargetChannelName", "Right Foot"), GetPoseTargetsGroupText());
	RightFootMetaData.bCanCollapseToTrack = false;
	RightFootMetaData.SortOrder = 5;
	Channels.Add(RightFootTargetChannel, RightFootMetaData, TMovieSceneExternalValue<bool>());
}

int32 UKimodoPoseGenerator::GetPriority() const
{
	// Above TextToAnim (2000) so Add Character preselects Kimodo, and so it is the generator the module
	// creates when no class is specified.
	return 3000;
}

EAnimGenOfflineQualityMode UKimodoPoseGenerator::GetQualityMode() const
{
	return QualityMode;
}

EAnimGenOfflineQualityLevel UKimodoPoseGenerator::GetQualityLevel() const
{
	return QualityLevel;
}

int32 UKimodoPoseGenerator::GetRandomSeed() const
{
	return RandomSeed;
}

int32 UKimodoPoseGenerator::GetNumVariations() const
{
	return NumVariations;
}

FName UKimodoPoseGenerator::GetNumVariationsPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UKimodoPoseGenerator, NumVariations);
}

int32 UKimodoPoseGenerator::GetMaxAnimDescriptionSegmentFrames() const
{
	return MaxPromptSegmentFrames;
}

FName UKimodoPoseGenerator::GetRandomSeedPropertyName()
{
	return GET_MEMBER_NAME_CHECKED(UKimodoPoseGenerator, RandomSeed);
}

bool UKimodoPoseGenerator::GetPostProcessing() const
{
	if (QualityMode == EAnimGenOfflineQualityMode::QualityLevel)
	{
		return GetQualityPreset(QualityLevel).bPostProcessing;
	}

	return bPostProcessing;
}

float UKimodoPoseGenerator::GetRootMargin() const
{
	if (QualityMode == EAnimGenOfflineQualityMode::QualityLevel)
	{
		return GetQualityPreset(QualityLevel).RootMargin;
	}

	return RootMargin;
}

float UKimodoPoseGenerator::GetFootContactThreshold() const
{
	return FootContactThreshold;
}

int32 UKimodoPoseGenerator::GetDiffusionSteps() const
{
	if (QualityMode == EAnimGenOfflineQualityMode::QualityLevel)
	{
		return GetQualityPreset(QualityLevel).DiffusionSteps;
	}

	return DiffusionSteps;
}

bool UKimodoPoseGenerator::GetEnableCfg() const
{
	if (QualityMode == EAnimGenOfflineQualityMode::QualityLevel)
	{
		return GetQualityPreset(QualityLevel).bEnableCfg;
	}

	return bEnableCfg;
}

float UKimodoPoseGenerator::GetCfgTextWeight() const
{
	if (QualityMode == EAnimGenOfflineQualityMode::QualityLevel)
	{
		return GetQualityPreset(QualityLevel).CfgTextWeight;
	}

	return CfgTextWeight;
}

float UKimodoPoseGenerator::GetCfgConstraintWeight() const
{
	if (QualityMode == EAnimGenOfflineQualityMode::QualityLevel)
	{
		return GetQualityPreset(QualityLevel).CfgConstraintWeight;
	}

	return CfgConstraintWeight;
}

int32 UKimodoPoseGenerator::GetTransitionFrames() const
{
	return TransitionFrames;
}

float UKimodoPoseGenerator::GetTransitionOverlapFraction() const
{
	return TransitionOverlapFraction;
}

void UKimodoPoseGenerator::ApplyQualityPreset()
{
	if (QualityMode != EAnimGenOfflineQualityMode::QualityLevel)
	{
		return;
	}

	const FKimodoQualityPreset& Preset = GetQualityPreset(QualityLevel);
	DiffusionSteps = Preset.DiffusionSteps;
	bPostProcessing = Preset.bPostProcessing;
	RootMargin = Preset.RootMargin;
	bEnableCfg = Preset.bEnableCfg;
	CfgTextWeight = Preset.CfgTextWeight;
	CfgConstraintWeight = Preset.CfgConstraintWeight;
}

bool UKimodoPoseGenerator::GetSupportsQualityLevels() const
{
	return true;
}

FSoftObjectPath UKimodoPoseGenerator::GetControlRigAssetPath() const
{
	// The rig authored for the SOMA skeleton this model generates on, shipped with this plugin
	// alongside the generation mesh below.
	return FSoftObjectPath(TEXT("/Kimodo/Characters/Soma/soma_neutral_CtrlRig.soma_neutral_CtrlRig"));
}

FSoftObjectPath UKimodoPoseGenerator::GetGenerationSkeletalMeshPath() const
{
	return FSoftObjectPath(TEXT("/Kimodo/Characters/Soma/soma_neutral.soma_neutral"));
}

void UKimodoPoseGenerator::SetQualityMode(EAnimGenOfflineQualityMode NewQualityMode)
{
	QualityMode = NewQualityMode;
	ApplyQualityPreset();
}

void UKimodoPoseGenerator::SetQualityLevel(EAnimGenOfflineQualityLevel NewQualityLevel)
{
	QualityLevel = NewQualityLevel;
	ApplyQualityPreset();
}

void UKimodoPoseGenerator::SetRandomSeed(int32 Seed)
{
	RandomSeed = Seed;
}

void UKimodoPoseGenerator::SetNumVariations(int32 InNumVariations)
{
	NumVariations = FMath::Clamp(InNumVariations, 1, MaxNumVariations);
}

void UKimodoPoseGenerator::SetPostProcessing(bool bApply)
{
	bPostProcessing = bApply;
}

void UKimodoPoseGenerator::SetRootMargin(float Margin)
{
	RootMargin = Margin;
}

void UKimodoPoseGenerator::SetFootContactThreshold(float Threshold)
{
	FootContactThreshold = FMath::Clamp(Threshold, 0.0f, 0.99f);
}

bool UKimodoPoseGenerator::GetSupportsMovementSource() const
{
	return true;
}

void UKimodoPoseGenerator::SetDiffusionSteps(int32 NumSteps)
{
	DiffusionSteps = NumSteps;
}

void UKimodoPoseGenerator::SetEnableCfg(bool bEnable)
{
	bEnableCfg = bEnable;
}

void UKimodoPoseGenerator::SetCfgTextWeight(float Weight)
{
	CfgTextWeight = Weight;
}

void UKimodoPoseGenerator::SetCfgConstraintWeight(float Weight)
{
	CfgConstraintWeight = Weight;
}

void UKimodoPoseGenerator::SetTransitionFrames(int32 NumFrames)
{
	TransitionFrames = FMath::Clamp(NumFrames, 0, 30);
}

void UKimodoPoseGenerator::SetTransitionOverlapFraction(float Fraction)
{
	TransitionOverlapFraction = FMath::Clamp(Fraction, 0.0f, 0.5f);
}

FString* UKimodoPoseGenerator::GetAnimDescriptionText()
{
	return &AnimDescriptionOverride;
}

FMovieSceneStringChannel* UKimodoPoseGenerator::GetAnimDescriptionKeys()
{
	return &AnimDescriptionChannel;
}

const TCHAR* UKimodoPoseGenerator::GetDefaultAnimDescription() const
{
	return TEXT("Neutral Locomotion");
}

bool UKimodoPoseGenerator::GetSupportsTargetPoses() const
{
	return true;
}

FMovieSceneAudioTriggerChannel* UKimodoPoseGenerator::GetTargetPoseChannel()
{
	return &TargetPoseChannel;
}

FMovieSceneAudioTriggerChannel* UKimodoPoseGenerator::GetTargetTransformChannel()
{
	return &TargetTransformChannel;
}

bool UKimodoPoseGenerator::GetUsesTargetTransforms() const
{
	// A dense trajectory constraint replaces the sparse Target Transform constraints, see GatherInputs.
	return GetMovementSource() == EAnimGenOfflineMovementSource::GeneratedAnimation;
}

bool UKimodoPoseGenerator::GetSupportsTrajectoryDrivenActor() const
{
	// Generated Animation movement comes from the generated root motion
	// and is keyed onto the actor, see FinalizeFrameData.
	return true;
}

bool UKimodoPoseGenerator::GetSupportsEndEffectorTargets() const
{
	return true;
}

FMovieSceneAudioTriggerChannel* UKimodoPoseGenerator::GetEffectorTargetChannel(EAnimGenOfflineEffector Effector)
{
	switch (Effector)
	{
	case EAnimGenOfflineEffector::LeftHand:
		return &LeftHandTargetChannel;
	case EAnimGenOfflineEffector::RightHand:
		return &RightHandTargetChannel;
	case EAnimGenOfflineEffector::LeftFoot:
		return &LeftFootTargetChannel;
	case EAnimGenOfflineEffector::RightFoot:
		return &RightFootTargetChannel;
	case EAnimGenOfflineEffector::Hips:
		return &HipsTargetChannel;
	default:
		return nullptr;
	}
}

FName UKimodoPoseGenerator::GetEffectorBoneName(EAnimGenOfflineEffector Effector) const
{
	// The SOMA skeleton names these bones exactly as the model names its effectors, so the two happen to
	// match. Keep them separate anyway, one is skeleton data and the other is the model's payload.
	switch (Effector)
	{
	case EAnimGenOfflineEffector::LeftHand:
		return TEXT("LeftHand");
	case EAnimGenOfflineEffector::RightHand:
		return TEXT("RightHand");
	case EAnimGenOfflineEffector::LeftFoot:
		return TEXT("LeftFoot");
	case EAnimGenOfflineEffector::RightFoot:
		return TEXT("RightFoot");
	case EAnimGenOfflineEffector::Hips:
		return TEXT("Hips");
	default:
		return NAME_None;
	}
}

TConstArrayView<FAnimGenOfflineRetargetChainPatch> UKimodoPoseGenerator::GetRetargetChainPatches() const
{
	// SOMA matches the characterization templates loosely and the winning template shifts with the bone count. The 30
	// bone skeleton scores Rokoko, which chains the legs from the shin and freezes thighs and toes, so these chains fix the spans.
	static const TArray<FAnimGenOfflineRetargetChainPatch> ChainPatches = {
		// Chest carries the whole rib cage, so the spine pairs bone by bone from its start. A longer character spine follows
		// Chest, and on the way back Chest takes the rotation of that spine's last bone. It keeps its reference pose like the neck.
		{TEXT("Spine"), TEXT("Spine1"), TEXT("Chest"), EAnimGenOfflineRetargetPoseAlignment::KeepReferencePose,
			EAnimGenOfflineRetargetBoneMapping::OneToOneFromStart},
		// SOMA's lower spine is straight where most characters curve theirs, so aligning the torso chains makes
		// an upright pose lean. They keep their reference pose, which already is the same upright posture.
		{TEXT("Neck"), TEXT("Neck1"), TEXT("Neck2"), EAnimGenOfflineRetargetPoseAlignment::KeepReferencePose},
		{TEXT("Head"), TEXT("Head"), TEXT("Head"), EAnimGenOfflineRetargetPoseAlignment::KeepReferencePose},
		// SOMA's clavicles start at the front of the chest and point backward to the shoulder joint. Matching
		// that direction pulls a character's shoulders back, so only their up and down angle is matched.
		{TEXT("LeftClavicle"), TEXT("LeftShoulder"), TEXT("LeftShoulder"), EAnimGenOfflineRetargetPoseAlignment::AlignElevationToCharacter},
		{TEXT("RightClavicle"), TEXT("RightShoulder"), TEXT("RightShoulder"), EAnimGenOfflineRetargetPoseAlignment::AlignElevationToCharacter},
		// Arms and legs pair joint by joint on a character with the same joints. That keeps a pose sent to SOMA
		// and back in place, which lets a hand or foot land on its target. A limb with another joint count stays interpolated.
		{TEXT("LeftArm"), TEXT("LeftArm"), TEXT("LeftHand"), EAnimGenOfflineRetargetPoseAlignment::AlignToCharacter,
			EAnimGenOfflineRetargetBoneMapping::OneToOne},
		{TEXT("RightArm"), TEXT("RightArm"), TEXT("RightHand"), EAnimGenOfflineRetargetPoseAlignment::AlignToCharacter,
			EAnimGenOfflineRetargetBoneMapping::OneToOne},
		{TEXT("LeftLeg"), TEXT("LeftLeg"), TEXT("LeftFoot"), EAnimGenOfflineRetargetPoseAlignment::AlignToCharacter,
			EAnimGenOfflineRetargetBoneMapping::OneToOne},
		{TEXT("RightLeg"), TEXT("RightLeg"), TEXT("RightFoot"), EAnimGenOfflineRetargetPoseAlignment::AlignToCharacter,
			EAnimGenOfflineRetargetBoneMapping::OneToOne},
		{TEXT("LeftFoot"), TEXT("LeftToeBase"), TEXT("LeftToeBase")},
		{TEXT("RightFoot"), TEXT("RightToeBase"), TEXT("RightToeBase")},
	};
	return ChainPatches;
}

FFrameRate UKimodoPoseGenerator::GetModelFrameRate() const
{
	// Kimodo's model runs at a fixed 30 fps. Trajectory, target poses, and target transforms all
	// sample on this grid so their frame indices align with the python generator's frames.
	return FFrameRate(30, 1);
}

FVector UKimodoPoseGenerator::GetModelFacingAxis() const
{
	// The SOMA character's bind faces mesh-local +Y, so its rendered body faces the actor +Y. The
	// heading arrow draws along this to line up with the character instead of the actor +X.
	return FVector::RightVector;
}

#undef LOCTEXT_NAMESPACE

void UKimodoPoseGenerator::ApplyControlRigPoseImport(UControlRig& ControlRig, const FReferenceSkeleton& Skeleton,
	TConstArrayView<FTransform> ComponentSpacePose) const
{
	const FControlRigAssetStrongReference RigReference(GetControlRigAssetPath().ResolveObject());
	if (!RigReference.IsSourceOf(&ControlRig))
	{
		return;
	}

	// An uninitialized or torn-down rig has no hierarchy, and every lookup below needs one.
	URigHierarchy* Hierarchy = ControlRig.GetHierarchy();
	if (Hierarchy == nullptr)
	{
		return;
	}

	struct FControlMode
	{
		FName Control;
		bool bValue;
	};
	static const FControlMode ControlModes[] =
	{
		{FName("Spine/spine_fk_ik_switch"), true},
		{FName("Neck/local"), true},
		{FName("Neck/local_2"), true},
		{FName("Arm/arm_l_fk_ik_switch"), false},
		{FName("Arm_1/arm_r_fk_ik_switch"), false},
		{FName("Leg/leg_r_fk_ik_switch"), false},
		{FName("Leg_1/leg_l_fk_ik_switch"), false},
		{FName("Shoulder/Shoulder Control"), true},
		{FName("Shoulder_1/Shoulder Control"), true}
	};
	FRigControlModifiedContext Context;
	Context.SetKey = EControlRigSetKey::Never;
	for (const FControlMode& Mode : ControlModes)
	{
		const FRigControlElement* Control = ControlRig.FindControl(Mode.Control);
		if (Control && Hierarchy->GetControlSettingsTopology(Control).ControlType == ERigControlType::Bool)
		{
			ControlRig.SetControlValue<bool>(Mode.Control, Mode.bValue, true, Context, false);
		}
	}
	ControlRig.Execute(FRigUnit_BeginExecution::EventName);

	struct FControlBonePair
	{
		FName Control;
		FName Bone;
	};
	static const FControlBonePair ControlBones[] =
	{
		{FName("Root/global_ctrl"), FName("root")},
		{FName("Root/root_ctrl"), FName("root")},
		{FName("Spine/body_ctrl"), FName("Hips")},
		{FName("Spine/hips_ctrl"), FName("Hips")},
		{FName("Spine/spine_01_ctrl"), FName("Spine1")},
		{FName("Spine/spine_02_ctrl"), FName("Spine2")},
		{FName("Spine/spine_03_ctrl"), FName("Spine3")},
		{FName("Spine/spine_04_ctrl"), FName("Spine4")},
		{FName("Spine/chest_ctrl"), FName("Spine4")},
		{FName("Shoulder/LeftShoulder_ctrl"), FName("LeftShoulder")},
		{FName("Arm/LeftArm_fk_ctrl"), FName("LeftArm")},
		{FName("Arm/LeftForeArm_fk_ctrl"), FName("LeftForeArm")},
		{FName("Arm/LeftHand_fk_ctrl"), FName("LeftHand")},
		{FName("Shoulder_1/RightShoulder_ctrl"), FName("RightShoulder")},
		{FName("Arm_1/RightArm_fk_ctrl"), FName("RightArm")},
		{FName("Arm_1/RightForeArm_fk_ctrl"), FName("RightForeArm")},
		{FName("Arm_1/RightHand_fk_ctrl"), FName("RightHand")},
		{FName("Neck/Neck1_ctrl"), FName("Neck1")},
		{FName("Neck/Neck2_ctrl"), FName("Neck2")},
		{FName("Neck/head_ik_ctrl"), FName("Neck2")},
		{FName("Neck/head_ctrl"), FName("Head")},
		{FName("Leg/RightLeg_fk_ctrl"), FName("RightLeg")},
		{FName("Leg/RightShin_fk_ctrl"), FName("RightShin")},
		{FName("Leg/RightFoot_fk_ctrl"), FName("RightFoot")},
		{FName("Leg/foot_r_ctrl"), FName("RightFoot")},
		{FName("Foot/RightFoot_ball_fk_ctrl"), FName("RightFoot")},
		{FName("Foot/RightFoot_ball_ik_ctrl"), FName("RightFoot")},
		{FName("Leg_1/LeftLeg_fk_ctrl"), FName("LeftLeg")},
		{FName("Leg_1/LeftShin_fk_ctrl"), FName("LeftShin")},
		{FName("Leg_1/LeftFoot_fk_ctrl"), FName("LeftFoot")},
		{FName("Leg_1/foot_l_ctrl"), FName("LeftFoot")},
		{FName("Foot_1/LeftFoot_ball_fk_ctrl"), FName("LeftFoot")},
		{FName("Foot_1/LeftFoot_ball_ik_ctrl"), FName("LeftFoot")}
	};
	for (const FControlBonePair& Pair : ControlBones)
	{
		const int32 BoneIndex = Skeleton.FindBoneIndex(Pair.Bone);
		const FRigElementKey BoneKey(Pair.Bone, ERigElementType::Bone);
		const FRigElementKey ControlKey(Pair.Control, ERigElementType::Control);
		if (!ComponentSpacePose.IsValidIndex(BoneIndex) || !Hierarchy->Contains(BoneKey) || !Hierarchy->Contains(ControlKey))
		{
			continue;
		}
		const FTransform Offset = Hierarchy->GetGlobalTransform(ControlKey, true).GetRelativeTransform(
			Hierarchy->GetGlobalTransform(BoneKey, true));
		const FTransform ControlTransform = Offset * ComponentSpacePose[BoneIndex];
		if (Hierarchy->GetGlobalTransform(ControlKey).Equals(ControlTransform, 0.0001f))
		{
			continue;
		}
		ControlRig.SetControlGlobalTransform(Pair.Control, ControlTransform, true, Context, false, false, true);
		ControlRig.Execute(FRigUnit_BeginExecution::EventName);
	}
}

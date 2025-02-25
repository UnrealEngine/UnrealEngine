// Copyright Epic Games, Inc. All Rights Reserved.

#include "Sections/MovieSceneStitchAnimSection.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Tracks/MovieSceneStitchAnimTrack.h"
#include "PoseSearchTracksComponentTypes.h"
#include "PoseSearch/PoseSearchHistory.h"
#include "Animation/AnimPoseSearchProvider.h"
#include "EntitySystem/BuiltInComponentTypes.h"
#include "Systems/MovieSceneSkeletalAnimationSystem.h"
#include "MovieSceneTracksComponentTypes.h"
#include "AnimMixerComponentTypes.h"
#include "PoseSearch/PoseSearchHistoryAttribute.h"
#include "EvaluationVM/KeyframeState.h"
#include "EvaluationVM/EvaluationVM.h"
#include "PoseSearch/PoseSearchLibrary.h"
#include "PoseSearch/PoseSearchDatabase.h"
#include "PoseSearch/PoseSearchFeatureChannel_PermutationTime.h"
#include "PoseSearch/PoseSearchSchema.h"
#include "DecompressionTools.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequence.h"
#include "Variants/MovieSceneTimeWarpVariantPayloads.h"
#include "Animation/BuiltInAttributeTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MovieSceneStitchAnimSection)

#define LOCTEXT_NAMESPACE "MovieSceneStitchAnimSection"


void FMovieSceneStitchAnimEvaluationTask::Execute(UE::AnimNext::FEvaluationVM& VM) const
{
	using namespace UE::AnimNext;
	using namespace UE::MovieScene;
	using namespace UE::PoseSearch;
	using namespace UE::Anim;

	const FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();

	// We rely on the pose history having been stored first.
	// TODO: Find a way to initialize a pose history here for the first time and store it in something the task can access (stitch anim system?)
	// if not already present.
	const IPoseHistory* PoseHistory = nullptr;
	if (const TUniquePtr<FKeyframeState>* Keyframe = VM.PeekValue<TUniquePtr<FKeyframeState>>(KEYFRAME_STACK_NAME, 0))
	{
		const FPoseHistoryAnimationAttribute* PoseHistoryAttribute = (*Keyframe)->Attributes.Find<FPoseHistoryAnimationAttribute>(PoseHistoryAttributeId);
		if (PoseHistoryAttribute && PoseHistoryAttribute->ScopeObject.IsValid())
		{
			PoseHistory = PoseHistoryAttribute->PoseHistory;
		}
	}

	// If we haven't yet run a search and found an animation, do that
	if (!MatchedAsset)
	{
		if (PoseHistory && StitchData.StitchDatabase && StitchData.TargetPoseAsset)
		{
			// TODO: Potentially I can use this if I swap to a model of repeatedly searching each frame
				/*IPoseSearchProvider::FSearchPlayingAsset PlayingAsset;
				PlayingAsset.Asset = GetAnimAsset();
				PlayingAsset.AccumulatedTime = GetAccumulatedTime();*/

			FPoseSearchContinuingProperties ContinuingProperties;
			/*ContinuingProperties.PlayingAsset = PlayingAsset.Asset;
			ContinuingProperties.PlayingAssetAccumulatedTime = PlayingAsset.AccumulatedTime;*/

			FPoseSearchFutureProperties Future;
			Future.Animation = StitchData.TargetPoseAsset;
			Future.AnimationTime = StitchData.TargetAnimationTimeSeconds;
			Future.IntervalTime = TimeToTarget;
			const UObject* StitchDatabaseObj = StitchData.StitchDatabase.Get();

			const UObject* AnimContext = ContextObject.Get();
			const FSearchResult SearchResult = UPoseSearchLibrary::MotionMatch(MakeArrayView(&AnimContext, 1),
				MakeArrayView(&DefaultRole, 1), MakeArrayView(&PoseHistory, 1), MakeArrayView(&StitchDatabaseObj, 1), ContinuingProperties, Future, FPoseSearchEvent());

			if (const FSearchIndexAsset* SearchIndexAsset = SearchResult.GetSearchIndexAsset())
			{
				const UPoseSearchDatabase* Database = SearchResult.Database.Get();
				if (const FPoseSearchDatabaseAnimationAssetBase* DatabaseAnimationAssetBase = Database->GetDatabaseAnimationAsset<FPoseSearchDatabaseAnimationAssetBase>(*SearchIndexAsset))
				{
					MatchedAsset = Cast<UAnimationAsset>(DatabaseAnimationAssetBase->GetAnimationAsset());
					MatchedAssetTime = SearchResult.AssetTime;

					// TODO: Add mirroring support
					//ProviderResult.bMirrored = SearchIndexAsset->IsMirrored();

					// figuring out the WantedPlayRate
					MatchedAssetPlayRate = 1.f;
					if (Future.Animation && Future.IntervalTime > 0.f)
					{
						if (const UPoseSearchFeatureChannel_PermutationTime* PermutationTimeChannel = Database->Schema->FindFirstChannelOfType<UPoseSearchFeatureChannel_PermutationTime>())
						{
							const FSearchIndex& SearchIndex = Database->GetSearchIndex();
							if (!SearchIndex.IsValuesEmpty())
							{
								TConstArrayView<float> ResultData = Database->GetSearchIndex().GetPoseValues(SearchResult.PoseIdx);
								const float ActualIntervalTime = PermutationTimeChannel->GetPermutationTime(ResultData);
								MatchedAssetPlayRate = ActualIntervalTime / Future.IntervalTime;
							}
						}
					}
				}
			}
		}
	}

	if (!MatchedAsset)
	{
		constexpr bool bIsAdditive = false;
		FKeyframeState ReferenceKeyframe = VM.MakeReferenceKeyframe(bIsAdditive);
		VM.PushValue(KEYFRAME_STACK_NAME, MakeUnique<FKeyframeState>(MoveTemp(ReferenceKeyframe)));
		return;
	}

	FKeyframeState Keyframe = VM.MakeUninitializedKeyframe(false);
	// TODO: For now assume this asset is a UAnimSequence

	UAnimSequence* AnimSequence = Cast<UAnimSequence>(MatchedAsset);
	if (!AnimSequence)
	{
		constexpr bool bIsAdditive = false;
		FKeyframeState ReferenceKeyframe = VM.MakeReferenceKeyframe(bIsAdditive);
		VM.PushValue(KEYFRAME_STACK_NAME, MakeUnique<FKeyframeState>(MoveTemp(ReferenceKeyframe)));
		return;
	}
	const bool bUseRawData = FDecompressionTools::ShouldUseRawData(AnimSequence, Keyframe.Pose);

	float AnimationTime = MatchedAssetTime + ((CurrentTime - InitialTime) * MatchedAssetPlayRate);
	float PreviousAnimationTime = AnimationTime - ((CurrentTime - PreviousTime) * MatchedAssetPlayRate);

	// Calculate the root transform. 
	// We do this by aligning and projecting the matched animation asset twice,
	// first to the 'initial' transform, and then to the 'target' transform, and blending the results based on time proximity.

	FTransform InitialAnimSpaceRootTransform = AnimSequence->ExtractRootTrackTransform(FAnimExtractContext((double)MatchedAssetTime), nullptr);
	FTransform CurrentAnimSpaceRootTransform = AnimSequence->ExtractRootTrackTransform(FAnimExtractContext((double)AnimationTime), nullptr);
	FTransform TargetAnimSpaceRootTransform = AnimSequence->ExtractRootTrackTransform(FAnimExtractContext((double)(AnimationTime + (TimeToTarget * MatchedAssetPlayRate))), nullptr);

	if (InverseMeshToActorRotation)
	{
		InitialAnimSpaceRootTransform.SetTranslation(InverseMeshToActorRotation.GetValue() * InitialAnimSpaceRootTransform.GetTranslation());
		CurrentAnimSpaceRootTransform.SetTranslation(InverseMeshToActorRotation.GetValue() * CurrentAnimSpaceRootTransform.GetTranslation());
		TargetAnimSpaceRootTransform.SetTranslation(InverseMeshToActorRotation.GetValue() * TargetAnimSpaceRootTransform.GetTranslation());
	}

	FTransform TargetTransformWorldSpace = StitchData.TargetTransform * SequenceTransformOrigin;

	FTransform WorldSpaceProjectedFromStart = CurrentAnimSpaceRootTransform.GetRelativeTransform(InitialAnimSpaceRootTransform) * InitialRootTransform;
	FTransform WorldSpaceProjectedFromTarget = CurrentAnimSpaceRootTransform.GetRelativeTransform(TargetAnimSpaceRootTransform) * TargetTransformWorldSpace;

	FTransform RootTransformWorldSpace;
	// TODO: Protect against division by 0
	float BlendWeight = ((CurrentTime - InitialTime) / (TimeToTarget + CurrentTime - InitialTime));
	RootTransformWorldSpace.Blend(WorldSpaceProjectedFromStart, WorldSpaceProjectedFromTarget, BlendWeight);

	FDeltaTimeRecord DeltaTime;
	DeltaTime.Set(PreviousAnimationTime, AnimationTime-PreviousAnimationTime);
	const FAnimExtractContext ExtractionContext((double)AnimationTime, false, DeltaTime, false);
		
	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Bones))
	{
		FDecompressionTools::GetAnimationPose(AnimSequence, ExtractionContext, Keyframe.Pose, bUseRawData);

		int32 RootIndex = Keyframe.Pose.GetRefPose().GetLODBoneIndexFromSkeletonBoneIndex(0);
		if (StitchData.SwapRootBone == ESwapRootBone::SwapRootBone_None)
		{
			Keyframe.Pose.LocalTransformsView[RootIndex] = RootTransformWorldSpace;
		}
		else
		{
			Keyframe.Pose.LocalTransformsView[RootIndex] = FTransform::Identity;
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

	if (EnumHasAnyFlags(VM.GetFlags(), EEvaluationFlags::Attributes | EEvaluationFlags::Trajectory))
	{
		FTransformAnimationAttribute* RootMotionAttribute = Keyframe.Attributes.FindOrAdd<FTransformAnimationAttribute>(AnimMixerComponents->RootTransformAttributeId);
		RootMotionAttribute->Value = RootTransformWorldSpace;
	}

	VM.PushValue(KEYFRAME_STACK_NAME, MakeUnique<FKeyframeState>(MoveTemp(Keyframe)));
}

UMovieSceneStitchAnimSection::UMovieSceneStitchAnimSection(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
	BlendType = EMovieSceneBlendType::Absolute;
}

EMovieSceneChannelProxyType UMovieSceneStitchAnimSection::CacheChannelProxy()
{
	FMovieSceneChannelProxyData Channels;

#if WITH_EDITOR

	static FMovieSceneChannelMetaData MetaData("Weight", LOCTEXT("WeightChannelName", "Weight"));
	MetaData.bCanCollapseToTrack = false;

	Channels.Add(Weight, MetaData, TMovieSceneExternalValue<float>());

#else

	Channels.Add(Weight);

#endif

	ChannelProxy = MakeShared<FMovieSceneChannelProxy>(MoveTemp(Channels));
	return EMovieSceneChannelProxyType::Dynamic;
}

float UMovieSceneStitchAnimSection::GetTotalWeightValue(FFrameTime InTime) const
{
	float ManualWeight = 1.f;
	Weight.Evaluate(InTime, ManualWeight);
	return ManualWeight * EvaluateEasing(InTime);
}

UObject* UMovieSceneStitchAnimSection::GetSourceObject() const
{
	return StitchDatabase;
}

void UMovieSceneStitchAnimSection::ImportEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& InParams, FImportedEntity* OutImportedEntity)
{
	using namespace UE::MovieScene;

	const FBuiltInComponentTypes* BuiltInComponents = FBuiltInComponentTypes::Get();
	const FMovieSceneTracksComponentTypes* TrackComponents = FMovieSceneTracksComponentTypes::Get();
	const FPoseSearchTracksComponentTypes* PoseSearchTrackComponents = FPoseSearchTracksComponentTypes::Get();
	const FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();

	const FGuid ObjectBindingID = InParams.GetObjectBindingID();

	if (!ObjectBindingID.IsValid())
	{
		return;
	}

	FMovieSceneStitchAnimComponentData StitchData;
	StitchData.StitchDatabase = StitchDatabase;
	StitchData.TargetPoseAsset = TargetPoseAsset;
	StitchData.TargetAnimationTimeSeconds = TargetAnimationTimeSeconds;
	StitchData.TargetTransform = TargetTransform;
	StitchData.StartFrame = GetInclusiveStartFrame();
	StitchData.EndFrame = GetExclusiveEndFrame();
	StitchData.SwapRootBone = SwapRootBone;
	
	// Make a default eval task. This will be filled out more by the stitch system
	TSharedPtr<FMovieSceneStitchAnimEvaluationTask> EvalTask = MakeShared<FMovieSceneStitchAnimEvaluationTask>();
	EvalTask->StitchData = StitchData;

	OutImportedEntity->AddBuilder(
		FEntityBuilder()
		.Add(PoseSearchTrackComponents->StitchAnim, StitchData)
		.Add(BuiltInComponents->GenericObjectBinding, ObjectBindingID)
		.Add(BuiltInComponents->BoundObjectResolver, UMovieSceneSkeletalAnimationSystem::ResolveSkeletalMeshComponentBinding)
		.AddConditional(BuiltInComponents->WeightChannel, &Weight, Weight.HasAnyData())
		.AddTag(TrackComponents->Tags.AnimMixerPoseProducer)
		.Add(AnimMixerComponents->Priority, MixedAnimationPriority)
		.Add(AnimMixerComponents->Target, MixedAnimationTarget)
		.Add(AnimMixerComponents->Task, EvalTask)
		.Add(AnimMixerComponents->RootMotionSettings, FMovieSceneRootMotionSettings{StitchData.SwapRootBone, EMovieSceneRootMotionSpace::WorldSpace})
		.AddTag(AnimMixerComponents->Tags.RequiresBlending)
	);
}

double FMovieSceneStitchAnimComponentData::MapTimeToSectionSeconds(FFrameTime InPosition, FFrameRate InFrameRate) const
{
	return InFrameRate.AsSeconds(InPosition - StartFrame);
}

#undef LOCTEXT_NAMESPACE 


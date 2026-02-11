// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneRootMotionSection.h"

#include "AnimMixerComponentTypes.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "EntitySystem/BuiltInComponentTypes.h"
#include "Evaluation/MovieSceneEvaluationField.h"
#include "MovieSceneTrack.h"
#include "Systems/MovieSceneSkeletalAnimationSystem.h"
#include "Tracks/MovieSceneCommonAnimationTrack.h"

UMovieSceneRootMotionSection::UMovieSceneRootMotionSection(const FObjectInitializer& ObjInit)
	: Super(ObjInit)
{
	RootDestinationChannel.SetEnum(StaticEnum<EMovieSceneRootMotionDestination>());
	RootDestinationChannel.SetDefault((uint8)EMovieSceneRootMotionDestination::RootBone);

	SectionRange.Value = TRange<FFrameNumber>::All();
}

EMovieSceneChannelProxyType UMovieSceneRootMotionSection::CacheChannelProxy()
{
	FMovieSceneChannelProxyData Channels;

#if WITH_EDITOR

	static FMovieSceneChannelMetaData MetaData("RootDestination", NSLOCTEXT("AnimMixer", "RootDestinationName", "Root Destination"));
	MetaData.bCanCollapseToTrack = false;

	Channels.Add(RootDestinationChannel, MetaData, TMovieSceneExternalValue<uint8>());

#else

	Channels.Add(RootDestinationChannel);

#endif

	ChannelProxy = MakeShared<FMovieSceneChannelProxy>(MoveTemp(Channels));
	return EMovieSceneChannelProxyType::Static;
}

int32 UMovieSceneRootMotionSection::GetRowSortOrder() const
{
	// Always sort root destination sections to the top
	return MIN_int32;
}

void UMovieSceneRootMotionSection::ImportEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& Params, FImportedEntity* OutImportedEntity)
{
	using namespace UE::MovieScene;

	const FBuiltInComponentTypes*   BuiltInComponents   = FBuiltInComponentTypes::Get();
	const FAnimMixerComponentTypes* AnimMixerComponents = FAnimMixerComponentTypes::Get();

	if (Params.GetObjectBindingID().IsValid())
	{
		UMovieSceneAnimationMixerTrack* AnimTrack = GetTypedOuter<UMovieSceneAnimationMixerTrack>();

		OutImportedEntity->AddBuilder(
			FEntityBuilder()
			.Add(BuiltInComponents->GenericObjectBinding, Params.GetObjectBindingID())
			.Add(BuiltInComponents->BoundObjectResolver, UMovieSceneSkeletalAnimationSystem::ResolveSkeletalMeshComponentBinding)
			.Add(AnimMixerComponents->Target, AnimTrack->MixedAnimationTarget)
			.Add(BuiltInComponents->ByteChannel, FSourceByteChannel{ &RootDestinationChannel })
			.AddDefaulted(AnimMixerComponents->RootDestination)
		);
	}
}

bool UMovieSceneRootMotionSection::PopulateEvaluationFieldImpl(const TRange<FFrameNumber>& EffectiveRange, const FMovieSceneEvaluationFieldEntityMetaData& InMetaData, FMovieSceneEntityComponentFieldBuilder* OutFieldBuilder)
{
	if (RootDestinationChannel.HasAnyData())
	{
		const int32 MetaDataIndex = OutFieldBuilder->AddMetaData(InMetaData);
		OutFieldBuilder->AddPersistentEntity(EffectiveRange, this, 0, MetaDataIndex);
	}

	return true;
}

FTransform UMovieSceneRootMotionSection::GetAccumulatedOffsetAt(FFrameTime Time) const
{
	if (GapBehavior != EMovieSceneRootMotionGapBehavior::PersistPreviousTransform)
	{
		return FTransform::Identity;
	}

	// Check if the cache needs rebuilding (track's sections have changed)
	if (UMovieSceneCommonAnimationTrack* Track = GetTypedOuter<UMovieSceneCommonAnimationTrack>())
	{
		if (Track->RootMotionParams.bRootMotionsDirty)
		{
			RebuildAccumulatedOffsetCache();
			Track->RootMotionParams.bRootMotionsDirty = false;
		}
	}

	// Find the most recent accumulated offset before the given time
	FTransform Result = FTransform::Identity;
	FFrameNumber TimeFrame = Time.FloorToFrame();

	for (const FRootMotionAccumulatedOffset& Offset : AccumulatedOffsetCache)
	{
		if (Offset.StartFrame <= TimeFrame)
		{
			Result = Offset.AccumulatedOffset;
		}
		else
		{
			break;
		}
	}

	return Result;
}

void UMovieSceneRootMotionSection::RebuildAccumulatedOffsetCache() const
{
	AccumulatedOffsetCache.Reset();

	UMovieSceneTrack* OwningTrack = GetTypedOuter<UMovieSceneTrack>();
	if (!OwningTrack)
	{
		return;
	}

	// Collect sections with root motion settings that have KeepState enabled
	TArray<TPair<UMovieSceneSection*, UMovieSceneRootMotionSettingsDecoration*>> SectionsWithKeepState;

	for (UMovieSceneSection* Section : OwningTrack->GetAllSections())
	{
		if (!Section || !Section->HasEndFrame())
		{
			continue;
		}

		UMovieSceneRootMotionSettingsDecoration* Settings = Section->FindDecoration<UMovieSceneRootMotionSettingsDecoration>();
		if (Settings && Settings->bKeepStateAfterSectionEnds)
		{
			SectionsWithKeepState.Add(TPair<UMovieSceneSection*, UMovieSceneRootMotionSettingsDecoration*>(Section, Settings));
		}
	}

	// Sort by section end frame (when the accumulated offset takes effect)
	SectionsWithKeepState.Sort([](const auto& A, const auto& B)
	{
		return A.Key->GetExclusiveEndFrame() < B.Key->GetExclusiveEndFrame();
	});

	// Build the accumulated offset cache
	FTransform RunningAccumulatedOffset = FTransform::Identity;

	for (const auto& Pair : SectionsWithKeepState)
	{
		UMovieSceneSection* Section = Pair.Key;
		UMovieSceneRootMotionSettingsDecoration* Settings = Pair.Value;

		FVector LocationOffset = Settings->MatchedLocationOffset;
		FRotator RotationOffset = Settings->MatchedRotationOffset;

		FTransform SectionOffset(RotationOffset.Quaternion(), LocationOffset);

		// Accumulate the offset
		RunningAccumulatedOffset = SectionOffset * RunningAccumulatedOffset;

		// Add to cache - this offset takes effect when the section ends
		FRootMotionAccumulatedOffset CacheEntry;
		CacheEntry.StartFrame = Section->GetExclusiveEndFrame();
		CacheEntry.AccumulatedOffset = RunningAccumulatedOffset;
		CacheEntry.Weight = 1.0f;

		AccumulatedOffsetCache.Add(CacheEntry);
	}
}

// Copyright Epic Games, Inc. All Rights Reserved.

#include "MovieSceneRootMotionSection.h"

#include "AnimMixerBakeEvaluation.h"
#include "AnimMixerComponentTypes.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "EntitySystem/BuiltInComponentTypes.h"
#include "Evaluation/MovieSceneEvaluationField.h"
#include "MovieSceneAnimTransitionSectionBase.h"
#include "MovieSceneTrack.h"
#include "Systems/MovieSceneSkeletalAnimationSystem.h"
#include "Tracks/MovieSceneCommonAnimationTrack.h"

UMovieSceneRootMotionSection::UMovieSceneRootMotionSection(const FObjectInitializer& ObjInit)
	: Super(ObjInit)
{
	RootDestinationChannel.SetEnum(StaticEnum<EMovieSceneRootMotionDestination>());
	RootDestinationChannel.SetDefault((uint8)EMovieSceneRootMotionDestination::RootBone);

	SectionRange.Value = TRange<FFrameNumber>::All();

	// Invalidate root motion caches whenever this section is modified.
	OnSignatureChanged().AddWeakLambda(this, [this]()
	{
		if (UMovieSceneAnimationMixerTrack* MixerTrack = GetTypedOuter<UMovieSceneAnimationMixerTrack>())
		{
			MixerTrack->InvalidateAccumulatedOffsetCache();
		}
	});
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

		const bool bPersistGaps = (GapBehavior == EMovieSceneRootMotionGapBehavior::PersistPreviousTransform);

		OutImportedEntity->AddBuilder(
			FEntityBuilder()
			.Add(BuiltInComponents->GenericObjectBinding, Params.GetObjectBindingID())
			.Add(BuiltInComponents->BoundObjectResolver, UMovieSceneSkeletalAnimationSystem::ResolveSkeletalMeshComponentBinding)
			.Add(AnimMixerComponents->Target, AnimTrack->MixedAnimationTarget)
			.Add(BuiltInComponents->ByteChannel, FSourceByteChannel{ &RootDestinationChannel })
			.AddDefaulted(AnimMixerComponents->RootDestination)
			.Add(AnimMixerComponents->GapBehavior, GapBehavior)
			.Add(AnimMixerComponents->EntityOwner, FObjectKey(this))
			.Add(AnimMixerComponents->Priority, MIN_int32)
			// Add a null Task so the mixer system creates a gap sentinel entry,
			// keeping the mixer alive during gaps for root motion persistence.
			.AddConditional(AnimMixerComponents->Task, TSharedPtr<FAnimNextEvaluationTask>(), bPersistGaps)
		);
	}
}

bool UMovieSceneRootMotionSection::PopulateEvaluationFieldImpl(const TRange<FFrameNumber>& EffectiveRange, const FMovieSceneEvaluationFieldEntityMetaData& InMetaData, FMovieSceneEntityComponentFieldBuilder* OutFieldBuilder)
{
	if (RootDestinationChannel.HasAnyData()
		|| GapBehavior == EMovieSceneRootMotionGapBehavior::PersistPreviousTransform)
	{
		const int32 MetaDataIndex = OutFieldBuilder->AddMetaData(InMetaData);
		OutFieldBuilder->AddPersistentEntity(EffectiveRange, this, 0, MetaDataIndex);
	}

	return true;
}

FTransform UMovieSceneRootMotionSection::GetAccumulatedOffsetAt(FFrameTime Time) const
{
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

FTransform UMovieSceneRootMotionSection::GetAnimSpaceAccumulatedOffsetAt(FFrameTime Time) const
{
	FTransform Result = FTransform::Identity;
	FFrameNumber TimeFrame = Time.FloorToFrame();

	for (const FRootMotionAccumulatedOffset& Offset : AccumulatedOffsetCache)
	{
		if (Offset.StartFrame <= TimeFrame)
		{
			Result = Offset.AnimSpaceAccumulatedOffset;
		}
		else
		{
			break;
		}
	}

	return Result;
}

void UMovieSceneRootMotionSection::RebuildAccumulatedOffsetCache(
	UMovieSceneEntitySystemLinker* Linker,
	UE::MovieScene::FInstanceHandle InstanceHandle,
	UMovieSceneAnimationMixerTrack* MixerTrack)
{
	using namespace UE::MovieScene;

	AccumulatedOffsetCache.Reset();

	UMovieSceneTrack* OwningTrack = GetTypedOuter<UMovieSceneTrack>();
	if (!OwningTrack || !Linker || !MixerTrack)
	{
		return;
	}

	// Collect KeepState sections and transitions
	TSet<UMovieSceneSection*> KeepStateSectionSet;
	TArray<UMovieSceneAnimTransitionSectionBase*> Transitions;

	for (UMovieSceneSection* Section : OwningTrack->GetAllSections())
	{
		if (!Section)
		{
			continue;
		}

		if (auto* TransitionSection = Cast<UMovieSceneAnimTransitionSectionBase>(Section))
		{
			if (TransitionSection->IsValid())
			{
				Transitions.Add(TransitionSection);
			}
			continue;
		}

		if (!Section->HasEndFrame())
		{
			continue;
		}

		auto* Settings = Section->FindDecoration<UMovieSceneRootMotionSettingsDecoration>();
		if (Settings && Settings->GetKeepStateAfterSectionEnds())
		{
			KeepStateSectionSet.Add(Section);
		}
	}

	// Build a unified list of all cache entries sorted by start frame.
	// Processing left to right ensures each entry's accumulated offset
	// lookup finds correct values from previously computed entries.
	struct FPendingEntry
	{
		FFrameNumber EntryStartFrame;
		UMovieSceneSection* Section;
		FFrameTime EvalTime;
	};

	TArray<FPendingEntry> PendingEntries;

	for (UMovieSceneSection* Section : KeepStateSectionSet)
	{
		FPendingEntry Entry;
		Entry.EntryStartFrame = Section->GetExclusiveEndFrame();
		Entry.Section = Section;
		Entry.EvalTime = FFrameTime(Section->GetExclusiveEndFrame() - 1);
		PendingEntries.Add(Entry);
	}

	for (UMovieSceneAnimTransitionSectionBase* Transition : Transitions)
	{
		if (!KeepStateSectionSet.Contains(Transition->FromSection.Get()))
		{
			continue;
		}

		TRange<FFrameNumber> TransitionRange = Transition->GetRange();
		if (TransitionRange.IsEmpty() || !TransitionRange.HasLowerBound() || !TransitionRange.HasUpperBound())
		{
			continue;
		}

		FFrameNumber TransitionStart = TransitionRange.GetLowerBoundValue();
		FFrameNumber TransitionEnd = TransitionRange.GetUpperBoundValue();

		{
			FPendingEntry Entry;
			Entry.EntryStartFrame = TransitionStart;
			Entry.Section = Transition->FromSection.Get();
			Entry.EvalTime = FFrameTime(TransitionStart);
			PendingEntries.Add(Entry);
		}

		if (Transition->FromSection
			&& Transition->FromSection->HasEndFrame()
			&& TransitionEnd != Transition->FromSection->GetExclusiveEndFrame())
		{
			FPendingEntry Entry;
			Entry.EntryStartFrame = TransitionEnd;
			Entry.Section = Transition->FromSection.Get();
			Entry.EvalTime = FFrameTime(TransitionEnd - 1);
			PendingEntries.Add(Entry);
		}
	}

	PendingEntries.Sort([](const FPendingEntry& A, const FPendingEntry& B)
	{
		return A.EntryStartFrame < B.EntryStartFrame;
	});

	for (const FPendingEntry& Pending : PendingEntries)
	{
		auto* Settings = Pending.Section->FindDecoration<UMovieSceneRootMotionSettingsDecoration>();
		const bool bUsesAccumulatedOffset = Settings
			&& Settings->GetRootTransformMode() == EMovieSceneRootMotionTransformMode::AccumulatedOffset;

		if (bUsesAccumulatedOffset && Settings->bInitialRootTransformValid)
		{
			// Bake in animation space (skip conversion), then combine
			// with the accumulated offset from earlier entries.
			AnimMixerBakeEvaluation::FBakeFilter Filter;
			Filter.IncludeOnlySections.Add(FObjectKey(Pending.Section));
			Filter.bSkipRootMotionConversion = true;

			AnimMixerBakeEvaluation::FBakeResult Result = AnimMixerBakeEvaluation::EvaluateAtTime(
				Linker, InstanceHandle, MixerTrack, Pending.EvalTime, Filter);

			FTransform Delta = Settings->InitialRootTransform.Inverse() * Result.RootMotionTransform;

			FRootMotionAccumulatedOffset CacheEntry;
			CacheEntry.StartFrame = Pending.EntryStartFrame;
			CacheEntry.Weight = 1.0f;

			if (Pending.Section->HasStartFrame())
			{
				FFrameTime StartTime(Pending.Section->GetInclusiveStartFrame());
				CacheEntry.AccumulatedOffset = Delta * GetAccumulatedOffsetAt(StartTime);
				CacheEntry.AnimSpaceAccumulatedOffset = Delta * GetAnimSpaceAccumulatedOffsetAt(StartTime);
			}
			else
			{
				CacheEntry.AccumulatedOffset = Delta;
				CacheEntry.AnimSpaceAccumulatedOffset = Delta;
			}
			AccumulatedOffsetCache.Add(CacheEntry);
		}
		else
		{
			// Non-AccumulatedOffset section: full bake with world conversion.
			// AnimationSpaceRootMotion is captured by the conversion task.
			AnimMixerBakeEvaluation::FBakeFilter Filter;
			Filter.IncludeOnlySections.Add(FObjectKey(Pending.Section));

			AnimMixerBakeEvaluation::FBakeResult Result = AnimMixerBakeEvaluation::EvaluateAtTime(
				Linker, InstanceHandle, MixerTrack, Pending.EvalTime, Filter);

			FRootMotionAccumulatedOffset CacheEntry;
			CacheEntry.StartFrame = Pending.EntryStartFrame;
			CacheEntry.AccumulatedOffset = Result.RootMotionTransform;
			CacheEntry.AnimSpaceAccumulatedOffset = Result.AnimationSpaceRootMotion;
			CacheEntry.Weight = 1.0f;
			AccumulatedOffsetCache.Add(CacheEntry);
		}
	}

	bAccumulatedOffsetCacheDirty = false;
}

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Channels/MovieSceneByteChannel.h"
#include "EntitySystem/IMovieSceneEntityProvider.h"
#include "MovieSceneSection.h"
#include "MovieSceneAnimationMixerTrack.h"
#include "MovieSceneRootMotionSection.generated.h"

UENUM()
enum class EMovieSceneRootMotionDestination : uint8
{
	/** Throw away any transform on the root bone */
	Discard,
	/** Leave the root bone with whatever transform it ended up with after evaluation */
	RootBone,
	/** Copy the root bone's transform onto the owning Component, and reset the root transform */
	Component,
	/** Copy the root bone's transform onto the owning Actor, and reset the root transform */
	Actor,
	/** Leave the root motion transform on an attribute for external systems to pick up */
	Attribute,
};

/** Behavior during gaps where no root motion sections are active */
UENUM()
enum class EMovieSceneRootMotionGapBehavior : uint8
{
	/** Reset to origin during gaps - current default behavior */
	ResetToOrigin,
	/** Persist the transform from the previous section that had KeepState enabled */
	PersistPreviousTransform
};

/** Cached accumulated offset from sections with KeepState enabled */
USTRUCT()
struct FRootMotionAccumulatedOffset
{
	GENERATED_BODY()

	/** Frame at which this accumulated offset takes effect */
	UPROPERTY()
	FFrameNumber StartFrame;

	/** The accumulated transform offset at this point */
	UPROPERTY()
	FTransform AccumulatedOffset = FTransform::Identity;

	/** Weight of this offset for blending */
	UPROPERTY()
	float Weight = 1.0f;
};

/**
 * Section that controls where root motion is applied for animation mixer tracks.
 * Created internally by UMovieSceneRootMotionTargetDecoration - not added directly.
 */
UCLASS(MinimalAPI, meta=(DisplayName="Root Motion Target", Hidden))
class UMovieSceneRootMotionSection
	: public UMovieSceneSection
	, public IMovieSceneEntityProvider
	, public IMovieSceneAnimationMixerItemInterface
{
	GENERATED_BODY()

public:

	UMovieSceneRootMotionSection(const FObjectInitializer& Init);

	virtual int32 GetRowSortOrder() const;

	virtual FColor GetMixerItemTint() const override
	{
		return MixerTintOverride;
	}

	virtual EMovieSceneChannelProxyType CacheChannelProxy() override;

	virtual void ImportEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& Params, FImportedEntity* OutImportedEntity) override;
	virtual bool PopulateEvaluationFieldImpl(const TRange<FFrameNumber>& EffectiveRange, const FMovieSceneEvaluationFieldEntityMetaData& InMetaData, FMovieSceneEntityComponentFieldBuilder* OutFieldBuilder) override;

	/** Get the accumulated offset at a given time*/
	MOVIESCENEANIMMIXER_API FTransform GetAccumulatedOffsetAt(FFrameTime Time) const;

	/** Rebuild the accumulated offset cache when sections change. */
	MOVIESCENEANIMMIXER_API void RebuildAccumulatedOffsetCache() const;

public:

	/** How to handle gaps where no sections with root motion are active */
	UPROPERTY(EditAnywhere, Category="Root Motion")
	EMovieSceneRootMotionGapBehavior GapBehavior = EMovieSceneRootMotionGapBehavior::ResetToOrigin;

	/** Cached accumulated offsets from sections with KeepState enabled. Mutable for lazy rebuilding. */
	UPROPERTY(Transient)
	mutable TArray<FRootMotionAccumulatedOffset> AccumulatedOffsetCache;

private:

	UPROPERTY()
	FMovieSceneByteChannel RootDestinationChannel;

	FColor MixerTintOverride = FColor(20, 70, 70, 200);
};

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Decorations/IMovieSceneChannelDecoration.h"
#include "Decorations/IMovieSceneSectionDecoration.h"
#include "EntitySystem/IMovieSceneEntityDecorator.h"
#include "MovieSceneMixedAnimationTarget.h"
#include "MovieSceneNameableTrack.h"
#include "StructUtils/InstancedStruct.h"
#include "Tracks/MovieSceneCommonAnimationTrack.h"
#include "MovieSceneAnimationMixerTrack.generated.h"

UINTERFACE(MinimalAPI)
class UMovieSceneAnimationSectionInterface : public UInterface
{
	GENERATED_BODY()
};


class IMovieSceneAnimationSectionInterface
{
public:
	GENERATED_BODY()

	virtual int32 GetRowSortOrder() const = 0;
};

UCLASS(MinimalAPI)
class UMovieSceneAnimationSectionDecoration
	: public UMovieSceneSignedObject
	, public IMovieSceneSectionDecoration
	, public IMovieSceneAnimationSectionInterface
{
	GENERATED_BODY()

	virtual int32 GetRowSortOrder() const
	{
		return RowSortOrder;
	}

	UPROPERTY()
	int32 RowSortOrder = 0;
};

UCLASS(MinimalAPI)
class UMovieSceneAnimationBaseTransformDecoration
	: public UMovieSceneSignedObject
	, public IMovieSceneChannelDecoration
	, public IMovieSceneEntityDecorator
{
	GENERATED_BODY()

	UMovieSceneAnimationBaseTransformDecoration(const FObjectInitializer& ObjInit);

	virtual EMovieSceneChannelProxyType PopulateChannelProxy(FMovieSceneChannelProxyData& OutProxyData) override;
	virtual void ExtendEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& Params, FImportedEntity* OutImportedEntity) override;

	UPROPERTY()
	FMovieSceneDoubleChannel Location[3];

	UPROPERTY()
	FMovieSceneDoubleChannel Rotation[3];
};


/**
 *
 */
UCLASS(MinimalAPI)
class UMovieSceneAnimationMixerTrack
	: public UMovieSceneCommonAnimationTrack
{
	GENERATED_BODY()

public:

	UMovieSceneAnimationMixerTrack(const FObjectInitializer& Init);

	virtual bool FixRowIndices() override;
	virtual bool SupportsType(TSubclassOf<UMovieSceneSection> SectionClass) const override;

	virtual void OnSectionAddedImpl(UMovieSceneSection* Secton) override;

#if WITH_EDITORONLY_DATA

	virtual FText GetTrackRowDisplayName(int32 RowIndex) const override;
	virtual FText GetDefaultDisplayName() const override;
	virtual bool CanRename() const override;
#endif

public:

	UPROPERTY(EditAnywhere, Category = "Mixed Animation")
	TInstancedStruct<FMovieSceneMixedAnimationTarget> MixedAnimationTarget;
};

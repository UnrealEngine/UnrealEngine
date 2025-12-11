// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneByteChannel.h"
#include "Decorations/IMovieSceneChannelDecoration.h"
#include "Decorations/IMovieSceneSectionDecoration.h"
#include "EntitySystem/IMovieSceneEntityDecorator.h"
#include "MovieSceneMixedAnimationTarget.h"
#include "MovieSceneNameableTrack.h"
#include "MovieSceneAnimationMixerItemInterface.h"
#include "StructUtils/InstancedStruct.h"
#include "Tracks/MovieSceneCommonAnimationTrack.h"
#include "Systems/MovieSceneRootMotionSystem.h"
#include "MovieSceneAnimationMixerTrack.generated.h"

class UMovieSceneAnimationMixerLayer;

USTRUCT()
struct FMovieSceneByteChannelDefaultOnly : public FMovieSceneByteChannel
{
	GENERATED_BODY()

	bool SerializeFromMismatchedTag(const FPropertyTag& Tag, FStructuredArchive::FSlot Slot);
};

template<>
struct TStructOpsTypeTraits<FMovieSceneByteChannelDefaultOnly> : public TStructOpsTypeTraitsBase2<FMovieSceneByteChannelDefaultOnly>
{
	enum { WithStructuredSerializeFromMismatchedTag = true };
};

template<>
struct TMovieSceneChannelTraits<FMovieSceneByteChannelDefaultOnly> : TMovieSceneChannelTraitsBase<FMovieSceneByteChannelDefaultOnly>
{
#if WITH_EDITOR

	/** Byte channels can have external values (ie, they can get their values from external objects for UI purposes) */
	typedef TMovieSceneExternalValue<uint8> ExtendedEditorDataType;

#endif
};

UCLASS(MinimalAPI)
class UMovieSceneAnimationSectionDecoration
	: public UMovieSceneSignedObject
	, public IMovieSceneEntityDecorator
	, public IMovieSceneSectionDecoration
	, public IMovieSceneAnimationMixerItemInterface
{
	GENERATED_BODY()

public:

	UPROPERTY()
	TObjectPtr<UMovieSceneAnimationMixerTrack> MixerTrack;

protected: 

	virtual void ExtendEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& Params, FImportedEntity* OutImportedEntity) override;

	virtual FColor GetMixerItemTint() const override
	{
		return MixerTintOverride;
	}

private:
	FColor MixerTintOverride = FColor();
};

UCLASS(MinimalAPI)
class UMovieSceneAnimationBaseTransformDecoration
	: public UMovieSceneSignedObject
	, public IMovieSceneChannelDecoration
	, public IMovieSceneEntityDecorator
{
public:

	GENERATED_BODY()

	UMovieSceneAnimationBaseTransformDecoration(const FObjectInitializer& ObjInit);

	MOVIESCENEANIMMIXER_API EMovieSceneRootMotionTransformMode GetRootTransformMode() const;

	virtual EMovieSceneChannelProxyType PopulateChannelProxy(FMovieSceneChannelProxyData& OutProxyData) override;
	virtual void ExtendEntityImpl(UMovieSceneEntitySystemLinker* EntityLinker, const FEntityImportParams& Params, FImportedEntity* OutImportedEntity) override;

	UPROPERTY()
	FMovieSceneDoubleChannel Location[3];

	UPROPERTY()
	FMovieSceneDoubleChannel Rotation[3];

	UPROPERTY(EditAnywhere, Category="Root Transform")
	FVector RootOriginLocation;

	UPROPERTY()
	FMovieSceneByteChannelDefaultOnly RootMotionSpace;

	UPROPERTY()
	FMovieSceneByteChannelDefaultOnly TransformMode;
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
	virtual void OnSectionRemovedImpl(UMovieSceneSection* Section) override;

	MOVIESCENEANIMMIXER_API virtual void AddSectionWithAutoRow(UMovieSceneSection* Section) override;
	MOVIESCENEANIMMIXER_API virtual int32 ComputeNextAvailableRowIndex() const override;

#if WITH_EDITORONLY_DATA

	virtual FText GetTrackRowDisplayName(int32 RowIndex) const override;
	virtual FText GetDefaultDisplayName() const override;
	virtual bool CanRename() const override;
#endif

	MOVIESCENEANIMMIXER_API virtual UMovieSceneTrack* AddChildTrack(FGuid ObjectBinding, TSubclassOf<UMovieSceneTrack> TrackClass, int32 RowIndex) override;
	MOVIESCENEANIMMIXER_API int32 GetNextChildTrackRowIndex() const;
	MOVIESCENEANIMMIXER_API virtual void GetAllChildTracks(TArray<TObjectPtr<UMovieSceneTrack>>& OutChildTracks) const override;
	MOVIESCENEANIMMIXER_API void RemoveChildTrack(UMovieSceneTrack* Track);

	MOVIESCENEANIMMIXER_API UMovieSceneTrack* GetChildTrackAtRow(int32 RowIndex) const;

	MOVIESCENEANIMMIXER_API bool IsChildTrack(UMovieSceneTrack* Track) const;
	MOVIESCENEANIMMIXER_API int32 GetChildTrackRow(UMovieSceneTrack* Track) const;
	MOVIESCENEANIMMIXER_API void SetChildTrackRow(UMovieSceneTrack* Track, int32 NewRowIndex);

	// Layer Management
	// Note: Layer index is implicitly the row index. Sections use Section->GetRowIndex(),
	// Child tracks are referenced by individual layers, and cached in ChildTracks map. 
	// Layers array is kept sorted by row index.

	/** Create or get a layer at the specified row index */
	MOVIESCENEANIMMIXER_API UMovieSceneAnimationMixerLayer* GetOrCreateLayer(int32 RowIndex);

	/** Get the layer at the specified row index (returns null if doesn't exist) */
	MOVIESCENEANIMMIXER_API UMovieSceneAnimationMixerLayer* GetLayer(int32 RowIndex) const;

	/** Get all layers (sorted by row index) */
	MOVIESCENEANIMMIXER_API const TArray<TObjectPtr<UMovieSceneAnimationMixerLayer>>& GetLayers() const { return Layers; }

	/** Get the layer containing the given section (uses section's row index) */
	MOVIESCENEANIMMIXER_API UMovieSceneAnimationMixerLayer* GetLayerForSection(UMovieSceneSection* Section) const;

	/** Get the layer containing the given child track */
	MOVIESCENEANIMMIXER_API UMovieSceneAnimationMixerLayer* GetLayerForChildTrack(UMovieSceneTrack* Track) const;

	/** Insert a new empty layer at the specified index, shifting existing layers down */
	MOVIESCENEANIMMIXER_API UMovieSceneAnimationMixerLayer* InsertLayer(int32 InsertIndex);

public: 
	UPROPERTY(EditAnywhere, Category = "Mixed Animation")
	TInstancedStruct<FMovieSceneMixedAnimationTarget> MixedAnimationTarget;

private:
	// Row assignment for child tracks
	UPROPERTY()
	TMap<TObjectPtr<UMovieSceneTrack>, int32> ChildTracks;

	// Layers organizing sections and child tracks by row index
	// Array is kept sorted by row index for efficient lookup
	UPROPERTY()
	TArray<TObjectPtr<UMovieSceneAnimationMixerLayer>> Layers;
};

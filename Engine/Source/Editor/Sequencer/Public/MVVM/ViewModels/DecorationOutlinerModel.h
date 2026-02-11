// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "ISequencerTrackEditor.h"
#include "OutlinerItemModel.h"
#include "MVVM/Extensions/IDeletableExtension.h"
#include "MVVM/Extensions/ILockableExtension.h"
#include "MVVM/Extensions/ITopLevelChannelHolderExtension.h"
#include "MVVM/Extensions/ITrackAreaExtension.h"
#include "MVVM/ViewModels/CategoryModel.h"

class UMovieSceneTrackRowDecoration;
struct FMovieSceneChannelProxy;

#define UE_API SEQUENCER_API

namespace UE::Sequencer
{

class FDecorationOutlinerModel
	: public FOutlinerItemModel
	, public ITrackAreaExtension
	, public ILockableExtension
	, public IDeletableExtension
	, public ITopLevelChannelHolderExtension
{
public:
	UE_SEQUENCER_DECLARE_CASTABLE_API(SEQUENCER_API, FDecorationOutlinerModel
		, FOutlinerItemModel
		, ITrackAreaExtension
		, ILockableExtension
		, IDeletableExtension
		, ITopLevelChannelHolderExtension);

	UE_API explicit FDecorationOutlinerModel(UMovieSceneTrack* InParentTrack, UMovieSceneDecorationContainerObject* InDecorationContainer);
	UE_API virtual ~FDecorationOutlinerModel() override;

	/* FViewModel Interface */
	UE_API virtual void OnConstruct() override;

	/* FOutlinerItemModel */
	UE_API virtual void BuildContextMenu(FMenuBuilder& MenuBuilder) override;
	UE_API virtual void BuildSidebarMenu(FMenuBuilder& MenuBuilder) override;

	/* IOutlinerExtension */
	UE_API virtual FOutlinerSizing GetOutlinerSizing() const override;
	UE_API virtual TSharedPtr<SWidget> CreateOutlinerViewForColumn(const FCreateOutlinerViewParams& InParams, const FName& InColumnName) override;
	UE_API virtual FText GetLabel() const override;

	/* ITopLevelChannelHolderExtension */
	UE_API virtual FViewModelChildren GetTopLevelChannels() override;

	/* ITrackAreaExtension */
	UE_API virtual FTrackAreaParameters GetTrackAreaParameters() const override;
	UE_API virtual FViewModelVariantIterator GetTrackAreaModelList() const override;
	UE_API virtual FViewModelVariantIterator GetTopLevelChildTrackAreaModels() const override;

	/* IDeletableExtension */
	UE_API virtual bool CanDelete(FText* OutErrorMessage) const override;
	UE_API virtual void Delete() override;

	/* ILockableExtension */
	UE_API virtual ELockableLockState GetLockState() const override;
	UE_API virtual void SetIsLocked(bool bIsLocked) override;

	UE_API TWeakObjectPtr<UMovieSceneDecorationContainerObject> GetDecorationContainer() const { return WeakDecorationContainer; }

	// Get all decoration objects from this model's container. Used for sidebar property display.
	UE_API TArray<UObject*> GetDecorations() const;

	// Delete a specific decoration by class. Called by FDecorationCategoryModel when its row is deleted.
	UE_API void DeleteDecoration(UClass* DecorationClass);

	// Returns true if the container's decorations have changed since the last OnConstruct.
	UE_API bool NeedsReconstruct() const;

private:

	FViewModelListHead DecoratorList{EViewModelListType::Outliner};

	TWeakObjectPtr<UMovieSceneTrack> WeakParentTrack;

	TWeakObjectPtr<UMovieSceneDecorationContainerObject> WeakDecorationContainer;

	TSharedPtr<ISequencerTrackEditor> TrackEditor;

	// Channel proxies for IMovieSceneChannelDecoration decorations. Stored to keep channel handles valid.
	TArray<TSharedPtr<FMovieSceneChannelProxy>> ChannelDecorationProxies;

	// Tracks channel models added to section models so they can be removed during cleanup.
	TArray<TWeakViewModelPtr<FChannelModel>> TrackedChannelModels;

	// Decoration objects present when OnConstruct last ran. Used to detect when rebuild is needed.
	TArray<TWeakObjectPtr<UObject>> LastConstructedDecorations;

};

/**
 * Specialized category model for decoration channels that supports deletion of the specific decoration.
 * Used instead of FCategoryGroupModel when displaying channels from IMovieSceneChannelDecoration.
 */
class FDecorationCategoryModel
	: public FCategoryGroupModel
{
public:
	UE_SEQUENCER_DECLARE_CASTABLE_API(UE_API, FDecorationCategoryModel, FCategoryGroupModel);

	UE_API explicit FDecorationCategoryModel(FName InCategoryName, const FText& InDisplayText, UObject* InDecoration);

	/* IDeletableExtension - override to delete just this decoration */
	UE_API virtual bool CanDelete(FText* OutErrorMessage) const override;
	UE_API virtual void Delete() override;

	/** Get the decoration object this category represents */
	UE_API UObject* GetDecoration() const { return WeakDecoration.Get(); }

private:
	/** The decoration object this category represents */
	TWeakObjectPtr<UObject> WeakDecoration;
};

#undef UE_API
}

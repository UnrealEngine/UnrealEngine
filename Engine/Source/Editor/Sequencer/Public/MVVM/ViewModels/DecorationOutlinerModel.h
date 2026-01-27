// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "ISequencerTrackEditor.h"
#include "OutlinerItemModel.h"
#include "MVVM/Extensions/IConditionableExtension.h"
#include "MVVM/Extensions/IDeletableExtension.h"
#include "MVVM/Extensions/ILockableExtension.h"
#include "MVVM/Extensions/ITopLevelChannelHolderExtension.h"
#include "MVVM/Extensions/ITrackAreaExtension.h"

class UMovieSceneTrackRowDecoration;

#define UE_API SEQUENCER_API

namespace UE::Sequencer
{
DECLARE_DELEGATE(FOnOutlinerDeleted)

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

	UE_API FOnOutlinerDeleted& OnOutlinerDeleted() { return OnOutlinerDeletedDelegate; };

private:

	TViewModelPtr<class ITrackRowExtension> GetParentTrackRow() const;
	
	FViewModelListHead DecoratorList{EViewModelListType::Outliner};

	TWeakObjectPtr<UMovieSceneTrack> WeakParentTrack;
	
	TWeakObjectPtr<UMovieSceneDecorationContainerObject> WeakDecorationContainer;

	/** Track editor for the parent track */
	TSharedPtr<ISequencerTrackEditor> TrackEditor;

	/** Called to let the owning model know this outliner has been deleted. */
	FOnOutlinerDeleted OnOutlinerDeletedDelegate;
	
};
#undef UE_API
}



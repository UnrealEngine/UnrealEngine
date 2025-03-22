// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MVVM/ViewModels/TrackModel.h"
#include "NavigationToolObjectReference.h"
#include "Textures/SlateIcon.h"
#include "Tools/NavigationTool/Extensions/ISequenceLockableExtension.h"

class UMovieSceneSequence;
class UMovieSceneSection;
class UMovieSceneTrack;

namespace UE::Sequencer::NavigationTool
{

/**
 * 
 */
class SEQUENCER_API FNavigationToolTrack
	: public FNavigationToolObject
	, public ISequenceLockableExtension
{
public:
	UE_NAVIGATIONTOOL_INHERITS_WITH_SUPER(FNavigationToolTrack
		, FNavigationToolObject
		, ISequenceLockableExtension);

	FNavigationToolTrack(INavigationTool& InTool
		, const FNavigationToolItemPtr& InParentItem
		, UMovieSceneTrack* const InTrack
		, const TWeakObjectPtr<UMovieSceneSequence>& InSequence
		, const TWeakObjectPtr<UMovieSceneSection>& InSection
		, const int32 InSubSectionIndex);

	//~ Begin INavigationToolItem
	virtual void FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive) override;
	virtual bool CanBeTopLevel() const override { return false; }
	virtual TOptional<EItemDropZone> CanAcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone) override;
	virtual FReply AcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone) override;
	virtual FText GetDisplayName() const override;
	virtual const FSlateBrush* GetDefaultIconBrush() const override;
	virtual FSlateIcon GetIcon() const override;
	virtual bool IsSelected(const FNavigationToolScopedSelection& InSelection) const override;
	virtual void Select(FNavigationToolScopedSelection& InSelection) const override;
	//~ End INavigationToolItem

	//~ Begin ISequenceLockableExtension
	virtual EItemSequenceLockState GetLockState() const override;
	virtual void SetIsLocked(const bool bInIsLocked) override;
	//~ End ISequenceLockableExtension

	UMovieSceneTrack* GetTrack() const;

protected:
	//~ Begin FNavigationToolItem
	virtual FNavigationToolItemId CalculateItemId() const override;
	//~ End FNavigationToolItem

	//~ Begin FNavigationToolObjectItem
	virtual void SetObject_Impl(UObject* InObject) override;
	//~ End FNavigationToolObjectItem

	void OnTrackObjectChanged();

	TWeakObjectPtr<UMovieSceneSequence> WeakSequence;
	TWeakObjectPtr<UMovieSceneSection> WeakSection;
	int32 SubSectionIndex = 0;

	FSlateIcon Icon;
};

}

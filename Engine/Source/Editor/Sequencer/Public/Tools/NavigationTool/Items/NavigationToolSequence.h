// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NavigationToolItem.h"
#include "Tools/NavigationTool/Extensions/IInTimeExtension.h"
#include "Tools/NavigationTool/Extensions/IMarkerVisibilityExtension.h"
#include "Tools/NavigationTool/Extensions/IOutTimeExtension.h"
#include "Tools/NavigationTool/Extensions/IPlayheadExtension.h"
#include "Tools/NavigationTool/Extensions/IRenameableExtension.h"
#include "Tools/NavigationTool/Extensions/IRevisionControlExtension.h"
#include "Tools/NavigationTool/Extensions/ISequenceLockableExtension.h"
#include "Tools/NavigationTool/Extensions/ISequenceInactivableExtension.h"

class UMovieScene;
class UMovieSceneSequence;
class UMovieSceneSubSection;
struct FMovieSceneBinding;

namespace UE::Sequencer
{
class FSectionModel;
}

namespace UE::Sequencer::NavigationTool
{

/**
 * Item in Navigation Tool representing a Sequence.
 */
class FNavigationToolSequence
	: public FNavigationToolItem
	, public IRenameableExtension
	, public ISequenceInactivableExtension
	, public ISequenceLockableExtension
	, public IMarkerVisibilityExtension
	, public IRevisionControlExtension
	, public IPlayheadExtension
	, public IInTimeExtension
	, public IOutTimeExtension
{
public:
	UE_NAVIGATIONTOOL_INHERITS_WITH_SUPER(FNavigationToolSequence
		, FNavigationToolItem
		, IRenameableExtension
		, ISequenceInactivableExtension
		, ISequenceLockableExtension
		, IMarkerVisibilityExtension
		, IRevisionControlExtension
		, IPlayheadExtension
		, IInTimeExtension
		, IOutTimeExtension);

	SEQUENCER_API FNavigationToolSequence(INavigationTool& InTool
		, const FNavigationToolItemPtr& InParentItem
		, UMovieSceneSequence* const InSequence
		, UMovieSceneSubSection* const InSubSection
		, const int32 InSubSectionIndex);

	//~ Begin INavigationToolItem

	SEQUENCER_API virtual bool IsItemValid() const override;
	SEQUENCER_API virtual UObject* GetItemObject() const override;
	SEQUENCER_API virtual bool IsAllowedInTool() const override;

	SEQUENCER_API virtual void FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive) override;
	SEQUENCER_API virtual void GetItemProxies(TArray<TSharedPtr<FNavigationToolItemProxy>>& OutItemProxies) override;

	SEQUENCER_API virtual bool AddChild(const FNavigationToolAddItemParams& InAddItemParams) override;
	SEQUENCER_API virtual bool RemoveChild(const FNavigationToolRemoveItemParams& InRemoveItemParams) override;

	SEQUENCER_API virtual ENavigationToolItemViewMode GetSupportedViewModes(const INavigationToolView& InToolView) const override;
	virtual bool CanBeTopLevel() const override { return true; }

	virtual FText GetDisplayName() const override;
	SEQUENCER_API virtual FText GetClassName() const override;
	virtual FSlateIcon GetIcon() const override;
	SEQUENCER_API virtual FText GetIconTooltipText() const override;

	SEQUENCER_API virtual bool IsSelected(const FNavigationToolScopedSelection& InSelection) const override;
	SEQUENCER_API virtual void Select(FNavigationToolScopedSelection& InSelection) const override;

	SEQUENCER_API virtual void OnSelect() override;
	SEQUENCER_API virtual void OnDoubleClick() override;

	SEQUENCER_API virtual void OnObjectsReplaced(const TMap<UObject*, UObject*>& InReplacementMap, bool bInRecursive) override;

	//~ End INavigationToolItem

	//~ Begin IRenameableExtension
	SEQUENCER_API virtual bool CanRename() const override;
	SEQUENCER_API virtual bool Rename(const FString& InName) override;
	//~ End IRenameableExtension

	//~ Begin ISequenceDeactivatableExtension
	SEQUENCER_API virtual EItemSequenceInactiveState GetInactiveState() const override;
	SEQUENCER_API virtual void SetIsInactive(const bool bInIsInactive) override;
	//~ End ISequenceDeactivatableExtension

	//~ Begin IMarkerVisibilityExtension
	SEQUENCER_API virtual EItemMarkerVisibility GetMarkerVisibility() const override;
	SEQUENCER_API virtual void SetMarkerVisibility(const bool bInVisible) override;
	//~ End IMarkerVisibilityExtension

	//~ Begin ISequenceLockableExtension
	SEQUENCER_API virtual EItemSequenceLockState GetLockState() const override;
	SEQUENCER_API virtual void SetIsLocked(const bool bInIsLocked) override;
	//~ End ISequenceLockableExtension

	//~ Begin IColorExtension
	SEQUENCER_API virtual TOptional<FColor> GetColor() const override;
	SEQUENCER_API virtual void SetColor(const TOptional<FColor>& InColor) override;
	//~ End IColorExtension

	//~ Begin IRevisionControlExtension
	SEQUENCER_API virtual EItemRevisionControlState GetRevisionControlState() const override;
	SEQUENCER_API virtual const FSlateBrush* GetRevisionControlStatusIcon() const override;
	SEQUENCER_API virtual FText GetRevisionControlStatusText() const override;
	//~ End IRevisionControlExtension

	//~ Begin IPlayheadExtension
	SEQUENCER_API virtual EItemContainsPlayhead ContainsPlayhead() const override;
	//~ End IPlayheadExtension

	//~ Begin IInTimeExtension
	SEQUENCER_API virtual FFrameNumber GetInTime() const override;
	SEQUENCER_API virtual void SetInTime(const FFrameNumber& InTime) override;
	//~ End IInTimeExtension

	//~ Begin IOutTimeExtension
	SEQUENCER_API virtual FFrameNumber GetOutTime() const override;
	SEQUENCER_API virtual void SetOutTime(const FFrameNumber& InTime) override;
	//~ End IOutTimeExtension

	SEQUENCER_API UMovieSceneSequence* GetSequence() const;

	SEQUENCER_API UMovieSceneSubSection* GetSubSection() const;
	SEQUENCER_API int32 GetSubSectionIndex() const;

	SEQUENCER_API UMovieScene* GetSequenceMovieScene() const;

	SEQUENCER_API TArray<FMovieSceneBinding> GetSortedBindings() const;

	TViewModelPtr<FSectionModel> GetViewModel() const;

protected:
	//~Begin FNavigationToolItem
	SEQUENCER_API virtual FNavigationToolItemId CalculateItemId() const override;
	//~End FNavigationToolItem

	TWeakObjectPtr<UMovieSceneSubSection> WeakSubSection;
	int32 SubSectionIndex = 0;
	TWeakObjectPtr<UMovieSceneSequence> WeakSequence;
};

}

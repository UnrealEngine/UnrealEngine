// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NavigationToolItem.h"
#include "NavigationToolObject.h"
#include "Tools/NavigationTool/Extensions/IMarkerVisibilityExtension.h"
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
	class FSequenceModel;
}

namespace UE::Sequencer::NavigationTool
{

/**
 * Item in Navigation Tool representing a Sequence.
 */
class FNavigationToolSequence
	: public FNavigationToolObject
	, public IRenameableExtension
	, public ISequenceInactivableExtension
	, public ISequenceLockableExtension
	, public IMarkerVisibilityExtension
	, public IRevisionControlExtension
{
public:
	UE_NAVIGATIONTOOL_INHERITS_WITH_SUPER(FNavigationToolSequence
		, FNavigationToolObject
		, IRenameableExtension
		, ISequenceInactivableExtension
		, ISequenceLockableExtension
		, IMarkerVisibilityExtension
		, IRevisionControlExtension);

	SEQUENCER_API FNavigationToolSequence(INavigationTool& InTool
		, const FNavigationToolItemPtr& InParentItem
		, UMovieSceneSequence* const InSequence
		, UMovieSceneSubSection* const InSubSection
		, const int32 InSubSectionIndex);

	//~ Begin INavigationToolItem
	SEQUENCER_API virtual void Select(FNavigationToolScopedSelection& InSelection) const override;
	SEQUENCER_API virtual bool IsSelected(const FNavigationToolScopedSelection& InSelection) const override;
	SEQUENCER_API virtual void FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive) override;
	SEQUENCER_API virtual void GetItemProxies(TArray<TSharedPtr<FNavigationToolItemProxy>>& OutItemProxies) override;
	SEQUENCER_API virtual bool AddChild(const FNavigationToolAddItemParams& InAddItemParams) override;
	SEQUENCER_API virtual bool RemoveChild(const FNavigationToolRemoveItemParams& InRemoveItemParams) override;
	SEQUENCER_API virtual ENavigationToolItemViewMode GetSupportedViewModes(const INavigationToolView& InToolView) const override;
	virtual bool CanBeTopLevel() const override { return true; }
	SEQUENCER_API virtual bool IsAllowedInTool() const override;
	virtual FText GetDisplayName() const override;
	SEQUENCER_API virtual FText GetClassName() const override;
	virtual FSlateIcon GetIcon() const override;
	SEQUENCER_API virtual FText GetIconTooltipText() const override;
	SEQUENCER_API virtual void OnSelect() override;
	SEQUENCER_API virtual void OnDoubleClick() override;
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
	SEQUENCER_API virtual void SetIsRevisionControlled(const bool bInIsRevisionControlled) override;
	SEQUENCER_API virtual const FSlateBrush* GetRevisionControlStatusIcon() const override;
	SEQUENCER_API virtual FText GetRevisionControlStatusText() const override;
	//~ End IRevisionControlExtension

	SEQUENCER_API UMovieSceneSequence* GetSequence() const;

	SEQUENCER_API UMovieSceneSubSection* GetSubSection() const;
	SEQUENCER_API int32 GetSubSectionIndex() const;

	SEQUENCER_API UMovieScene* GetSequenceMovieScene() const;

	SEQUENCER_API TArray<FMovieSceneBinding> GetSortedBindings() const;

protected:
	//~Begin FNavigationToolItem
	SEQUENCER_API virtual FNavigationToolItemId CalculateItemId() const override;
	//~End FNavigationToolItem

	TWeakObjectPtr<UMovieSceneSubSection> WeakSubSection;
	int32 SubSectionIndex = 0;
};

}

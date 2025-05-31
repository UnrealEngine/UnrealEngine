// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Extensions/IPlayheadExtension.h"
#include "Extensions/IRenameableExtension.h"
#include "Extensions/ISequenceLockableExtension.h"
#include "MovieSceneBinding.h"
#include "MVVM/ViewModels/ObjectBindingModel.h"
#include "NavigationToolItem.h"
#include "SequencerCoreFwd.h"
#include "Styling/SlateColor.h"
#include "Textures/SlateIcon.h"

#define UE_API SEQUENCENAVIGATOR_API

namespace UE::Sequencer
{
class FObjectBindingModel;
}

namespace UE::SequenceNavigator
{

class FNavigationToolSequence;

/**
 * Navigation Tool Item representing a Sequence binding
 */
class FNavigationToolBinding
	: public FNavigationToolItem
	, public IRenameableExtension
	//, public ISequenceLockableExtension
	, public IPlayheadExtension
{
public:
	UE_NAVIGATIONTOOL_INHERITS_WITH_SUPER(FNavigationToolBinding
		, FNavigationToolItem
		, IRenameableExtension
		/*, ISequenceLockableExtension*/
		, IPlayheadExtension);

	UE_API FNavigationToolBinding(INavigationTool& InTool
		, const FNavigationToolItemPtr& InParentItem
		, const TSharedPtr<FNavigationToolSequence>& InParentSequenceItem
		, const FMovieSceneBinding& InBinding);

	//~ Begin INavigationToolItem

	UE_API virtual bool IsItemValid() const override;
	UE_API virtual UObject* GetItemObject() const override;
	UE_API virtual bool IsAllowedInTool() const override;

	UE_API virtual void FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive) override;

	virtual bool CanBeTopLevel() const override { return false; }
	virtual bool ShouldSort() const override { return false; }

	UE_API virtual FText GetDisplayName() const override;
	UE_API virtual FText GetClassName() const override;
	UE_API virtual FSlateColor GetItemLabelColor() const override;
	UE_API virtual FSlateIcon GetIcon() const override;
	UE_API virtual FText GetIconTooltipText() const override;
	UE_API virtual FSlateColor GetIconColor() const override;

	UE_API virtual bool IsSelected(const FNavigationToolScopedSelection& InSelection) const override;
	UE_API virtual void Select(FNavigationToolScopedSelection& InSelection) const override;
	UE_API virtual void OnSelect() override;
	UE_API virtual void OnDoubleClick() override;

	UE_API virtual bool CanDelete() const override;
	UE_API virtual bool Delete() override;

	UE_API virtual FNavigationToolItemId CalculateItemId() const override;

	//~ End INavigationToolItem

	//~ Begin IRenameableExtension
	UE_API virtual bool CanRename() const override;
	UE_API virtual bool Rename(const FString& InName) override;
	//~ End IRenameableExtension

	//~ Begin ISequenceLockableExtension
	//virtual EItemSequenceLockState GetLockState() const override;
	//virtual void SetIsLocked(const bool bInIsLocked) override;
	//~ End ISequenceLockableExtension

	//~ Begin IPlayheadExtension
	UE_API virtual EItemContainsPlayhead ContainsPlayhead() const override;
	//~ End IPlayheadExtension

	UE_API const FMovieSceneBinding& GetBinding() const;

	/** @return The Sequence this binding belongs to */
	UE_API UMovieSceneSequence* GetSequence() const;

	/** @return The Movie Scene this binding belongs to */
	UMovieScene* GetMovieScene() const;

	/** @return The cached object that is bound in sequencer. */
	UE_API UObject* GetCachedBoundObject() const;

	/** Caches the object if it's not already been cached and returns the result. */
	UE_API UObject* CacheBoundObject();

	UE_API UE::Sequencer::TViewModelPtr<UE::Sequencer::FObjectBindingModel> GetViewModel() const;

protected:
	TWeakPtr<FNavigationToolSequence> WeakParentSequenceItem;

	FMovieSceneBinding Binding;

	TWeakObjectPtr<const UClass> WeakBoundObjectClass;
	TWeakObjectPtr<> WeakBoundObject;

	FSlateIcon Icon;
	FSlateColor IconColor;
};

} // namespace UE::SequenceNavigator

#undef UE_API

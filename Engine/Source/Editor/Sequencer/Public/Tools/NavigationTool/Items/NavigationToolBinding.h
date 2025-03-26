// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MovieSceneBinding.h"
#include "Textures/SlateIcon.h"
#include "Tools/NavigationTool/Extensions/IRenameableExtension.h"
#include "Tools/NavigationTool/Extensions/ISequenceLockableExtension.h"
#include "Tools/NavigationTool/Items/NavigationToolObject.h"

namespace UE::Sequencer::NavigationTool
{

class FNavigationToolSequence;

/**
 * Navigation Tool Item representing a Sequence binding
 */
class SEQUENCER_API FNavigationToolBinding
	: public FNavigationToolItem
	, public IRenameableExtension
	//, public ISequenceLockableExtension
{
public:
	UE_NAVIGATIONTOOL_INHERITS_WITH_SUPER(FNavigationToolBinding
		, FNavigationToolItem
		, IRenameableExtension
		/*, ISequenceLockableExtension*/);

	FNavigationToolBinding(INavigationTool& InTool
		, const FNavigationToolItemPtr& InParentItem
		, const TSharedPtr<FNavigationToolSequence>& InParentSequenceItem
		, const FMovieSceneBinding& InBinding);

	//~ Begin INavigationToolItem

	virtual bool IsItemValid() const override;

	virtual void FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive) override;

	virtual bool CanBeTopLevel() const override { return false; }
	virtual bool ShouldSort() const override { return false; }

	virtual FText GetDisplayName() const override;
	virtual FText GetClassName() const override;
	virtual FSlateIcon GetIcon() const override;
	virtual FText GetIconTooltipText() const override;
	virtual FLinearColor GetItemBrushColor() const override;

	virtual bool IsSelected(const FNavigationToolScopedSelection& InSelection) const override;
	virtual void Select(FNavigationToolScopedSelection& InSelection) const override;
	virtual void OnSelect() override;
	virtual void OnDoubleClick() override;

	virtual bool CanDelete() const override;
	virtual bool Delete() override;

	virtual FNavigationToolItemId CalculateItemId() const override;

	//~ End INavigationToolItem

	//~ Begin IRenameableExtension
	virtual bool CanRename() const override;
	virtual bool Rename(const FString& InName) override;
	//~ End IRenameableExtension

	//~ Begin ISequenceLockableExtension
	//virtual EItemSequenceLockState GetLockState() const override;
	//virtual void SetIsLocked(const bool bInIsLocked) override;
	//~ End ISequenceLockableExtension

	const UClass* GetBoundObjectClass() const;

	const FMovieSceneBinding& GetBinding() const;

	/** @return The cached object that is bound in sequencer. */
	UObject* GetCachedBoundObject() const;

	/** Caches the object if it's not already been cached and returns the result. */
	UObject* CacheBoundObject();

protected:
	TWeakPtr<FNavigationToolSequence> WeakParentSequenceItem;

	FMovieSceneBinding Binding;

	TWeakObjectPtr<> WeakBoundObject;

	FSlateIcon Icon;
};

}

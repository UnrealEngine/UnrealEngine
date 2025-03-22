// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MovieSceneBinding.h"
#include "Textures/SlateIcon.h"
#include "Tools/NavigationTool/Extensions/IRenameableExtension.h"
#include "Tools/NavigationTool/Extensions/ISequenceLockableExtension.h"
#include "Tools/NavigationTool/Items/NavigationToolObject.h"

namespace UE::Sequencer::NavigationTool
{

/**
 * Navigation Tool Item representing a Sequence binding
 */
class SEQUENCER_API FNavigationToolBinding
	: public FNavigationToolObject
	, public IRenameableExtension
	//, public ISequenceLockableExtension
{
public:
	UE_NAVIGATIONTOOL_INHERITS_WITH_SUPER(FNavigationToolBinding
		, FNavigationToolObject
		, IRenameableExtension
		/*, ISequenceLockableExtension*/);

	FNavigationToolBinding(INavigationTool& InTool
		, const FNavigationToolItemPtr& InParentItem
		, const FMovieSceneBinding& InBinding
		, UObject* const InObject
		, const FNavigationToolItemPtr& InReferencingItem);

	//~ Begin INavigationToolItem

	virtual void FindChildren(TArray<FNavigationToolItemPtr>& OutChildren, const bool bInRecursive) override;

	virtual bool CanBeTopLevel() const override { return false; }
	virtual bool ShouldSort() const override { return false; }

	virtual FText GetDisplayName() const override;
	virtual const FSlateBrush* GetDefaultIconBrush() const override;
	virtual FSlateIcon GetIcon() const override;
	virtual FText GetIconTooltipText() const override;

	virtual bool IsSelected(const FNavigationToolScopedSelection& InSelection) const override;
	virtual void Select(FNavigationToolScopedSelection& InSelection) const override;

	virtual bool CanDelete() const override;
	virtual bool Delete() override;

	//~ End INavigationToolItem

	//~ Begin IRenameableExtension
	virtual bool CanRename() const override;
	virtual bool Rename(const FString& InName) override;
	//~ End IRenameableExtension

	//~ Begin ISequenceLockableExtension
	//virtual EItemSequenceLockState GetLockState() const override;
	//virtual void SetIsLocked(const bool bInIsLocked) override;
	//~ End ISequenceLockableExtension

	const FMovieSceneBinding& GetBinding() const;

	UObject* FindBoundObject() const;

protected:
	FSlateIcon Icon;

	FMovieSceneBinding Binding;
};

}

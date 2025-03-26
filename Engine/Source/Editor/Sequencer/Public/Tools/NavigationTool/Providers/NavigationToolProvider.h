// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/NavigationTool/Providers/INavigationToolProvider.h"

struct FNavigationToolViewSaveState;

namespace UE::Sequencer::NavigationTool
{

class INavigationTool;

/** Base Navigation Tool Provider to extend from */
class FNavigationToolProvider : public INavigationToolProvider
{
public:
	//~ Begin INavigationToolProvider

	SEQUENCER_API virtual void OnExtendColumnViews(TSet<FNavigationToolColumnView>& OutColumnViews) override;
	SEQUENCER_API virtual void OnExtendBuiltInFilters(TArray<FNavigationToolBuiltInFilterParams>& OutFilterParams) override;

	SEQUENCER_API virtual bool ShouldLockTool() const override { return false; }
	SEQUENCER_API virtual bool ShouldHideItem(const FNavigationToolItemPtr& InItem) const override { return false; }

	SEQUENCER_API virtual void UpdateItemIdContexts(const INavigationTool& InTool) final override;

	SEQUENCER_API virtual TOptional<EItemDropZone> OnToolItemCanAcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone, const FNavigationToolItemPtr& InTargetItem) const override;
	SEQUENCER_API virtual FReply OnToolItemAcceptDrop(const FDragDropEvent& InDragDropEvent, EItemDropZone InDropZone, const FNavigationToolItemPtr& InTargetItem) override;

	//~ End INavigationToolProvider

	/** @return Editor only saved data for a specific view */
	FNavigationToolViewSaveState* GetViewSaveState(const INavigationTool& InTool, const int32 InToolViewId) const;

	/** Ensure saved editor only data contains an entry for a specific view, creating it if necessary */
	void EnsureToolViewCount(const INavigationTool& InTool, const int32 InToolViewId);

	const TArray<FName>& GetExtendedColumnViewNames() const;
	const TArray<FName>& GetExtendedBuiltInFilterNames() const;

protected:
	TArray<FName> ExtendedColumnViewNames;
	TArray<FName> ExtendedBuiltInFilterNames;
};

}

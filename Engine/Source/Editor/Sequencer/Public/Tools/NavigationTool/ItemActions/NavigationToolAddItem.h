// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NavigationToolItemAction.h"
#include "Tools/NavigationTool/Items/NavigationToolItemParameters.h"

namespace UE::Sequencer::NavigationTool
{

class FNavigationTool;

/**
 * Item action responsible for adding an item to the Tree under a given optional Parent.
 * If Parent is null, it is added as a Top Level Item.
 */
class SEQUENCER_API FNavigationToolAddItem : public INavigationToolAction
{
public:
	UE_NAVIGATIONTOOL_INHERITS(FNavigationToolAddItem, INavigationToolAction);

	FNavigationToolAddItem(const FNavigationToolAddItemParams& InAddItemParams);

	//~ Begin INavigationToolAction
	virtual bool ShouldTransact() const override;
	virtual void Execute(FNavigationTool& InTool) override;
	virtual void OnObjectsReplaced(const TMap<UObject*, UObject*>& InReplacementMap, bool bRecursive) override;
	//~ End INavigationToolAction

protected:
	FNavigationToolAddItemParams AddParams;
};

}

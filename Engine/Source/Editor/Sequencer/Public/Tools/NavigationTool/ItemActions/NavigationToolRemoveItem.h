// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NavigationToolItemAction.h"
#include "Tools/NavigationTool/Items/NavigationToolItemParameters.h"

namespace UE::Sequencer::NavigationTool
{

class FNavigationTool;

/**
 * Item Action responsible of removing/unregistering Items from the Tree
 */
class SEQUENCER_API FNavigationToolRemoveItem : public INavigationToolAction
{
public:
	UE_NAVIGATIONTOOL_INHERITS(FNavigationToolRemoveItem, INavigationToolAction);

	FNavigationToolRemoveItem(const FNavigationToolRemoveItemParams& InRemoveItemParams);

	//~ Begin INavigationToolAction
	virtual void Execute(FNavigationTool& InTool) override;
	virtual void OnObjectsReplaced(const TMap<UObject*, UObject*>& InReplacementMap, bool bInRecursive) override;
	//~ End INavigationToolAction

protected:
	FNavigationToolRemoveItemParams RemoveParams;
};

}

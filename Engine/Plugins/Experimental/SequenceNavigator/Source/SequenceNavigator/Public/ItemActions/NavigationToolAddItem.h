// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Items/NavigationToolItemParameters.h"
#include "NavigationToolItemAction.h"

#define UE_API SEQUENCENAVIGATOR_API

namespace UE::SequenceNavigator
{

class FNavigationTool;

/**
 * Item action responsible for adding an item to the tree under a given optional parent.
 * If Parent is null, it is added as a Top Level Item.
 */
class FNavigationToolAddItem : public INavigationToolAction
{
public:
	UE_NAVIGATIONTOOL_INHERITS(FNavigationToolAddItem, INavigationToolAction);

	UE_API FNavigationToolAddItem(const FNavigationToolAddItemParams& InAddItemParams);

	//~ Begin INavigationToolAction
	UE_API virtual bool ShouldTransact() const override;
	UE_API virtual void Execute(FNavigationTool& InTool) override;
	UE_API virtual void OnObjectsReplaced(const TMap<UObject*, UObject*>& InReplacementMap, bool bRecursive) override;
	//~ End INavigationToolAction

protected:
	FNavigationToolAddItemParams AddParams;
};

} // namespace UE::SequenceNavigator

#undef UE_API

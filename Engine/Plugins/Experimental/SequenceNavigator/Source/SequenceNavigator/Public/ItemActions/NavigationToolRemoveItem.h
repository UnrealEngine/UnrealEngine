// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NavigationToolItemAction.h"
#include "Items/NavigationToolItemParameters.h"

#define UE_API SEQUENCENAVIGATOR_API

namespace UE::SequenceNavigator
{

class FNavigationTool;

/**
 * Item Action responsible for removing/unregistering items from the tree
 */
class FNavigationToolRemoveItem : public INavigationToolAction
{
public:
	UE_NAVIGATIONTOOL_INHERITS(FNavigationToolRemoveItem, INavigationToolAction);

	UE_API FNavigationToolRemoveItem(const FNavigationToolRemoveItemParams& InRemoveItemParams);

	//~ Begin INavigationToolAction
	UE_API virtual void Execute(FNavigationTool& InTool) override;
	UE_API virtual void OnObjectsReplaced(const TMap<UObject*, UObject*>& InReplacementMap, bool bInRecursive) override;
	//~ End INavigationToolAction

protected:
	FNavigationToolRemoveItemParams RemoveParams;
};

} // namespace UE::SequenceNavigator

#undef UE_API

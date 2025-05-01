// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "NavigationToolItemType.h"

namespace UE::Sequencer::NavigationTool
{

class SEQUENCENAVIGATOR_API IRenameableExtension : public INavigationToolItemTypeCastable
{
public:
	UE_NAVIGATIONTOOL_INHERITS(IRenameableExtension, INavigationToolItemTypeCastable)

	/** @return True if this item can be renamed */
	virtual bool CanRename() const = 0;

	/** The implementation to rename the item */
	virtual bool Rename(const FString& InName) = 0;
};

}

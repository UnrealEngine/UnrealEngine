// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/NavigationTool/NavigationToolItemType.h"

namespace UE::Sequencer::NavigationTool
{

enum class EItemContainsPlayhead
{
	None                      = 0,
	ContainsPlayhead          = 1 << 0,
	PartiallyContainsPlayhead = 1 << 1,
};
ENUM_CLASS_FLAGS(EItemContainsPlayhead)

class SEQUENCER_API IPlayheadExtension : public INavigationToolItemTypeCastable
{
public:
	UE_NAVIGATIONTOOL_INHERITS(IPlayheadExtension, INavigationToolItemTypeCastable)

	virtual EItemContainsPlayhead ContainsPlayhead() const = 0;
};

}

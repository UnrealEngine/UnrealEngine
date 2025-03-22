// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/NavigationTool/NavigationToolItemType.h"

namespace UE::Sequencer::NavigationTool
{

enum class EItemMarkerVisibility
{
	None             = 0,
	Visible          = 1 << 0,
	PartiallyVisible = 1 << 1,
};
ENUM_CLASS_FLAGS(EItemMarkerVisibility)

class SEQUENCER_API IMarkerVisibilityExtension : public INavigationToolItemTypeCastable
{
public:
	UE_NAVIGATIONTOOL_INHERITS(IMarkerVisibilityExtension, INavigationToolItemTypeCastable)

	virtual EItemMarkerVisibility GetMarkerVisibility() const = 0;

	virtual void SetMarkerVisibility(const bool bInVisible) = 0;
};

}

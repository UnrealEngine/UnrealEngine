// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/FrameNumber.h"
#include "Misc/Optional.h"
#include "Tools/NavigationTool/NavigationToolItemType.h"

namespace UE::Sequencer::NavigationTool
{

class SEQUENCER_API IOutTimeExtension : public INavigationToolItemTypeCastable
{
public:
	UE_NAVIGATIONTOOL_INHERITS(IOutTimeExtension, INavigationToolItemTypeCastable)

	virtual FFrameNumber GetOutTime() const = 0;

	virtual void SetOutTime(const FFrameNumber& InTime) = 0;
};

}

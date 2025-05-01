// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/FrameNumber.h"
#include "NavigationToolItemType.h"

namespace UE::Sequencer::NavigationTool
{

class SEQUENCENAVIGATOR_API IOutTimeExtension : public INavigationToolItemTypeCastable
{
public:
	UE_NAVIGATIONTOOL_INHERITS(IOutTimeExtension, INavigationToolItemTypeCastable)

	virtual FFrameNumber GetOutTime() const = 0;

	virtual void SetOutTime(const FFrameNumber& InTime) = 0;
};

}

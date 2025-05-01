// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/FrameNumber.h"
#include "NavigationToolItemType.h"

namespace UE::Sequencer::NavigationTool
{

class SEQUENCENAVIGATOR_API IInTimeExtension : public INavigationToolItemTypeCastable
{
public:
	UE_NAVIGATIONTOOL_INHERITS(IInTimeExtension, INavigationToolItemTypeCastable)

	virtual FFrameNumber GetInTime() const = 0;

	virtual void SetInTime(const FFrameNumber& InTime) = 0;
};

}

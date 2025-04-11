// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/FrameNumber.h"
#include "Misc/Optional.h"
#include "Tools/NavigationTool/NavigationToolItemType.h"

namespace UE::Sequencer::NavigationTool
{

class SEQUENCER_API IInTimeExtension : public INavigationToolItemTypeCastable
{
public:
	UE_NAVIGATIONTOOL_INHERITS(IInTimeExtension, INavigationToolItemTypeCastable)

	virtual FFrameNumber GetInTime() const = 0;

	virtual void SetInTime(const FFrameNumber& InTime) = 0;
};

}

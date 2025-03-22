// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/NavigationTool/NavigationToolItemType.h"

namespace UE::Sequencer::NavigationTool
{

enum class EItemSequenceInactiveState
{
	None              = 0,
	Inactive          = 1 << 0,
	PartiallyInactive = 1 << 1,
};
ENUM_CLASS_FLAGS(EItemSequenceInactiveState)

class SEQUENCER_API ISequenceInactivableExtension : public INavigationToolItemTypeCastable
{
public:
	UE_NAVIGATIONTOOL_INHERITS(ISequenceInactivableExtension, INavigationToolItemTypeCastable)

	virtual EItemSequenceInactiveState GetInactiveState() const = 0;

	virtual void SetIsInactive(const bool bInIsMuted) = 0;
};

}

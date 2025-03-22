// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/NavigationTool/NavigationToolItemType.h"

namespace UE::Sequencer::NavigationTool
{

enum class EItemSequenceLockState
{
	None            = 0,
	Locked          = 1 << 0,
	PartiallyLocked = 1 << 1,
};
ENUM_CLASS_FLAGS(EItemSequenceLockState)

class SEQUENCER_API ISequenceLockableExtension : public INavigationToolItemTypeCastable
{
public:
	UE_NAVIGATIONTOOL_INHERITS(ISequenceLockableExtension, INavigationToolItemTypeCastable)

	virtual EItemSequenceLockState GetLockState() const = 0;

	virtual void SetIsLocked(const bool bInIsLocked) = 0;
};

}

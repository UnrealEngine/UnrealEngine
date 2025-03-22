// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/NavigationTool/NavigationToolItemType.h"

namespace UE::Sequencer::NavigationTool
{

enum class EItemSequenceMuteState
{
	None           = 0,
	Muted          = 1 << 0,
	PartiallyMuted = 1 << 1,
};
ENUM_CLASS_FLAGS(EItemSequenceMuteState)

class SEQUENCER_API ISequenceMutableExtension : public INavigationToolItemTypeCastable
{
public:
	UE_NAVIGATIONTOOL_INHERITS(ISequenceMutableExtension, INavigationToolItemTypeCastable)

	virtual EItemSequenceMuteState GetMuteState() const = 0;

	virtual void SetIsMuted(const bool bInIsMuted) = 0;
};

}

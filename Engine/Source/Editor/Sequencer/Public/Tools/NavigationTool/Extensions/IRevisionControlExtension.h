// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/NavigationTool/NavigationToolItemType.h"

struct FSlateBrush;

namespace UE::Sequencer::NavigationTool
{

enum class EItemRevisionControlState
{
	None                = 0,
	CheckedOut          = 1 << 0,
	PartiallyCheckedOut = 1 << 1,
};
ENUM_CLASS_FLAGS(EItemRevisionControlState)

class SEQUENCER_API IRevisionControlExtension : public INavigationToolItemTypeCastable
{
public:
	UE_NAVIGATIONTOOL_INHERITS(IRevisionControlExtension, INavigationToolItemTypeCastable)

	virtual EItemRevisionControlState GetRevisionControlState() const = 0;

	virtual void SetIsRevisionControlled(const bool bInRevisionControlled) = 0;

	virtual const FSlateBrush* GetRevisionControlStatusIcon() const = 0;

	virtual FText GetRevisionControlStatusText() const = 0;
};

}

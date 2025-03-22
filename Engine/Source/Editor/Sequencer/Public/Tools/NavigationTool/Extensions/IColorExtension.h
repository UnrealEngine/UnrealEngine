// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/Optional.h"
#include "Tools/NavigationTool/NavigationToolItemType.h"

namespace UE::Sequencer::NavigationTool
{

class SEQUENCER_API IColorExtension : public INavigationToolItemTypeCastable
{
public:
	UE_NAVIGATIONTOOL_INHERITS(IColorExtension, INavigationToolItemTypeCastable)

	virtual TOptional<FColor> GetColor() const = 0;

	virtual void SetColor(const TOptional<FColor>& InColor) = 0;
};

}

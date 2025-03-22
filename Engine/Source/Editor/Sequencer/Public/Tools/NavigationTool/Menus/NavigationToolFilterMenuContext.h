// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Filters/Menus/SequencerFilterBarContext.h"
#include "Templates/SharedPointer.h"
#include "Tools/NavigationTool/Filters/Filters/NavigationToolFilterBase.h"
#include "NavigationToolFilterMenuContext.generated.h"

UCLASS()
class UNavigationToolFilterMenuContext : public UObject
{
	GENERATED_BODY()

public:
	void Init(const TWeakPtr<UE::Sequencer::NavigationTool::FNavigationToolFilter>& InFilter)
	{
		WeakFilter = InFilter;
	}

	TSharedPtr<UE::Sequencer::NavigationTool::FNavigationToolFilter> GetFilter() const
	{
		return WeakFilter.Pin();
	}

	FOnPopulateFilterBarMenu OnPopulateMenu;

protected:
	TWeakPtr<UE::Sequencer::NavigationTool::FNavigationToolFilter> WeakFilter;
};

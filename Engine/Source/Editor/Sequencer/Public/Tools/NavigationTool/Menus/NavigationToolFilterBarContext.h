// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Filters/Menus/SequencerFilterBarContext.h"
#include "Templates/SharedPointer.h"
#include "Tools/NavigationTool/Filters/INavigationToolFilterBar.h"
#include "NavigationToolFilterBarContext.generated.h"

class UToolMenu;

UCLASS()
class UNavigationToolFilterBarContext : public UObject
{
	GENERATED_BODY()

public:
	void Init(const TWeakPtr<UE::Sequencer::NavigationTool::INavigationToolFilterBar>& InFilterBarWeak)
	{
		WeakFilterBar = InFilterBarWeak;
	}

	TSharedPtr<UE::Sequencer::NavigationTool::INavigationToolFilterBar> GetFilterBar() const
	{
		return WeakFilterBar.IsValid() ? WeakFilterBar.Pin() : nullptr;
	}

	FOnPopulateFilterBarMenu OnPopulateMenu;

protected:
	TWeakPtr<UE::Sequencer::NavigationTool::INavigationToolFilterBar> WeakFilterBar;
};

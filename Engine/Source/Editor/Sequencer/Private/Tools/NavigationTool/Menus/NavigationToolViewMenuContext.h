// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "UObject/Object.h"
#include "ToolMenu.h"
#include "Tools/NavigationTool/NavigationTool.h"
#include "Tools/NavigationTool/NavigationToolView.h"
#include "NavigationToolViewMenuContext.generated.h"

DECLARE_DELEGATE_OneParam(FOnPopulateNavigationToolViewToolbarMenu, UToolMenu*);

UCLASS(Transient)
class UNavigationToolViewMenuContext : public UObject
{
	GENERATED_BODY()

	friend UE::Sequencer::NavigationTool::FNavigationToolView;

public:
	void Init(const TWeakPtr<UE::Sequencer::NavigationTool::FNavigationToolView>& InToolView)
	{
		WeakToolView = InToolView;
	}

	TSharedPtr<UE::Sequencer::NavigationTool::FNavigationToolView> GetToolView() const
	{
		return WeakToolView.Pin();
	}

	TSharedPtr<UE::Sequencer::NavigationTool::FNavigationTool> GetTool() const
	{
		if (const TSharedPtr<UE::Sequencer::NavigationTool::FNavigationToolView> ToolView = GetToolView())
		{
			return StaticCastSharedPtr<UE::Sequencer::NavigationTool::FNavigationTool>(ToolView->GetOwnerTool());
		}
		return nullptr;
	}

	FOnPopulateNavigationToolViewToolbarMenu OnPopulateMenu;

private:
	TWeakPtr<UE::Sequencer::NavigationTool::FNavigationToolView> WeakToolView;
};

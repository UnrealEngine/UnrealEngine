// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ContainersFwd.h"
#include "Templates/SharedPointer.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"
#include "UObject/Object.h"
#include "NavigationToolItemMenuContext.generated.h"

namespace UE::Sequencer::NavigationTool
{
class INavigationTool;
}

UCLASS(MinimalAPI)
class UNavigationToolItemMenuContext : public UObject
{
	GENERATED_BODY()

	friend class FNavigationToolView;

public:
	void Init(const TWeakPtr<UE::Sequencer::NavigationTool::INavigationTool>& InTool, const TArray<UE::Sequencer::NavigationTool::FNavigationToolItemPtr>& InItemList)
	{
		WeakTool = InTool;
		WeakItemList.Append(InItemList);
	}

	TSharedPtr<UE::Sequencer::NavigationTool::INavigationTool> GetTool() const
	{
		return WeakTool.Pin();
	}

	TConstArrayView<UE::Sequencer::NavigationTool::FNavigationToolItemWeakPtr> GetItems() const
	{
		return WeakItemList;
	}

private:
	TWeakPtr<UE::Sequencer::NavigationTool::INavigationTool> WeakTool;

	TArray<UE::Sequencer::NavigationTool::FNavigationToolItemWeakPtr> WeakItemList;
};

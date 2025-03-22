// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Filters/Filters/NavigationToolFilterBase.h"
#include "Filters/ISequencerFilterBar.h"
#include "Tools/NavigationTool/Filters/INavigationToolFilterBar.h"

namespace UE::Sequencer::NavigationTool
{

using namespace UE::Sequencer;

FNavigationToolFilter::FNavigationToolFilter(INavigationToolFilterBar& InOutFilterInterface, TSharedPtr<FFilterCategory>&& InCategory)
	: FSequencerFilterBase<FNavigationToolItemPtr>(InOutFilterInterface, MoveTemp(InCategory))
{
}

INavigationToolFilterBar& FNavigationToolFilter::GetFilterInterface() const
{
	return static_cast<INavigationToolFilterBar&>(FilterInterface);
}

}

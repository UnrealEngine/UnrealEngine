// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/Columns/NavigationToolColumn.h"
#include "Tools/NavigationTool/Providers/NavigationToolProvider.h"

namespace UE::Sequencer::NavigationTool
{

TSharedPtr<FNavigationToolProvider> FNavigationToolColumn::GetProvider() const
{
	return WeakProvider.Pin();
}

void FNavigationToolColumn::SetProvider(const TWeakPtr<FNavigationToolProvider>& InWeakProvider)
{
	WeakProvider = InWeakProvider;
}

}
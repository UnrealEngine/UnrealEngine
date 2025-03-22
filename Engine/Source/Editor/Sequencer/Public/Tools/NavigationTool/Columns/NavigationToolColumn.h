// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Tools/NavigationTool/Columns/INavigationToolColumn.h"

namespace UE::Sequencer::NavigationTool
{

/** Base Navigation Tool Column to extend from */
class FNavigationToolColumn : public INavigationToolColumn
{
public:
	//~ Begin INavigationToolColumn
	SEQUENCER_API virtual TSharedPtr<FNavigationToolProvider> GetProvider() const final override;
	//~ End INavigationToolColumn

protected:
	friend class FNavigationToolView;

	void SetProvider(const TWeakPtr<FNavigationToolProvider>& InWeakProvider);

	TWeakPtr<FNavigationToolProvider> WeakProvider;
};

}

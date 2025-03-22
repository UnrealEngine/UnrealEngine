// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Templates/SharedPointer.h"
#include "Tools/NavigationTool/NavigationToolDefines.h"

class FName;

namespace UE::Sequencer::NavigationTool
{

class FNavigationToolItem;
class FNavigationToolItemProxy;
class INavigationTool;

/**
 * Item Proxy Factories are the classes that instance or get the existing Navigation Tool Item Proxies for a given Item
 * @see INavigationToolItemProxy
 */
class INavigationToolItemProxyFactory
{
public:
	virtual ~INavigationToolItemProxyFactory() = default;

	/** Gets the Type Name of the Item Proxy the Factory creates */
	virtual FName GetItemProxyTypeName() const = 0;

	/** Returns a newly created instance of the Relevant Item Proxy if successful */
	virtual TSharedPtr<FNavigationToolItemProxy> CreateItemProxy(INavigationTool& InTool, const FNavigationToolItemPtr& InParentItem) = 0;
};

}

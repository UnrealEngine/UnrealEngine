// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "DetailsDisplayManager.h"

namespace verse
{
	class component;
}

class FEntityDetailsDisplayManager : public FDetailsDisplayManager
{
public:

	/**
	 * Returns a @code bool @endcode indicating whether the component editor should be hidden. Entities always show it.
	 */
	virtual bool ShouldHideComponentEditor() override;

	/**
	 * Clears the components tracked by this display, broadcasting OnComponentListModified if any were tracked.
	 */
	void ClearDisplayedComponents();

	/**
	 * Adds the @code verse::component @endcode Component to this display.
	 *
	 * @param Component the Entity Component to add to this details display
	 */
	void AddComponentToDisplay(verse::component* Component);

	/**
	 * Broadcast when the list of entity components tracked by this manager changes in some way.
	 */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnComponentListModified, FEntityDetailsDisplayManager* ThisDisplayManager);
	FOnComponentListModified OnComponentListModified;

private:
	bool bHasDisplayedComponents = false;
};

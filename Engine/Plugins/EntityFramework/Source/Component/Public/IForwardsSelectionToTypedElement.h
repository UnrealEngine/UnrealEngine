// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Elements/Interfaces/TypedElementSelectionInterface.h"
#include "Elements/Framework/TypedElementHandle.h"
#include "Elements/Framework/TypedElementListFwd.h"
#include "UObject/Interface.h"

#include "IForwardsSelectionToTypedElement.generated.h"

UINTERFACE(MinimalAPI)
class UForwardsSelectionToTypedElement : public UInterface
{
	GENERATED_BODY()
};

/**
 * A helper interface to be used for (temporary) bridge actors that components might use
 *  (i.e. temporary actors to handle functionality that a component has not yet ipmlemented).
 * The interface allows for forwarding the bridge actor selection to the owning entity.
 */
class IForwardsSelectionToTypedElement
{
	GENERATED_BODY()

public:
	virtual FTypedElementHandle GetSelectionElement(
		FTypedElementListConstPtr InCurrentSelection,
		const ETypedElementSelectionMethod InSelectionMethod) const
	{ 
		return FTypedElementHandle(); 
	}
};
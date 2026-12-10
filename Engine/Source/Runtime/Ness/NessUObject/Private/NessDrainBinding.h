// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NessBindContainerHelper.h"
#include "Containers/Array.h"
#include "Templates/UniquePtr.h"

namespace Ness::UE
{

// Delete Queue for bindings that release while there are active read schemas
// todo: this queue is temporary until binding scopes are better defined for load/save and other workflows
class FBindingDrainQueue
{
public:
	// Destroys the binding now if no read schemas are mounted, otherwise on a later Drain()
	void	Push(TUniquePtr<FRefCountedCustomBinding>&& Binding);
	void	Push(TUniquePtr<FRefCountedItemRangeBinding>&& Binding);

	// Destroys everything parked if no read schemas are mounted
	void	Drain();

	uint32	Num() const { return Customs.Num() + Ranges.Num(); }

private:
	bool	FreeIfQuiescent();
	void	NotePark();

	TArray<TUniquePtr<FRefCountedCustomBinding>>		Customs;
	TArray<TUniquePtr<FRefCountedItemRangeBinding>>		Ranges;
};

// Destroys bindings dropped while read schemas were mounted, once none are, temporary API
void	DrainBindings();

bool	FreeDroppedBindings();

} // namespace Ness::UE

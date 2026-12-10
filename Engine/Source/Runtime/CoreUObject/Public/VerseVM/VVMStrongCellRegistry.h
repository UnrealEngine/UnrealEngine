// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Async/Mutex.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "VVMCell.h"
#include "VVMGlobalHeapRoot.h"

namespace Verse
{

// Keeps registered cells alive.
// The mutex protects the map and reference counts.
// Never hold it across a Verse allocation or handshake.
struct AUTORTFM_DISABLE FStrongCellRegistry : FGlobalHeapRoot
{
	COREUOBJECT_API ~FStrongCellRegistry();

	// Adds a VCell reference to the set and returns reference count for the VCell after adding
	COREUOBJECT_API uint32 Add(FAccessContext Context, VCell* Cell);

	// Removes a VCell reference from the set and returns reference count for the VCell after removing
	COREUOBJECT_API uint32 Remove(VCell* Cell);

private:
	void Visit(FMarkStackVisitor& Visitor) override;
	void Visit(FAbstractVisitor& Visitor) override;

	template <class VisitorType>
	void VisitImpl(VisitorType& Visitor);

	UE::FMutex Mutex;
	TMap<VCell*, uint32> Registry;
};

} // namespace Verse
#endif // WITH_VERSE_VM

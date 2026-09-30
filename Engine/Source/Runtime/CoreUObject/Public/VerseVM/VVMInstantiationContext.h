// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "UObject/ObjectMacros.h"

namespace Verse
{
struct FInstantiationContext
{
	UObject* Outer = nullptr;
	EObjectFlags Flags = RF_NoFlags;
	bool bCallInitInstanceFunctions{true};
	bool bModuleTopLevel{false};
};

struct FInstantiationScope
{
	COREUOBJECT_API static FInstantiationContext Context;
	FInstantiationContext OldContext;

	explicit FInstantiationScope(const FInstantiationContext& NewContext)
		: OldContext(Context)
	{
		Context = NewContext;
	}

	FInstantiationScope(const FInstantiationScope&) = delete;
	FInstantiationScope& operator=(const FInstantiationScope&) = delete;
	FInstantiationScope(FInstantiationScope&&) = delete;
	FInstantiationScope& operator=(FInstantiationScope&&) = delete;

	~FInstantiationScope()
	{
		Context = OldContext;
	}
};

// Generate a unique FName like MakeUniqueObjectName, but consistent across content worker and server.
// Does not try to support all the options or behaviors of MakeUniqueObjectName- just enough to let Verse
// packages compiled on the server match Verse packages compiled in the content worker.
COREUOBJECT_API FName MakeUniqueObjectNameForDefaultSubObject(UObject* Parent, UClass* Class);
} // namespace Verse

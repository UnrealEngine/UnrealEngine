// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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

// Sets the instantiation context until scope exit, then restores the previous one.
// VerseVM keeps one context per thread. BPVM keeps one for the whole process.
// A scope opened in a transaction is rolled back on abort, but one opened in AutoRTFM::Open relies on its destructor:
// if it is still open at the abort, it later restores the value the aborted transaction had set.
struct FInstantiationScope
{
	explicit FInstantiationScope(const FInstantiationContext& NewContext)
		: OldContext(GetMutable())
	{
		GetMutable() = NewContext;
	}

	FInstantiationScope(const FInstantiationScope&) = delete;
	FInstantiationScope& operator=(const FInstantiationScope&) = delete;
	FInstantiationScope(FInstantiationScope&&) = delete;
	FInstantiationScope& operator=(FInstantiationScope&&) = delete;

	~FInstantiationScope()
	{
		GetMutable() = OldContext;
	}

	// Returns the current instantiation context: the calling thread's in VerseVM, the process's in BPVM.
	static const FInstantiationContext& Get()
	{
		return GetMutable();
	}

private:
	COREUOBJECT_API static FInstantiationContext& GetMutable();

	FInstantiationContext OldContext;
};

// Generate a unique FName like MakeUniqueObjectName, but consistent across content worker and server.
// Does not try to support all the options or behaviors of MakeUniqueObjectName- just enough to let Verse
// packages compiled on the server match Verse packages compiled in the content worker.
COREUOBJECT_API FName MakeUniqueObjectNameForDefaultSubObject(UObject* Parent, UClass* Class);
} // namespace Verse

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_EDITOR

#include "UObject/WeakObjectPtr.h"

class UObject;

/** Identifies the execution source responsible for synchronous entity authoring changes, including cleanup. */
class FPCGEntityChangeOriginScope
{
public:
	PCG_API explicit FPCGEntityChangeOriginScope(const UObject* InOrigin);
	PCG_API ~FPCGEntityChangeOriginScope();

	FPCGEntityChangeOriginScope(const FPCGEntityChangeOriginScope&) = delete;
	FPCGEntityChangeOriginScope& operator=(const FPCGEntityChangeOriginScope&) = delete;

	/** Read during a change notification to retain its origin when processing is deferred. */
	PCG_API static const UObject* GetCurrentOrigin();

private:
	TWeakObjectPtr<const UObject> PreviousOrigin;
};

#endif // WITH_EDITOR

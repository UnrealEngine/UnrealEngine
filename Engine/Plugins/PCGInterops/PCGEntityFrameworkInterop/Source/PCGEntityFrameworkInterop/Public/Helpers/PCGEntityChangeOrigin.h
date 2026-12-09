// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_EDITOR

#include "UObject/WeakObjectPtr.h"

class UObject;

/** Identifies the execution source responsible for synchronous entity authoring changes, including cleanup. */
class FPCGEntityChangeOriginScope
{
public:
	PCGENTITYFRAMEWORKINTEROP_API explicit FPCGEntityChangeOriginScope(const UObject* InOrigin);
	PCGENTITYFRAMEWORKINTEROP_API ~FPCGEntityChangeOriginScope();

	FPCGEntityChangeOriginScope(const FPCGEntityChangeOriginScope&) = delete;
	FPCGEntityChangeOriginScope& operator=(const FPCGEntityChangeOriginScope&) = delete;

	/** Read during a change notification to retain its origin when processing is deferred. */
	PCGENTITYFRAMEWORKINTEROP_API static const UObject* GetCurrentOrigin();

private:
	TWeakObjectPtr<const UObject> PreviousOrigin;
};

#endif // WITH_EDITOR

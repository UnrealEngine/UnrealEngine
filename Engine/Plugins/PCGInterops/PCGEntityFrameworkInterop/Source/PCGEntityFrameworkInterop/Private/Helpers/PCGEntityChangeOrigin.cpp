// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Helpers/PCGEntityChangeOrigin.h"

#if WITH_EDITOR

#include "CoreGlobals.h"
#include "Misc/AssertionMacros.h"
#include "UObject/Object.h"

namespace PCGEntityChangeOrigin
{
	thread_local TWeakObjectPtr<const UObject> CurrentOrigin;
}

FPCGEntityChangeOriginScope::FPCGEntityChangeOriginScope(const UObject* InOrigin)
	: PreviousOrigin(PCGEntityChangeOrigin::CurrentOrigin)
{
	check(IsInGameThread());
	PCGEntityChangeOrigin::CurrentOrigin = InOrigin;
}

FPCGEntityChangeOriginScope::~FPCGEntityChangeOriginScope()
{
	PCGEntityChangeOrigin::CurrentOrigin = PreviousOrigin;
}

const UObject* FPCGEntityChangeOriginScope::GetCurrentOrigin()
{
	return PCGEntityChangeOrigin::CurrentOrigin.Get();
}

#endif // WITH_EDITOR

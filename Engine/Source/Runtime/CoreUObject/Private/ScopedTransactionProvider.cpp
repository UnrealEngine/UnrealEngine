// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ScopedTransactionProvider.h"

#if WITH_EDITOR

namespace
{
	IScopedTransactionProvider* GScopedTransactionProvider = nullptr;
}

void SetScopedTransactionProvider(IScopedTransactionProvider* InProvider)
{
	GScopedTransactionProvider = InProvider;
}

IScopedTransactionProvider* GetScopedTransactionProvider()
{
	return GScopedTransactionProvider;
}

#endif // WITH_EDITOR

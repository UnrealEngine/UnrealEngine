// Copyright Epic Games, Inc. All Rights Reserved.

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

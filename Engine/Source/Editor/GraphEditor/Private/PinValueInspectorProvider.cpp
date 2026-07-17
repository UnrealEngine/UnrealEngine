// Copyright Epic Games, Inc. All Rights Reserved.

#include "PinValueInspectorProvider.h"

#include "Misc/AssertionMacros.h"

static IPinValueInspectorProvider* GPinValueInspectorProvider = nullptr;

void SetPinValueInspectorProvider(IPinValueInspectorProvider* InProvider)
{
	GPinValueInspectorProvider = InProvider;
}

IPinValueInspectorProvider& GetPinValueInspectorProvider()
{
	check(GPinValueInspectorProvider);
	return *GPinValueInspectorProvider;
}

IPinValueInspectorProvider* GetPinValueInspectorProviderIfBound()
{
	return GPinValueInspectorProvider;
}

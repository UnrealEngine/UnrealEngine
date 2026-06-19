// Copyright Epic Games, Inc. All Rights Reserved.

#include "IPixelInspectorProvider.h"

namespace
{
	IPixelInspectorProvider* GPixelInspectorProvider = nullptr;
}

void SetPixelInspectorProvider(IPixelInspectorProvider* InProvider)
{
	GPixelInspectorProvider = InProvider;
}

IPixelInspectorProvider* GetPixelInspectorProvider()
{
	return GPixelInspectorProvider;
}

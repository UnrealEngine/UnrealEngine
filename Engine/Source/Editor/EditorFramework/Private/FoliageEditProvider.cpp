// Copyright Epic Games, Inc. All Rights Reserved.

#include "IFoliageEditProvider.h"

namespace
{
	IFoliageEditProvider* GFoliageEditProvider = nullptr;
}

void SetFoliageEditProvider(IFoliageEditProvider* InProvider)
{
	GFoliageEditProvider = InProvider;
}

IFoliageEditProvider* GetFoliageEditProvider()
{
	return GFoliageEditProvider;
}

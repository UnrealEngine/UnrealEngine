// Copyright Epic Games, Inc. All Rights Reserved.

#include "Landscape/LandscapeEngineBridge.h"

namespace
{
	ILandscapeEngineBridge* GLandscapeEngineBridge = nullptr;
}

void SetLandscapeEngineBridge(ILandscapeEngineBridge* InBridge)
{
	GLandscapeEngineBridge = InBridge;
}

ILandscapeEngineBridge* GetLandscapeEngineBridge()
{
	return GLandscapeEngineBridge;
}

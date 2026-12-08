// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GenericPlatform/GenericPlatformApplicationMisc.h"

struct APPLICATIONCORE_API FWasmPlatformApplicationMisc : public FGenericPlatformApplicationMisc
{
	static void PostInit();
	static class GenericApplication* CreateApplication();

	static bool AnchorWindowWindowPositionTopLeft()
	{
		// UE expects mouse coordinates in screen space. SDL/Wasm canvas provides in client space. 
		return true;
	}
};

typedef FWasmPlatformApplicationMisc FPlatformApplicationMisc;

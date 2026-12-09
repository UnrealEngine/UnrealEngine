// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

namespace UE::WebRHI
{
	// The browser resolves the adapter and device asynchronously, so this must run before the engine starts; OnReady then starts it.
	WEBRHI_API void BeginCreateBrowserDevice(void (*OnReady)());
	// How many pipelines draws and dispatches have made because they were not made ahead yet, since startup
	WEBRHI_API uint64 GetNumPipelinesMadeAtDrawTime();
}

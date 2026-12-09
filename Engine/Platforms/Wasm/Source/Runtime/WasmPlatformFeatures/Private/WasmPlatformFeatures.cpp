// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreMinimal.h"
#include "PlatformFeatures.h"
#include "WasmSaveGameSystem.h"

class FWasmPlatformFeatures : public IPlatformFeaturesModule
{
public:
	virtual class ISaveGameSystem* GetSaveGameSystem() override
	{
		static FWasmSaveGameSystem WasmSaveGameSystem;
		return &WasmSaveGameSystem;
	}
};

IMPLEMENT_MODULE(FWasmPlatformFeatures, WasmPlatformFeatures);

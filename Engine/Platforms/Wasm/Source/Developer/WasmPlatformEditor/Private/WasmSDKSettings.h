// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "UObject/ObjectMacros.h"
#include "UObject/Object.h"
#include "Engine/EngineTypes.h"
#include "WasmSDKSettings.generated.h"

#define UE_API WASMPLATFORMEDITOR_API

class IWasmTargetPlatformControlsModule;
class ITargetPlatformManagerModule;

USTRUCT()
struct FWasmDeviceMapping
{
	GENERATED_USTRUCT_BODY()

	UPROPERTY(EditAnywhere, Category = Wasm_Devices, Meta = (DisplayName = "Browser name"))
	FString BrowserName;

	UPROPERTY(EditAnywhere, Category = Wasm_Devices, Meta = (DisplayName = "Browser filepath"))
	FFilePath BrowserPath;
};

/**
 * Implements the settings for the Wasm SDK setup.
 */
UCLASS(MinimalAPI, config=Engine, globaluserconfig)
class UWasmSDKSettings : public UObject
{
public:
	GENERATED_UCLASS_BODY()

	// Available browsers that can be used when launching Wasm builds.
	TArray<FWasmDeviceMapping> BrowserLauncher;

#if WITH_EDITOR

	// UObject interface
	UE_API virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
	// End of UObject interface
	ITargetPlatformManagerModule * TargetManagerModule;
#endif
private:
	IWasmTargetPlatformControlsModule* TargetPlatformModule;
};

#undef UE_API

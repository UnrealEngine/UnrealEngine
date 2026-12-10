// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "StageAppSettings.generated.h"

/**
 * Global settings for Epic Stage App integration.
 */
UCLASS(config = Engine)
class EPICSTAGEAPP_API UStageAppSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	//~ Begin UDeveloperSettings implementation
	virtual FName GetContainerName() const override
	{
		return "Project";
	}

	virtual FName GetCategoryName() const override
	{
		return "Plugins";
	}

	virtual FName GetSectionName() const override
	{
		return "Epic Stage App";
	}

#if WITH_EDITOR
	virtual FText GetSectionText() const override
	{
		return NSLOCTEXT("StageAppSettings", "StageAppSettingsSection", "Epic Stage App");
	}
#endif
	//~ End UDeveloperSettings implementation

	/**
	 * The IP endpoint to listen to for app discovery messages.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Epic Stage App")
	FString DiscoveryEndpoint = "230.0.0.2";

	/**
	 * The port to listen to for app discovery messages.
	 */
	UPROPERTY(config, EditAnywhere, Category = "Epic Stage App")
	int32 DiscoveryPort = 6667;

	/**
	 * How many seconds to wait for app discovery messages.
	 */
	UE_DEPRECATED(5.4, "This setting is no longer used.")
	UPROPERTY(config, EditAnywhere, Category = "Epic Stage App")
	float DiscoverySocketWaitTime = 10.f;
};

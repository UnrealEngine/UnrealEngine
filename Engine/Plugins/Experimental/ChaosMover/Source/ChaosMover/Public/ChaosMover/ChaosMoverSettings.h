// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"

#include "ChaosMoverSettings.generated.h"

/** 
 * Settings for the Chaos Mover Plugin
 */
UCLASS(Config = Engine, DefaultConfig, meta = (DisplayName = "Chaos Mover"), MinimalAPI)
class UChaosMoverSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:

	CHAOSMOVER_API UChaosMoverSettings();

	/** In the Pathed Movement controller, how far in the future to delay the change in movement behavior 
	* 	for scheduled changes, leaving enough time to all end points to receive the change before
	*   it is scheduled to take effect, and therefore avoid corrections.
	*   There is an option to avoid scheduling altogether, this only applies to scheduled changes.
	*   To avoid any corrections (but increase latency), schedule any change and set this value to be
	*   greater than the max round trip time (RTT) supported.
	*/
	UPROPERTY(Config, EditAnywhere, Category = "Chaos Mover", meta = (Units = "s", ClampMin = "0.0"))
	float PathedMovementSchedulingDelaySeconds = 0.3f;
};

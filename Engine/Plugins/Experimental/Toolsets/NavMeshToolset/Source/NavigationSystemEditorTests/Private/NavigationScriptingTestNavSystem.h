// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "NavigationSystem.h"
#include "NavigationScriptingTestNavSystem.generated.h"

/** Navigation system class a test registers as GEngine->NavigationSystemClass, with a supported-agent list the test controls. */
UCLASS(Transient)
class UNavigationScriptingTestNavSystem : public UNavigationSystemV1
{
	GENERATED_BODY()

public:
	void SetTestSupportedAgents(const TArray<FNavDataConfig>& Agents)
	{
		SupportedAgents = Agents;
	}
};

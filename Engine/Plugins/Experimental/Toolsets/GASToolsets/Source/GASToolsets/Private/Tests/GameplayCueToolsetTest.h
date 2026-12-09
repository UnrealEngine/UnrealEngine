// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "GameFramework/Actor.h"
#include "GameplayCueInterface.h"

#include "GameplayCueToolsetTest.generated.h"

/// Actor class used exclusively in automation tests. The tests register it as a class that handles
/// gameplay cue events, so Blueprints deriving from it are searched for gameplay cue event functions.
UCLASS(Hidden, MinimalAPI)
class AGASToolsetsTestCueHandlerActor : public AActor, public IGameplayCueInterface
{
	GENERATED_BODY()
};

/// Actor class used exclusively in automation tests: a native class with a gameplay cue event function of its own
/// for "GameplayCue.GASToolsetsEventTest.Native", and no Blueprint deriving from it.
UCLASS(Hidden, MinimalAPI)
class AGASToolsetsTestNativeCueHandlerActor : public AGASToolsetsTestCueHandlerActor
{
	GENERATED_BODY()

public:
	UFUNCTION()
	void GameplayCue_GASToolsetsEventTest_Native(EGameplayCueEvent::Type EventType, const FGameplayCueParameters& Parameters)
	{
	}
};

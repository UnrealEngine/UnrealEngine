// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "UObject/Object.h"
#include "Scripting/NavigationBuildResult.h"
#include "Scripting/NavigationEditorSubsystem.h"
#include "NavigationBuildTestGenerationListener.generated.h"

class ANavigationData;
class UWorld;

/** Listener on OnNavigationGenerationFinishedDelegate that starts a navigation build of World from inside the broadcast, as a bound script would. */
UCLASS(Transient)
class UNavigationBuildTestGenerationListener : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION()
	void OnGenerationFinished(ANavigationData* NavData)
	{
		++NumCalls;
		Next = UNavigationEditorSubsystem::BuildNavigation(World);
	}

	UPROPERTY()
	TObjectPtr<UWorld> World;

	/** The build started from the latest callback. */
	UPROPERTY()
	TObjectPtr<UAsyncFunctionResult> Next;

	int32 NumCalls = 0;
};

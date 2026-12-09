// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "UObject/Object.h"
#include "Scripting/NavigationBuildResult.h"
#include "Scripting/NavigationEditorSubsystem.h"
#include "NavigationBuildTestCompletionListener.generated.h"

class UWorld;

/** Completion listener that starts the next navigation build of World from inside the completion broadcast. */
UCLASS(Transient)
class UNavigationBuildTestCompletionListener : public UObject
{
	GENERATED_BODY()

public:
	UFUNCTION()
	void OnCompleted(UAsyncFunctionResult* Result)
	{
		Next = UNavigationEditorSubsystem::BuildNavigation(World);
	}

	UPROPERTY()
	TObjectPtr<UWorld> World;

	/** The build started by OnCompleted. */
	UPROPERTY()
	TObjectPtr<UAsyncFunctionResult> Next;
};

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"

#include "NavigationBuildResult.generated.h"

/** What BuildNavigation did for one navigation data of the world. */
USTRUCT()
struct FNavigationDataBuildReport
{
	GENERATED_BODY()

	/** The agent the navigation data serves. */
	UPROPERTY(meta = (PythonReadOnly))
	FName AgentName;

	/** Actor name of the navigation data. */
	UPROPERTY(meta = (PythonReadOnly))
	FString NavDataName;

	/**
	 * False when the full rebuild skipped it: a game world without runtime generation, or build bounds set on the system
	 * (only the bounded tiles are rebuilt then).
	 */
	UPROPERTY(meta = (PythonReadOnly))
	bool bRebuilt = false;

	/** The generator's flag; baking volumes narrow the build only when true. */
	UPROPERTY(meta = (PythonReadOnly))
	bool bRestrictedToActiveTiles = false;
};

/** Result of a completed BuildNavigation call. */
USTRUCT()
struct FNavigationBuildReport
{
	GENERATED_BODY()

	/** Wall time of the navigation system's Build() call. */
	UPROPERTY(meta = (PythonReadOnly))
	double DurationSeconds = 0.0;

	/** ANavigationBakingVolume actors in the world when the build started. */
	UPROPERTY(meta = (PythonReadOnly))
	int32 NumBakingVolumes = 0;

	/** One entry per navigation data registered with the system when the build ended. */
	UPROPERTY(meta = (PythonReadOnly))
	TArray<FNavigationDataBuildReport> NavData;
};

/** Result of BuildNavigation, complete when returned; Value is valid when Error is empty. */
UCLASS(MinimalAPI)
class UAsyncFunctionResultNavigationBuild : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	/** The report of the build; default when Error is set. */
	UPROPERTY(meta = (PythonReadOnly))
	FNavigationBuildReport Value;

	/**
	 * Completes the result with the build's report and notifies OnCompleted listeners.
	 * @param InValue the report; moved into Value
	 * @return false when the result was already complete, in which case Value is left as it was
	 */
	bool SetValue(FNavigationBuildReport&& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	}
};

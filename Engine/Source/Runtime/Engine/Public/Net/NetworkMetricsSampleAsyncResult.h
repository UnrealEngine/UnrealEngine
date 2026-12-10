// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"
#include "Net/NetworkReplicationSubsystem.h"

#include "NetworkMetricsSampleAsyncResult.generated.h"

/** Completes with what a UNetworkReplicationSubsystem::SampleMetrics call measured, or with an error if the sample couldn't finish. */
UCLASS(MinimalAPI, NotBlueprintType)
class UNetworkMetricsSampleAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	/** What was measured. Set once the result completes without an error. */
	UPROPERTY(meta = (PythonReadOnly))
	FNetworkMetricsSampleResult Value;

	bool SetValue(const FNetworkMetricsSampleResult& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(FNetworkMetricsSampleResult(InValue), Value);
	}
};

// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"

#include "CaptureManagerDeviceTypes.h"

#include "CaptureManagerDeviceDiscoverAsyncResult.generated.h"

/**
 * Pending result of DiscoverDevices.
 *
 * Listening runs on a worker thread so the editor stays responsive. The call is still self-contained: this single
 * result resolves the complete device list, so there is no status, poll, or cancel verb to call.
 * Every outcome, including a failure to start listening, is delivered as Value.
 */
UCLASS()
class UCaptureManagerDeviceDiscoverAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	/** Completes the result with the discovery outcome. */
	bool SetValue(FCaptureManagerDiscoverDevicesResult&& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	}

	/** Completed discovery outcome. Check ErrorCode before using Devices. */
	UPROPERTY(BlueprintReadOnly, Category = "CaptureManager|Device")
	FCaptureManagerDiscoverDevicesResult Value;
};

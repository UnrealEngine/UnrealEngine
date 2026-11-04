// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"

#include "CaptureManagerDeviceTypes.h"

#include "CaptureManagerDeviceListTakesAsyncResult.generated.h"

/**
 * Pending result of ListDeviceTakes.
 *
 * Connecting and reading the take list run on a worker thread so the editor stays responsive. The call is
 * self-contained: this single result resolves one requested page of takes, so there is no status, poll, or
 * cancel verb to call. Check bTruncated to determine if subsequent pages should be requested. Separate calls
 * are not an isolated snapshot if device contents change.
 * Every outcome, including an invalid endpoint or a failed connection, is delivered as Value.
 */
UCLASS()
class UCaptureManagerDeviceListTakesAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	/** Completes the result with the listing outcome. */
	bool SetValue(FCaptureManagerListDeviceTakesResult&& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	}

	/** Completed listing outcome. Check ErrorCode before using Takes, and bTruncated for additional pages. */
	UPROPERTY(BlueprintReadOnly, Category = "CaptureManager|Device")
	FCaptureManagerListDeviceTakesResult Value;
};

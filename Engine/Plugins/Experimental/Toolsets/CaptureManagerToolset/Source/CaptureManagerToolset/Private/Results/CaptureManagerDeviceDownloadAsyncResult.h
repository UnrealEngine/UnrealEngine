// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AsyncFunctionResult/AsyncFunctionResult.h"

#include "CaptureManagerDeviceTypes.h"

#include "CaptureManagerDeviceDownloadAsyncResult.generated.h"

/**
 * Pending result of DownloadDeviceTakes.
 *
 * The downloads run on a worker thread because every device call blocks. The call is still self-contained:
 * this single result resolves the complete batch outcome, so there is no status, poll, or cancel verb to call.
 *
 * Every outcome is delivered as Value. A request rejected before connecting has ErrorCode InvalidArgument and no
 * TakeResults; otherwise TakeResults has one entry per requested take, including unsafe or duplicate names.
 */
UCLASS()
class UCaptureManagerDeviceDownloadAsyncResult : public UAsyncFunctionResult
{
	GENERATED_BODY()

public:
	/** Completes the result with the batch outcome. */
	bool SetValue(FCaptureManagerBatchDownloadTakesResult&& InValue)
	{
		return MaybeBroadcastSuccessfulCompletion(MoveTemp(InValue), Value);
	}

	/** Completed batch outcome. Check ErrorCode before using TakeResults. */
	UPROPERTY(BlueprintReadOnly, Category = "CaptureManager|Device")
	FCaptureManagerBatchDownloadTakesResult Value;
};

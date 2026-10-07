// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ToolsetRegistry/ToolsetDefinition.h"

#include "CaptureManagerDeviceTypes.h"
#include "Results/CaptureManagerDeviceDiscoverAsyncResult.h"
#include "Results/CaptureManagerDeviceDownloadAsyncResult.h"
#include "Results/CaptureManagerDeviceListTakesAsyncResult.h"

#include "CaptureManagerDeviceTools.generated.h"

/**
 * Capture device tools: find devices on the local network, list the takes stored on one, and copy takes into a
 * local folder for ingest. Each verb returns its complete result when it resolves; there is nothing to poll.
 */
UCLASS(BlueprintType, Hidden)
class UCaptureManagerDeviceTools : public UToolsetDefinition
{
	GENERATED_BODY()

public:

	/**
	 * Finds capture devices (e.g. Live Link Face) on the local network. Sends a discovery request and listens
	 * for replies. Pass a returned IpAddress and Port as the Endpoint of ListDeviceTakes or DownloadDeviceTakes.
	 * A device that is off, on another network, or behind a firewall does not reply, so an empty Devices list is
	 * not an error. If an expected device is missing, ask the user for its IP address and call ListDeviceTakes.
	 * Read-only.
	 *
	 * @param ListenTimeoutSeconds  Seconds to listen for replies. Default: 3. Clamped to 1..10.
	 * @param MaxResults            Maximum devices to return; 0 = no limit. Default: 0. Negative counts as 0.
	 * @return Devices that replied, each listed once. ErrorCode: ConnectionFailed = listening could not start;
	 *   ask the user for the device's IP address instead.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "CaptureManager|Device")
	static UCaptureManagerDeviceDiscoverAsyncResult* DiscoverDevices(UPARAM(meta = (ClampMin = "1", ClampMax = "10")) int32 ListenTimeoutSeconds = 3, int32 MaxResults = 0);

	/**
	 * Lists the takes stored on one capture device. Connects, reads the take list, and disconnects; pass each
	 * TakeName to DownloadDeviceTakes. Takes are sorted by TakeName (case-sensitive). Separate calls are not an
	 * isolated snapshot if device contents change. Read-only.
	 *
	 * @param Endpoint    Device address from DiscoverDevices or the user.
	 * @param MaxResults  Maximum takes to return; 0 = no limit. Default: 10. Negative counts as 0.
	 * @param Offset      Number of takes to skip. Default: 0. Negative counts as 0.
	 * @return The takes. Check bTruncated; if true, more takes remain, call again with Offset = Offset + Takes.Num().
	 *   ErrorCode: InvalidArgument = fix IpAddress or Port; ConnectionFailed or ConnectionTimeout = check
	 *   the device is on, on the same network, and its capture app is open, then retry; Disconnected = the
	 *   device dropped the connection, retry.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Read"), Category = "CaptureManager|Device")
	static UCaptureManagerDeviceListTakesAsyncResult* ListDeviceTakes(
		const FCaptureManagerDeviceEndpoint& Endpoint,
		UPARAM(meta = (ClampMin = "0")) int32 MaxResults = 10,
		UPARAM(meta = (ClampMin = "0")) int32 Offset = 0);

	/**
	 * Copies takes from a capture device (e.g. Live Link Face) into a local folder, one after another.
	 * Use TakeName values from ListDeviceTakes; pass each LocalTakeDirectory to IngestLiveLinkFace.
	 *
	 * Existing folders are never touched: if <DownloadRootDirectory>/<TakeName> already exists,
	 * the take is SkippedExisting and the network download is skipped. To re-download, ask the user
	 * to delete or rename that folder first.
	 * Safe to retry with the same request: completed takes come back SkippedExisting.
	 *
	 * A failure in one take does not stop the others. A lost connection or cancellation stops the batch;
	 * takes not finished are Aborted.
	 *
	 * @param Request  See FCaptureManagerBatchDownloadRequest.
	 * @return ErrorCode InvalidArgument = the request was rejected before connecting (invalid Endpoint, empty
	 *   TakeNames, empty or relative DownloadRootDirectory, or ConnectionTimeoutSeconds not positive); TakeResults
	 *   is empty; fix the field named in ErrorMessage. Otherwise TakeResults has one entry per requested name, in
	 *   order. Status: Succeeded = downloaded now; SkippedExisting = folder already existed, contents not checked;
	 *   Failed = this take failed (InvalidArgument: unsafe/duplicate name or session/device rejected the arguments; TakeNotFound: re-run
	 *   ListDeviceTakes; DownloadFailed: retry once, then report); Aborted = not finished because the batch stopped.
	 *   ErrorCode: ConnectionFailed or ConnectionTimeout = check the device is on and reachable, then retry
	 *   the same request; Disconnected = the device dropped the connection, retry the same request;
	 *   Canceled = user or device canceled, do not retry unless the user asks.
	 */
	UFUNCTION(meta = (AICallable, AIAccessMode = "Write"), Category = "CaptureManager|Device")
	static UCaptureManagerDeviceDownloadAsyncResult* DownloadDeviceTakes(const FCaptureManagerBatchDownloadRequest& Request);
};

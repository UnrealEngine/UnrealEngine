// Copyright Epic Games, Inc. All Rights Reserved.
package com.epicgames.unreal.download;

import com.epicgames.unreal.download.UEDownloadWorker.EDownloadCompleteReason;

//Interface for a class that wants to be notified when a download completes
public interface DownloadProgressListener
{
	public void OnDownloadProgress(String DestinationLocation, long TotalBytesWritten, long BytesWrittenSinceLastCall);
	public void OnDownloadGroupProgress(int GroupID, int Progress, boolean Indeterminate);
	public void OnDownloadComplete(String DestinationLocation, EDownloadCompleteReason CompleteReason);
	public void OnDownloadMetrics(String DestinationLocation, long TotalBytesDownloaded, long DownloadDuration, long DownloadStartTimeUTC, long DownloadEndTimeUTC);
	public void OnAllDownloadsComplete(boolean bDidAllRequestsSucceed);
	public void OnDownloadEnqueued(String DestinationLocation, boolean bEnqueueSuccess);
}
// Copyright Epic Games, Inc. All Rights Reserved.

package com.epicgames.unreal.download.fetch;

import android.content.Context;
import android.content.SharedPreferences;
import android.net.Uri;

import com.epicgames.unreal.Logger;
import com.epicgames.unreal.download.datastructs.DownloadDescription;
import com.epicgames.unreal.download.datastructs.DownloadQueueDescription;
import com.epicgames.unreal.download.DownloadProgressListener;
import com.epicgames.unreal.download.asyncdownloader.AsyncDownloader;
import com.epicgames.unreal.download.asyncdownloader.AsyncDownloaderListener;
import com.epicgames.unreal.download.asyncdownloader.AsyncDownloadRequest;
import com.epicgames.unreal.download.asyncdownloader.AsyncDownloadRequestListener;

import com.epicgames.unreal.download.UEDownloadWorker.EDownloadCompleteReason;

import okhttp3.OkHttpClient;

import androidx.annotation.Nullable;
import androidx.annotation.NonNull;

import java.io.File;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Set;
import java.util.Map;
import java.net.URL;

public class FetchManagerNew implements FetchManagerInterface
{
	// ---------------------------------------------------------------------------------------------------------------------
	// public interface
	// ---------------------------------------------------------------------------------------------------------------------	

	public static synchronized FetchManagerNew GetSharedManager()
	{
		return SharedManager;
	}

	@Override	
	public synchronized void StopWork(String WorkID)
	{
		Log.debug("FetchManagerNew: StopWork");
		if (AsyncDownloader != null)
		{
			AsyncDownloader.CancelAll();
		}
	}
	
	@Override
	public synchronized void EnqueueRequests(@NonNull Context context, @NonNull DownloadQueueDescription QueueDescription)
	{
		Log.debug("FetchManagerNew: EnqueueRequests with " + QueueDescription.DownloadDescriptions.size() + " requests");

		NumFailedRequests = 0;
		if (QueueDescription.DownloadDescriptions.size() == 0) {
			return;
		}

		if (AsyncDownloader == null)
		{
			SharedPreferences preferences = context.getSharedPreferences("BackgroundDownload", context.MODE_PRIVATE);
			boolean AllowHTTP2 = preferences.getBoolean("AllowHTTP2", false);
			AsyncDownloader = new AsyncDownloader(AllowHTTP2, QueueDescription.MaxConcurrentDownloads);
			SetupAllDownloadsCompletedListener_Internal();
		}
		else
		{
			AsyncDownloader.SetMaxConcurrent(QueueDescription.MaxConcurrentDownloads);
		}

		GlobalDownloadProgressListener = QueueDescription.ProgressListener;

		for (DownloadDescription DownloadDescription : QueueDescription.DownloadDescriptions)
		{
			final String TargetLocation = DownloadDescription.DestinationLocation;
			final String DownloadLocation = DownloadDescription.DestinationLocation + ".temp";

			final boolean bSuccess = AsyncDownloader.Submit(
				new AsyncDownloadRequest.Builder()
					.SetId(DownloadDescription.DestinationLocation)
					.SetRequestId(DownloadDescription.RequestID)
					.SetUrls(List.copyOf(DownloadDescription.URLs))
					.SetMaxRetries(DownloadDescription.MaxRetryCount)
					.SetGroupID(DownloadDescription.GroupID)
					.SetTargetFile(new File(DownloadLocation))
					.SetResumeIfPossible(true)
					.SetTotalSize(DownloadDescription.TotalBytesNeeded)
					.Build(),
				new AsyncDownloadRequestListenerImpl(this, GlobalDownloadProgressListener, TargetLocation, DownloadLocation));
			GlobalDownloadProgressListener.OnDownloadEnqueued(DownloadDescription.DestinationLocation, bSuccess);
		}

		// clear flag that stops downloader from downloading
		ResumeAllDownloads();
	}

	@Override
	public synchronized void PauseDownload(String DestinationLocation, boolean bPause)
	{
		if (AsyncDownloader == null) {
			return;
		}
		if (bPause) {
			AsyncDownloader.Pause(DestinationLocation);
		} else {
			AsyncDownloader.Resume(DestinationLocation);
		}
	}

	@Override
	public synchronized void PauseAllDownloads()
	{
		if (AsyncDownloader == null) {
			return;
		}
		AsyncDownloader.PauseAll();
	}

	@Override
	public synchronized void ResumeAllDownloads()
	{
		if (AsyncDownloader == null) {
			return;
		}
		AsyncDownloader.ResumeAll();
	}

	@Override
	public synchronized void CancelDownload(String DestinationLocation)
	{
		if (AsyncDownloader == null) {
			return;
		}
		AsyncDownloader.Cancel(DestinationLocation);
	}

	@Override
	public synchronized void RetryDownload(String DestinationLocation)
	{
		if (AsyncDownloader == null) {
			return;
		}
		AsyncDownloader.Retry(DestinationLocation);
	}

	@Override
	public synchronized void RequestGroupProgressUpdate(int GroupID, DownloadProgressListener ListenerToUpdate)
	{
		if (GlobalDownloadProgressListener == null) {
			return;
		}

		if (AsyncDownloader == null) {
			GlobalDownloadProgressListener.OnDownloadGroupProgress(GroupID, 0, true);
			return;
		}

		float Progress = AsyncDownloader.GetGroupProgress(GroupID);
		if (Progress < 0) {
			GlobalDownloadProgressListener.OnDownloadGroupProgress(GroupID, 0, true);
			return;
		}

		GlobalDownloadProgressListener.OnDownloadGroupProgress(GroupID,  (int)Math.ceil(Progress * 100.0f), false);
	}
	
	@Override
	public synchronized void SetAllDownloadsCompletedListener(@NonNull AllDownloadsCompletedListener Listener)
	{
		AllDownloadsCompletedListener = Listener;
		SetupAllDownloadsCompletedListener_Internal();
	}

	@Override
	public void NetworkAvailable() 
	{
		if (AsyncDownloader == null) {
			return;
		}
		AsyncDownloader.ResumeAll();
	}

	@Override
	public void NetworkLost() {
		if (AsyncDownloader == null) {
			return;
		}
		AsyncDownloader.PauseAll();
	}

	// ---------------------------------------------------------------------------------------------------------------------
	// private data + methods
	// ---------------------------------------------------------------------------------------------------------------------

	private FetchManagerNew() {}

	private void SetupAllDownloadsCompletedListener_Internal() {
		if (AsyncDownloader != null) {
			AsyncDownloader.SetAsyncDownloaderListener(new AsyncDownloaderListener() {
				@Override
				public void OnAllCompleted() {
					final boolean bAllRequestsSucceeded = NumFailedRequests == 0;

					if (AllDownloadsCompletedListener != null) {
						AllDownloadsCompletedListener.OnAllDownloadsCompleted(bAllRequestsSucceeded);
					}

					if (GlobalDownloadProgressListener != null) {
						GlobalDownloadProgressListener.OnAllDownloadsComplete(bAllRequestsSucceeded);
					}
				}
			});
		}
	}
	
	private static volatile FetchManagerNew SharedManager = new FetchManagerNew();
	private volatile OkHttpClient OkHttpClient = null;
	private volatile AllDownloadsCompletedListener AllDownloadsCompletedListener = null;
	private volatile AsyncDownloader AsyncDownloader = null;
	private volatile DownloadProgressListener GlobalDownloadProgressListener = null;
	private volatile int NumFailedRequests = 0;
	private Logger Log = new Logger("UE", "FetchManagerNew");

	// ---------------------------------------------------------------------------------------------------------------------
	// private helper class
	// ---------------------------------------------------------------------------------------------------------------------

	final private class AsyncDownloadRequestListenerImpl implements AsyncDownloadRequestListener {

		public AsyncDownloadRequestListenerImpl(@NonNull FetchManagerNew Owner, @NonNull DownloadProgressListener ProgressListener, String TargetLocation, String DownloadLocation) {
			this.Owner = Owner;
			this.ProgressListener = ProgressListener;
			this.TargetLocation = TargetLocation;
			this.DownloadLocation = DownloadLocation;
		}

		@Override
		public void OnStart(String Id, URL url, long startingOffset, long totalBytesOrMinus1) {
			LastDownloadedSoFar = startingOffset;
			TotalBytes = totalBytesOrMinus1;			// total target file size, regardless of starting offset

			if (StartTime == -1L) {
				StartTime = System.currentTimeMillis();
			}

			// reporting LastDownloadedSoFar as "bytes downloaded since last call" gives less jumpy progress bars
			ProgressListener.OnDownloadProgress(Id, LastDownloadedSoFar, LastDownloadedSoFar);	
		}
		@Override
		public void OnProgress(String Id, long bytesDownloadedSoFar, long totalBytesOrMinus1) {
			// Log.debug("OnProgress: " + Id + " | " + bytesDownloadedSoFar + " | " + totalBytesOrMinus1);

			// the Math.max below is only necessary if resuming a download after an error, and the server suddenly stops supporting "206 Partial Content"
			long TotalDownloadedSinceLastCall = Math.max(0L, bytesDownloadedSoFar - LastDownloadedSoFar);	
			LastDownloadedSoFar = bytesDownloadedSoFar;
			ProgressListener.OnDownloadProgress(Id, TotalDownloadedSinceLastCall, LastDownloadedSoFar);
		}
		@Override
		public void OnSuccess(String Id, File file) {
			EDownloadCompleteReason Reason = EDownloadCompleteReason.Success;
			File NewFileAtDestinationLocation = new File(TargetLocation);
			if (!file.renameTo(NewFileAtDestinationLocation)) {
				Log.error("OnSuccess: Failed to rename " + DownloadLocation + " to " + TargetLocation + ", switching to error instead");
				Reason = EDownloadCompleteReason.Error;
			}

			OnCompleteDownload_Internal(Id, Reason);
		}
		@Override
		public void OnError(String Id, Throwable Error, @Nullable URL LastTriedUrl) {
			Log.debug("OnError: " + Id);
			OnCompleteDownload_Internal(Id, EDownloadCompleteReason.OutOfRetries);
		}
		@Override
		public void OnPaused(String Id) {
			// do we need to do something here?
		}

		private void OnCompleteDownload_Internal(String Id, EDownloadCompleteReason Reason) {
			long EndTime = System.currentTimeMillis();

			long Duration = 0;
			if (EndTime > StartTime) {
				Duration = EndTime - StartTime;
			}

			if (Reason != EDownloadCompleteReason.Success) {
				Owner.NumFailedRequests++;
			}

			ProgressListener.OnDownloadMetrics(Id, TotalBytes, Duration, StartTime, EndTime);
			ProgressListener.OnDownloadComplete(Id, Reason);
		}

		private long LastDownloadedSoFar = 0;
		private long TotalBytes = 0;
		private long StartTime = -1L;
		private @NonNull DownloadProgressListener ProgressListener = null;
		private @NonNull FetchManagerNew Owner;
		private Logger Log = new Logger("UE", "FetchManagerNew");
		private String TargetLocation;
		private String DownloadLocation;
	}

}

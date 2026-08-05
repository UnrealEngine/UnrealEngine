// Copyright Epic Games, Inc. All Rights Reserved.

package com.epicgames.unreal.download.asyncdownloader;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import okhttp3.*;
import okio.BufferedSource;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.net.URL;
import java.nio.channels.FileChannel;
import java.nio.file.Files;
import java.nio.file.StandardOpenOption;
import java.time.Duration;
import java.util.*;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicBoolean;

import com.epicgames.unreal.GameActivity;
import com.epicgames.unreal.Logger;

public class AsyncDownloader {

	// ---------------------------------------------------------------------------------------------------------------------
	// public interface
	// ---------------------------------------------------------------------------------------------------------------------	
	
	public AsyncDownloader(boolean AllowHTTP2, int MaxConcurrent) {
		this(AllowHTTP2, MaxConcurrent, 4, 30);
	}

	// Spreads M (MaxConcurrent) downloads over N (NumHttp2Connections) client pools; OkHttp coalesces same-host
	// HTTP/2 onto one connection, so separate pools are what allow N of them at ~M/N streams each. N is a target,
	// not a guarantee: a pool opens more if Urls failover spans hosts, or if HTTP/1.1 gets negotiated (one
	// connection per call). HTTP/1.1-only uses a single worker, as before.
	public AsyncDownloader(boolean AllowHTTP2, int MaxConcurrent, int NumHttp2Connections, int CallTimeoutMinutes) {
		Log.debug("AsyncDownloader config: AllowHTTP2=" + AllowHTTP2 + " | MaxConcurrent=" + MaxConcurrent + " | NumHttp2Connections=" + NumHttp2Connections + " | CallTimeoutMinutes=" + CallTimeoutMinutes);
		final int NumWorkers = AllowHTTP2 ? Math.max(1, NumHttp2Connections) : 1;
		final int Concurrent = Math.max(1, MaxConcurrent);
		this.SlotsPerWorker = ComputeSlotsPerWorker(Concurrent, NumWorkers);
		Log.debug("AsyncDownloader setup: NumWorkers=" + NumWorkers + " | SlotsPerWorker=" + this.SlotsPerWorker + " | MaxSlots=" + (NumWorkers * this.SlotsPerWorker));

		// Shared timeouts/protocols; the per-worker Dispatcher and ConnectionPool below are what keep same-host
		// HTTP/2 transfers from coalescing onto one shared connection.
		OkHttpClient Base = new OkHttpClient.Builder()
				.callTimeout(Duration.ofMinutes(Math.max(1, CallTimeoutMinutes)))		// max duration of the entire request, at least 1 minute
				.connectTimeout(Duration.ofSeconds(20))
				.readTimeout(Duration.ofMinutes(5))
				.protocols(AllowHTTP2 ? List.of(Protocol.HTTP_2, Protocol.HTTP_1_1) : List.of(Protocol.HTTP_1_1))
				.build();
		this.Workers = new OkHttpClient[NumWorkers];
		this.WorkerLoad = new long[NumWorkers];
		this.WorkerActive = new int[NumWorkers];
		for (int i = 0; i < NumWorkers; ++i) {
			Dispatcher WorkerDispatcher = new Dispatcher();
			WorkerDispatcher.setMaxRequests(SlotsPerWorker);
			WorkerDispatcher.setMaxRequestsPerHost(SlotsPerWorker);
			this.Workers[i] = Base.newBuilder()
					.dispatcher(WorkerDispatcher)
					.connectionPool(new ConnectionPool())
					.build();
			this.WorkerLoad[i] = 0;
		}
	}

	public synchronized void SetMaxConcurrent(int MaxConcurrent) {
		final int Concurrent = Math.max(1, MaxConcurrent);
		SlotsPerWorker = ComputeSlotsPerWorker(Concurrent, Workers.length);
		for (OkHttpClient Worker : Workers) {
			Worker.dispatcher().setMaxRequests(SlotsPerWorker);
			Worker.dispatcher().setMaxRequestsPerHost(SlotsPerWorker);
		}
	}

	public synchronized void SetAsyncDownloaderListener(AsyncDownloaderListener Listner) { 
		this.DownloaderListener = Listner;
	}

	public synchronized boolean Submit(AsyncDownloadRequest Request, AsyncDownloadRequestListener Listener) {
		//Log.debug("Submit: Id=" + Request.Id);
		DownloadEntry Existing = Entries.get(Request.Id);
		if (Existing == null) {
			DownloadEntry Entry = new DownloadEntry(Request, Listener);
			Entries.put(Request.Id, Entry);
			StartOrQueue(Entry);
			return true;
		}
		Existing.Listener = Listener;
		//Log.debug("Submit: pre-Existing, updated Listener");
		return false;
	}

	public synchronized void Pause(String Id, boolean userPaused) {
		//Log.debug("Pause: Id=" + Id);
		DownloadEntry Entry = Entries.get(Id);
		if (Entry == null) {
			return;
		}
		if (Entry.State == EState.PAUSED) {
			//Log.debug("Pause: Id=" + Id + " is already paused, ignoring call");
			return;
		}
		if (userPaused)
		{
			Entry.UserPaused = true;
		}
		Call c = Entry.currentCall;
		if (c != null) {
			c.cancel();
		}
		// Clear so Resume's StartOrQueue sees no live call. The cancelled call's callback is then rejected as stale,
		// which is right: this method has already parked the entry and fired OnPaused.
		Entry.currentCall = null;
		ReleaseWorker(Entry);
		Entry.State = EState.PAUSED;
		Entry.Listener.OnPaused(Id);
		Entry.Attempts = 0;
	}

	public synchronized void PauseAll() {
		if (PausedAll.get()) {
			return;
		}
		//Log.debug("PauseAll");
		PausedAll.set(true);
		for (DownloadEntry Entry : Entries.values()) {
			Pause(Entry.Request.Id, false);
		}
	}

	public synchronized void Resume(String Id, boolean userResumed) {
		//Log.debug("Resume: Id=" + Id);
		DownloadEntry Entry = Entries.get(Id);
		if (Entry == null) {
			return;
		}
		if (Entry.State != EState.PAUSED) {
			//Log.debug("Resume: Id=" + Id + " not paused, ignoring call");
			return;
		}
		if (userResumed)
		{
			Entry.UserPaused = false;
		}
		StartOrQueue(Entry);
	}

	public synchronized void ResumeAll() {
		if (!PausedAll.get()) {
			return;
		}
		//Log.debug("ResumeAll");
		PausedAll.set(false);
		for (DownloadEntry Entry : Entries.values()) {
			Resume(Entry.Request.Id, false);
		}
	}

	public synchronized void Cancel(String Id) {
		//Log.debug("Cancel: Id=" + Id);
		DownloadEntry Entry = Entries.remove(Id);
		if (Entry == null) {
			return;
		}
		Call c = Entry.currentCall;
		if (c != null) {
			c.cancel();
		}
		Entry.currentCall = null;
		ReleaseWorker(Entry);
		Entry.State = EState.CANCELLED;
		CheckIfAllDownloadsCompleted();
	}

	public synchronized void CancelAll() {
		//Log.debug("CancelAll");

		// do not fire the AllDownloadsComplete if we're cancelling them all
		bAllowCheckIfAllDownloadsCompleted = false;
		try {
			for (String Id : new ArrayList<>(Entries.keySet())) {
				Cancel(Id);
			}
		} finally {
			bAllowCheckIfAllDownloadsCompleted = true;
		}
	}

	public synchronized void Retry(String Id) {
		//Log.debug("Retry: Id=" + Id);

		DownloadEntry OldEntry = Entries.remove(Id);
		if (OldEntry == null) {
			return;
		}

		AsyncDownloadRequest Req = OldEntry.Request;
		AsyncDownloadRequestListener Listener = OldEntry.Listener;

		OldEntry.Cancelled = true;
		Call c = OldEntry.currentCall;
		if (c != null) {
			c.cancel();
		}
		OldEntry.currentCall = null;
		ReleaseWorker(OldEntry);
		OldEntry.State = EState.CANCELLED;

		DownloadEntry NewEntry = new DownloadEntry(Req, Listener);
		NewEntry.UserPaused = false;
		Entries.put(Req.Id, NewEntry);

		// try it again :)
		StartOrQueue(NewEntry);
	}

	public synchronized float GetGroupProgress(int GroupID) {
		long TotalBytes = 0;
		long DownloadedBytes = 0;

		for (DownloadEntry e : Entries.values()) {
			if (e.Request.GroupID != GroupID) {
				continue;
			}
			if (e.Request.TotalSize <= 0) {
				return -1f;
			}

			if (e.State == EState.COMPLETED) {
				DownloadedBytes += e.Request.TotalSize;
			} else {
				DownloadedBytes += e.DownloadedSoFar;
			}
			TotalBytes += e.Request.TotalSize;
		}

		if (TotalBytes == 0L) {
			return -1f;
		}
		return Math.min(1f, (float)DownloadedBytes / (float)TotalBytes);
	}

	public synchronized String[] GetRunningDestinationLocations() {
		ArrayList<String> result = new ArrayList<>();
		for (Map.Entry<String, DownloadEntry> entry : Entries.entrySet()) {
			DownloadEntry e = entry.getValue();
			// EState.RUNNING is set at enqueue time, before OkHttp's Dispatcher assigns a connection.
			// With MaxActiveDownloads, entries beyond the limit are queued internally by OkHttp but still
			// marked RUNNING. Use two signals to confirm a real connection:
			//   - bResponseReceived: HTTP response headers received (connection established)
			//   - DownloadedSoFar > 0: body data is flowing
			if (e.State == EState.RUNNING && (e.bResponseReceived || e.DownloadedSoFar > 0)) {
				result.add(entry.getKey());
			}
		}
		return result.toArray(new String[0]);
	}

	// ---------------------------------------------------------------------------------------------------------------------
	// private data + methods
	// ---------------------------------------------------------------------------------------------------------------------

	private void DeleteFileIfExists(File file) {
		try {
			Files.deleteIfExists(file.toPath());
		} catch (IOException ignored) {
		}
	}

	// ceil(M / N). If M isn't a multiple of N the aggregate cap (N * slots) exceeds MaxConcurrent; accepted, but warn.
	private int ComputeSlotsPerWorker(int Concurrent, int NumWorkers) {
		final int Slots = Math.max(1, (Concurrent + NumWorkers - 1) / NumWorkers);
		final int MaxSlots = NumWorkers * Slots;
		if (MaxSlots != Concurrent) {
			Log.warn("ComputeSlotsPerWorker: MaxConcurrent=" + Concurrent + " is not a multiple of NumWorkers=" + NumWorkers
					+ ", so the effective max in-flight downloads is " + MaxSlots + " (" + NumWorkers + " x " + Slots + "), not " + Concurrent);
		}
		return Slots;
	}

	// Charges RemainingBytes to the byte-cheapest worker that still has a free slot. Skipping saturated workers
	// matters: OkHttp would park the call in that dispatcher's queue while another worker sits idle. Weight is
	// floored at 1 (RemainingBytes <= 0 when TotalSize is unknown). WorkerActive is our own counter, not
	// Dispatcher.runningCallsCount(), so slots and bytes update together under this monitor. Guarded by 'this'.
	private void AssignWorker(DownloadEntry Entry, long RemainingBytes) {
		if (Entry.WorkerIndex >= 0) {
			// StartOrQueue's in-flight guard should make this unreachable; release rather than overwrite, since an
			// overwritten charge is never given back and would permanently saturate that worker's slots.
			Log.error("AssignWorker: entry still charged to worker " + Entry.WorkerIndex + ", releasing first | Id=" + Entry.Request.Id);
			ReleaseWorker(Entry);
		}
		int Best = -1;
		for (int i = 0; i < WorkerLoad.length; ++i) {
			if (WorkerActive[i] >= SlotsPerWorker) {
				continue;
			}
			if (Best < 0 || WorkerLoad[i] < WorkerLoad[Best]) {
				Best = i;
			}
		}
		if (Best < 0) {
			// all saturated: it queues wherever it lands, so keep byte-fairness
			Best = 0;
			for (int i = 1; i < WorkerLoad.length; ++i) {
				if (WorkerLoad[i] < WorkerLoad[Best]) {
					Best = i;
				}
			}
			//Log.debug("AssignWorker: all " + WorkerLoad.length + " workers at " + SlotsPerWorker
			//		+ " active slots, queueing on least-loaded worker " + Best + " | Id=" + Entry.Request.Id);
		}
		final long Weight = Math.max(1L, RemainingBytes);
		Entry.WorkerIndex = Best;
		Entry.WorkerWeight = Weight;
		WorkerLoad[Best] += Weight;
		++WorkerActive[Best];
	}

	// Subtracts the weight AssignWorker recorded, not a re-read of TotalSize (which onResponse mutates mid-flight).
	// Idempotent via WorkerIndex. Underflow means a release that was never charged; clamping silently would pin the
	// worker at 0 and make it win every pick from then on, so log it.
	private void ReleaseWorker(DownloadEntry Entry) {
		if (Entry.WorkerIndex >= 0) {
			final int Worker = Entry.WorkerIndex;
			final long NewLoad = WorkerLoad[Worker] - Entry.WorkerWeight;
			if (NewLoad < 0L || WorkerActive[Worker] <= 0) {
				Log.error("ReleaseWorker: load accounting underflow, clamping to 0 | Id=" + Entry.Request.Id
						+ " | Worker=" + Worker + " | Load=" + WorkerLoad[Worker] + " | Weight=" + Entry.WorkerWeight
						+ " | Active=" + WorkerActive[Worker]);
			}
			WorkerLoad[Worker] = Math.max(0L, NewLoad);
			WorkerActive[Worker] = Math.max(0, WorkerActive[Worker] - 1);
			Entry.WorkerIndex = -1;
			Entry.WorkerWeight = 0L;
		}
	}

	private void StartOrQueue(DownloadEntry Entry) {
		//Log.debug("StartOrQueue: Id=" + Entry.Request.Id + " | TotalSize=" + Entry.Request.TotalSize);
		if (Entry.State == EState.COMPLETED) {
			//Log.debug("StartOrQueue: State set to completed for id " + Entry.Request.Id);
			return;
		}
		if (Entry.State == EState.CANCELLED) {
			//Log.debug("StartOrQueue: State set to cancelled for id " + Entry.Request.Id);
			return;
		}
		if (Entry.UserPaused) {
			//Log.debug("StartOrQueue: State set to user-paused for id " + Entry.Request.Id);
			return;
		}
		if (PausedAll.get()) {
			//Log.debug("StartOrQueue: PausedAll set to true, not starting on Id " + Entry.Request.Id);
			return;
		}
		if (Entry.currentCall != null) {
			// A retry scheduled by HandleAttemptFailure can race a Resume that already restarted this entry.
			// Starting again would orphan the outstanding worker charge and put a second writer on the file.
			Log.debug("StartOrQueue: already in flight, not starting again | Id=" + Entry.Request.Id);
			return;
		}
		//Log.debug("StartOrQueue: started work on Id " + Entry.Request.Id);

		try {
			final File file = Entry.Request.TargetFile;
			Files.createDirectories(file.getParentFile().toPath());
			long CurrentLen = (file.exists() && Entry.Request.bResumeIfPossible) ? file.length() : 0L;

			URL NextUrl = new URL(Entry.Request.Urls[Entry.UrlIndex % Entry.Request.Urls.length]);
			Request.Builder rb = new Request.Builder().url(NextUrl);
			if (Entry.Request.Headers != null) {
				for (Map.Entry<String, String> h : Entry.Request.Headers.entrySet()) {
					rb.addHeader(h.getKey(), h.getValue());
				}
			}

			// Ask Akamai edges to surface cache state in response headers (debug builds only).
			if (!GameActivity.IS_SHIPPING_CONFIG && NextUrl.getHost() != null && NextUrl.getHost().endsWith(".akamaized.net")) {
				rb.header("Pragma", "akamai-x-cache-on, akamai-x-cache-remote-on, akamai-x-check-cacheable");
			}

			if (CurrentLen > 0) {
				if (CurrentLen < Entry.Request.TotalSize)
				{
					rb.header("Range", "bytes=" + CurrentLen + "-");
					//Log.debug("StartOrQueue: requesting partial content for id " + Entry.Request.Id + " | Offset " + CurrentLen);
				} else if (CurrentLen == Entry.Request.TotalSize) {
					synchronized(this) {
						if (Entries.remove(Entry.Request.Id) != null)
						{
							Entry.State = EState.COMPLETED;
							Entry.DownloadedSoFar = CurrentLen;
							Entry.Listener.OnStart(Entry.Request.Id, "Completed", System.currentTimeMillis());
							Entry.Listener.OnProgress(Entry.Request.Id, CurrentLen);
							Entry.Listener.OnSuccess(Entry.Request.Id, file);
						}
					}
					CheckIfAllDownloadsCompleted();
					return;
				} else if (Entry.Request.TotalSize > 0) {
					// be on the safe side: delete the file completely if it is bigger than we expected
					Log.error("StartOrQueue: requesting full file because current file size is too big (" + CurrentLen + " > " + Entry.Request.TotalSize + ")");
					CurrentLen = 0;
					DeleteFileIfExists(file);
				}
			}

			Request Request = rb.build();
			Entry.State = EState.RUNNING;
			Entry.bResponseReceived = false;
			Entry.DownloadedSoFar = CurrentLen;

			AssignWorker(Entry, Entry.Request.TotalSize - CurrentLen);

			Call Call = Workers[Entry.WorkerIndex].newCall(Request);
			Entry.currentCall = Call;
			final Object syncRoot = this;
			Call.enqueue(new Callback() {
				@Override public void onFailure(@NonNull Call Call, @NonNull IOException Except) {
					Log.error("onFailure: error: failed to begin downloading | Id=" + Entry.Request.Id + " | Exception=" + Except);
					HandleAttemptFailure(Entry, Call, Except, NextUrl);
				}

				@Override public void onResponse(@NonNull Call Call, @NonNull Response Response) {
					Log.debug("onResponse: begin downloading | Id=" + Entry.Request.Id);

					// Superseded by a newer attempt (pause+resume, retry): that one owns the file and the slot.
					// Close the body or the connection leaks out of the pool.
					synchronized (syncRoot) {
						if (Entry.currentCall != Call) {
							Log.debug("onResponse: ignoring stale response from a superseded call | Id=" + Entry.Request.Id);
							Response.close();
							return;
						}
					}

					Entry.bResponseReceived = true;

					String DebugString = "";
					if (!GameActivity.IS_SHIPPING_CONFIG)
					{
						// Keep in sync with Engine/Source/Runtime/Apple/BackgroundHttpIOS/Private/BackgroundURLSessionHandler.cpp
						String Cache = Response.header("X-Epic-Cache");
						if (Cache == null)
						{
							Cache = Response.header("X-Cache");
						}
						if (Cache == null)
						{
							Cache = Response.header("CF-Cache-Status");
						}

						String Age = Response.header("Age");
						String Via = Response.header("Via");
						String Server = Response.header("Server");
						StringBuilder Builder = new StringBuilder();

						if (Cache != null)
						{
							Builder.append("Cache:").append(Cache);
						}
						else if (Age != null)
						{
							Builder.append("Age:").append(Age);
						}
						else if (Via != null)
						{
							Builder.append("Via:").append(Via);
						}
						else if (Server != null)
						{
							Builder.append("Srv:").append(Server);
						}
						else
						{
							Builder.append("NoCacheHdr");
						}
						DebugString = Builder.toString();
					}
					Entry.Listener.OnStart(Entry.Request.Id, DebugString, System.currentTimeMillis());

					try (Response response = Response) {
						Log.debug("onResponse: protocol=" + response.protocol() + " | Id=" + Entry.Request.Id);
						int Code = response.code();
						if (!response.isSuccessful()) {
							Log.error("onResponse: error: not successful | Id=" + Entry.Request.Id + " | Code=" + Code);
							HandleAttemptFailure(Entry, Call,
									new IOException("HTTP " + Code + " " + response.message()),
									NextUrl);
							return;
						}

						long ContentLen = response.body() != null 
							? response.body().contentLength() 
							: Entry.Request.TotalSize;
						boolean bIsPartial = Code == 206; // Partial Content means server honored Range
						boolean bShouldAppend = bIsPartial && Entry.Request.bResumeIfPossible && file.exists();
						if (!bShouldAppend) {
							// always remove the file if we're not appending
							DeleteFileIfExists(file);

							// but if this is partial content, fail the request, otherwise we'd be putting a half-finished file on disk
							if (bIsPartial) {
								Log.error("onResponse: error: received partial content, but not able to append, cannot put half file on disk");
								HandleAttemptFailure(Entry, Call,
										new IOException("HTTP " + Code + " " + response.message()),
										NextUrl);
								return;
							}
						}

						// check if the total matches what we expect
						long FileOnDiskLen;
						long TotalContentLen;
						if (bShouldAppend) {
							FileOnDiskLen = file.length();
							TotalContentLen = ContentLen >= 0 ? FileOnDiskLen + ContentLen : ContentLen;
						} else {
							FileOnDiskLen = 0;
							TotalContentLen = ContentLen;
						}
						if (TotalContentLen != Entry.Request.TotalSize && Entry.Request.TotalSize > 0) {
							Log.error("onResponse: error: content length mismatch: TotalContentLen="+TotalContentLen+" != TotalExpectedSize="+Entry.Request.TotalSize+" | ContentLen="+ContentLen+" | FileOnDiskLen=" + FileOnDiskLen);
							HandleAttemptFailure(Entry, Call,
									new IOException("HTTP " + Code + " " + response.message()),
									NextUrl);
							return;
						}
						if (TotalContentLen > 0) {
							Entry.Request.TotalSize = TotalContentLen;
						}

						// all is good, start downloading
						try (BufferedSource Source = Objects.requireNonNull(response.body()).source();
							 FileChannel Channel = FileChannel.open(file.toPath(), StandardOpenOption.CREATE, StandardOpenOption.WRITE)) {

							long WritePos = FileOnDiskLen;
							if (!bShouldAppend) {
								Channel.truncate(0L);
							}

							while (!Source.exhausted()) {
								long NumBytesRead = Channel.transferFrom(Source, WritePos, 64 * 1024);

								WritePos += NumBytesRead;
								Entry.DownloadedSoFar = WritePos;
								Entry.Listener.OnProgress(Entry.Request.Id, WritePos);
							}
						}
					} catch (Throwable Error) {
						HandleAttemptFailure(Entry, Call, Error, NextUrl);
						return;
					}

					Log.debug("onResponse: download completed | Id=" + Entry.Request.Id);
					synchronized(syncRoot) {
						// Re-check: can be superseded mid-stream, and removing the Id here would fire OnSuccess
						// for the attempt that is still in flight.
						if (Entry.currentCall != Call) {
							Log.debug("onResponse: completed transfer was superseded, discarding result | Id=" + Entry.Request.Id);
							return;
						}
						if (Entries.remove(Entry.Request.Id) != null)
						{
							Entry.State = EState.COMPLETED;
							Entry.currentCall = null;
							Entry.Listener.OnSuccess(Entry.Request.Id, file);
						}
						ReleaseWorker(Entry);
					}
					CheckIfAllDownloadsCompleted();
				}
			});

		} catch (Throwable t) {
			// no Call yet, so nothing to match against
			HandleAttemptFailure(Entry, null, t, null);
		}
	}

	// ForCall is the attempt this failure belongs to (null if none existed yet). Cancelled calls still deliver
	// callbacks; a stale one would clobber the live Call, release its weight, and start a second writer on the file.
	private synchronized void HandleAttemptFailure(@NonNull DownloadEntry Entry, @Nullable Call ForCall, @NonNull Throwable Error, URL LastUrl) {
		//Log.debug("HandleAttemptFailure: Id=" + Entry.Request.Id);
		if (ForCall != null && Entry.currentCall != ForCall) {
			Log.debug("HandleAttemptFailure: ignoring stale failure from a superseded call | Id=" + Entry.Request.Id);
			return;
		}
		Entry.currentCall = null;
		ReleaseWorker(Entry);
		if (Entry.UserPaused || PausedAll.get()) {
			//Log.debug("HandleAttemptFailure: Id=" + Entry.Request.Id + " | User parked or PausedAll true, parking");
			Entry.State = EState.PAUSED;
			Entry.Listener.OnPaused(Entry.Request.Id);
			CheckIfAllDownloadsCompleted();
			return;
		}

		int Attempt = ++Entry.Attempts;
		Entry.UrlIndex = (Entry.UrlIndex + 1) % Entry.Request.Urls.length;

		final boolean bHaveRetriesRemaining = Attempt <= Entry.Request.MaxRetries;
		if (bHaveRetriesRemaining) {
			//Log.debug("HandleAttemptFailure: Id=" + Entry.Request.Id + " | trying next URL");
			schedule(() -> { synchronized(this) { StartOrQueue(Entry); } }, 1000L);
		} else {
			//Log.debug("HandleAttemptFailure: Id=" + Entry.Request.Id + " | out of retries: failing download");

			if (Entries.remove(Entry.Request.Id) != null)
			{
				Entry.State = EState.FAILED;
				Entry.Listener.OnError(Entry.Request.Id, Error, LastUrl);
			}
			CheckIfAllDownloadsCompleted();
		}
	}

	private synchronized void CheckIfAllDownloadsCompleted() {
		Log.debug("CheckIfAllDownloadsCompleted: Entries.size()=" + Entries.size());
		if (!bAllowCheckIfAllDownloadsCompleted) {
			return;
		}
		if (!Entries.isEmpty()) {
			return;
		}
		//Log.debug("CheckIfAllDownloadsCompleted: done, firing onAllCompleted");
		AsyncDownloaderListener Listener = DownloaderListener;
		if (Listener != null) {
			Log.debug("CheckIfAllDownloadsCompleted: firing listener");
			Listener.OnAllCompleted();
		} else {
			//Log.debug("CheckIfAllDownloadsCompleted: no listener set!");
		}
	}

	private static final ScheduledExecutorService Scheduler = Executors.newSingleThreadScheduledExecutor(r -> {
		Thread thread = new Thread(r, "AsyncDownloaderRetryThread");
		thread.setDaemon(true);
		return thread;
	});

	private static void schedule(Runnable RunMe, long DelayMs) {
		Scheduler.schedule(RunMe, DelayMs, TimeUnit.MILLISECONDS);
	}

	private enum EState { PENDING, RUNNING, PAUSED, COMPLETED, FAILED, CANCELLED }

	private final OkHttpClient[] Workers;		// one ConnectionPool each, so same-host HTTP/2 transfers don't coalesce onto a single connection
	private final long[] WorkerLoad;			// in-flight bytes per worker
	private final int[] WorkerActive;			// in-flight calls per worker
	private int SlotsPerWorker;					// max concurrent calls per worker
	private final ConcurrentHashMap<String, DownloadEntry> Entries = new ConcurrentHashMap<>();
	private final AtomicBoolean PausedAll = new AtomicBoolean(false);								// if this is set, all new downloads will ALSO be paused!
	private volatile @Nullable AsyncDownloaderListener DownloaderListener;
	private Logger Log = new Logger("UE", "AsyncDownloader");
	private boolean bAllowCheckIfAllDownloadsCompleted = true;

	private static final class DownloadEntry {
		final AsyncDownloadRequest Request;
		volatile AsyncDownloadRequestListener Listener;
		volatile EState State = EState.PENDING;
		volatile @Nullable Call currentCall;
		volatile int Attempts = 0;				// total attempts across all URLs
		volatile int UrlIndex = 0;				// which URL we'll try next
		volatile int WorkerIndex = -1;			// worker this download is assigned to; -1 == unassigned
		volatile long WorkerWeight = 0L;		// bytes charged to WorkerIndex; released verbatim
		volatile long DownloadedSoFar = 0L;		// tracked for progress (file length + session)
		volatile boolean bResponseReceived = false; // true once HTTP response headers are received (real connection)
		volatile boolean UserPaused = false;	// true if pause(Id) was requested
		volatile boolean Cancelled = false;

		DownloadEntry(AsyncDownloadRequest Request, AsyncDownloadRequestListener Listener) {
			this.Request = Request;
			this.Listener = Listener;
		}
	}

}

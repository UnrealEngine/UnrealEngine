// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

package com.epicgames.unreal.download.asyncdownloader;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import okhttp3.*;
import okio.BufferedSource;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.net.URL;
import java.nio.ByteBuffer;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.StandardOpenOption;
import java.time.Duration;
import java.util.*;
import java.util.concurrent.*;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicLong;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import java.util.zip.CRC32;

import com.epicgames.unreal.GameActivity;
import com.epicgames.unreal.Logger;

public class AsyncDownloader {

	// ---------------------------------------------------------------------------------------------------------------------
	// public interface
	// ---------------------------------------------------------------------------------------------------------------------	
	
	// Spreads M (MaxConcurrent) downloads over N (NumHttp2Connections) client pools; OkHttp coalesces same-host
	// HTTP/2 onto one connection, so separate pools are what allow N of them at ~M/N streams each. N is a target,
	// not a guarantee: a pool opens more if Urls failover spans hosts, or if HTTP/1.1 gets negotiated (one
	// connection per call). HTTP/1.1-only uses a single worker, as before.
	// Partial files are checkpointed (flushed, then the flushed offset recorded in a sidecar) so a resume after an unclean
	// shutdown never builds on lost data. See CheckpointScheduler:
	//   DurableSyncIntervalMB      minimum MB between a download's checkpoints; 0 disables (resume from file length)
	//   CheckpointSlotMs           at most one checkpoint per slot across all downloads; 0 = no slot
	//   CheckpointCeilingMB        checkpoint regardless of the slot once this much is unflushed
	public AsyncDownloader(boolean AllowHTTP2, int MaxConcurrent, int NumHttp2Connections, int CallTimeoutMinutes,
			int DurableSyncIntervalMB, int CheckpointSlotMs, int CheckpointCeilingMB) {
		Log.debug("AsyncDownloader config: AllowHTTP2=" + AllowHTTP2 + " | MaxConcurrent=" + MaxConcurrent + " | NumHttp2Connections=" + NumHttp2Connections + " | CallTimeoutMinutes=" + CallTimeoutMinutes
			+ " | DurableSyncIntervalMB=" + DurableSyncIntervalMB + " | CheckpointSlotMs=" + CheckpointSlotMs + " | CheckpointCeilingMB=" + CheckpointCeilingMB);
		this.DurableSyncInterval = Math.max(0, DurableSyncIntervalMB) * MB;
		this.Checkpoints = new CheckpointScheduler(DurableSyncInterval, Math.max(0, CheckpointCeilingMB) * MB, Math.max(0, CheckpointSlotMs));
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
		if (userPaused)
		{
			Entry.UserPaused = true;
		}
		if (Entry.State == EState.PAUSED || Entry.bFinishing) {	// bFinishing: complete on disk, final flush running; nothing to pause
			//Log.debug("Pause: Id=" + Id + " is already paused, ignoring call");
			return;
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

	// Drops the global pause without restarting anything, for a Task that is going away.
	public synchronized void ClearPausedAll() {
		PausedAll.set(false);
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

	// OnSuccess renames the partial file into place; once it is gone its record is dead. If the rename failed the file keeps
	// its record so a later attempt can pick it up.
	private static void DeleteResumeRecordIfHandedOver(File file) {
		if (!file.exists()) {
			ResumeRecord.Delete(file);
			LengthTrustedThisProcess.remove(file.getAbsolutePath());
		}
	}

	// FetchManager calls this when the destination already exists: a partial file and record left beside it (crash after the
	// rename, or a failed rename) are dead. Called under the downloader monitor, so it does not take the record lock (a
	// record write ends in a flush); a stray sidecar left by a racing writer is cleaned up on the next request.
	public static void DiscardPartial(File file) {
		//noinspection ResultOfMethodCallIgnored
		file.delete();
		ResumeRecord.Delete(file);
		if (!file.exists()) {
			LengthTrustedThisProcess.remove(file.getAbsolutePath());
		}
	}

	// The file is already complete on disk (and flushed, if durable): hand it over without downloading. Caller holds the monitor.
	private void CompleteFromDisk(DownloadEntry Entry, File file, long Length) {
		if (Entries.remove(Entry.Request.Id) != null)
		{
			Entry.State = EState.COMPLETED;
			Entry.DownloadedSoFar = Length;
			Entry.Listener.OnStart(Entry.Request.Id, "Completed", System.currentTimeMillis());
			Entry.Listener.OnProgress(Entry.Request.Id, Length);
			Entry.Listener.OnSuccess(Entry.Request.Id, file);
			DeleteResumeRecordIfHandedOver(file);
		}
	}

	// Advances the record for checkpoints and completion; callers hold the record lock. Fails the attempt (so the retry
	// starts fresh) if the partial file was deleted underneath the writer, or replaced by a shorter one, rather than record
	// an offset the file no longer holds.
	private void WriteRecordIfPartialExists(File file, long DurableOffset, long TotalSize, @Nullable String ETag) throws IOException {
		if (!file.exists()) {
			Log.warn("onResponse: partial file was deleted during the download, retrying from scratch | File=" + file);
			throw new IOException("partial file was deleted during the download");
		}
		final long Length = file.length();
		if (Length < DurableOffset) {
			Log.warn("onResponse: partial file was replaced during the download (" + Length + " < " + DurableOffset + "), retrying from scratch | File=" + file);
			throw new IOException("partial file was replaced during the download");
		}
		ResumeRecord.Write(file, DurableOffset, TotalSize, ETag);
	}

	// Strong: non-empty, no W/ prefix (quotes not required; some servers omit them), printable ASCII (OkHttp rejects
	// anything else in If-Range). Only a strong ETag lets a partial file be resumed.
	private static boolean IsStrongETag(@Nullable String ETag) {
		if (ETag == null || ETag.isEmpty() || ETag.startsWith("W/") || ETag.startsWith("w/")) {
			return false;
		}
		for (int i = 0; i < ETag.length(); ++i) {
			final char c = ETag.charAt(i);
			if (c <= 0x20 || c >= 0x7F) {
				return false;
			}
		}
		return true;
	}

	// Decides when a download checkpoints (flush, then record). Only spreads the cost of flushing; correctness never depends
	// on it, since the record only describes flushed data:
	//   - nothing below MinBytes unflushed;
	//   - at CeilingBytes unflushed, checkpoint regardless (bounds one flush's stall and the data re-downloaded on restart);
	//   - otherwise at most one checkpoint per slot across all downloads. While a slot is fresh only the download with the
	//     most unflushed data may take it; after half a slot any eligible one may (that download may be stalled).
	private static final class CheckpointScheduler {
		private final long MinBytes;
		private final long CeilingBytes;
		private final long SlotNs;
		private final AtomicLong NextSlotNs = new AtomicLong(System.nanoTime());
		private final Set<AtomicLong> Backlogs = ConcurrentHashMap.newKeySet();	// one per active writer: its unflushed bytes

		CheckpointScheduler(long MinBytes, long CeilingBytes, long SlotMs) {
			this.MinBytes = Math.max(1L, MinBytes);
			this.CeilingBytes = Math.max(this.MinBytes, CeilingBytes);
			this.SlotNs = SlotMs * 1000000L;
		}

		AtomicLong Register() {
			AtomicLong Backlog = new AtomicLong();
			Backlogs.add(Backlog);
			return Backlog;
		}

		void Unregister(AtomicLong Backlog) {
			Backlogs.remove(Backlog);
		}

		boolean ShouldCheckpoint(AtomicLong Mine, long Unflushed) {
			Mine.set(Unflushed);
			if (Unflushed < MinBytes) {
				return false;
			}
			if (Unflushed >= CeilingBytes || SlotNs <= 0) {
				return true;
			}
			final long Now = System.nanoTime();
			final long Next = NextSlotNs.get();
			if (Now - Next < 0) {
				return false;
			}
			if (Now - Next < SlotNs / 2) {
				for (AtomicLong Other : Backlogs) {
					if (Other.get() > Unflushed) {
						return false;
					}
				}
			}
			return NextSlotNs.compareAndSet(Next, Now + SlotNs);	// exactly one taker per slot
		}
	}

	// Sidecar recording how much of a partial download is known to be on storage, and the ETag those bytes came from. It
	// never claims more than the partial file durably holds: advanced only after a flush, reset (durably) before the file
	// is rewritten from the start. A lagging record only costs a re-download. Fixed-size, overwritten in place and flushed,
	// with a CRC so a torn or zero-filled record reads as "no record".
	private static final class ResumeRecord {
		final long DurableOffset;
		final long TotalSize;
		final @Nullable String ETag;

		private static final int MAGIC = 0x55454452;		// "UEDR"
		private static final int VERSION = 1;
		private static final int SIZE = 512;
		private static final int CRC_OFFSET = SIZE - 4;
		private static final int ETAG_OFFSET = 26;
		private static final int MAX_ETAG_BYTES = CRC_OFFSET - ETAG_OFFSET;

		private ResumeRecord(long DurableOffset, long TotalSize, @Nullable String ETag) {
			this.DurableOffset = DurableOffset;
			this.TotalSize = TotalSize;
			this.ETag = ETag;
		}

		static File SidecarFor(File file) {
			return new File(file.getPath() + ".resume");
		}

		// null if missing, short, or failing the magic/version/CRC checks.
		static @Nullable ResumeRecord Read(File file) {
			final File Sidecar = SidecarFor(file);
			if (!Sidecar.exists()) {
				return null;
			}
			try (FileChannel Channel = FileChannel.open(Sidecar.toPath(), StandardOpenOption.READ)) {
				ByteBuffer Buffer = ByteBuffer.allocate(SIZE);
				while (Buffer.hasRemaining() && Channel.read(Buffer) > 0) {
				}
				if (Buffer.hasRemaining()) {
					return null;
				}
				CRC32 Crc = new CRC32();
				Crc.update(Buffer.array(), 0, CRC_OFFSET);
				if (Buffer.getInt(0) != MAGIC || Buffer.getInt(4) != VERSION || Buffer.getInt(CRC_OFFSET) != (int)Crc.getValue()) {
					return null;
				}
				final long DurableOffset = Buffer.getLong(8);
				final long TotalSize = Buffer.getLong(16);
				final int ETagLength = Buffer.getShort(24);
				if (DurableOffset < 0 || ETagLength < 0 || ETagLength > MAX_ETAG_BYTES) {
					return null;
				}
				final String ETag = ETagLength > 0 ? new String(Buffer.array(), ETAG_OFFSET, ETagLength, StandardCharsets.UTF_8) : null;
				return new ResumeRecord(DurableOffset, TotalSize, ETag);
			} catch (IOException e) {
				return null;
			}
		}

		// Durable when this returns. Callers hold LockFor(file) and have just confirmed their call is still current.
		static void Write(File file, long DurableOffset, long TotalSize, @Nullable String ETag) throws IOException {
			final File Sidecar = SidecarFor(file);
			byte[] ETagBytes = ETag != null ? ETag.getBytes(StandardCharsets.UTF_8) : new byte[0];
			if (ETagBytes.length > MAX_ETAG_BYTES) {
				ETagBytes = new byte[0];	// absurdly long validator: record none rather than a truncated one (not resumable)
			}
			ByteBuffer Buffer = ByteBuffer.allocate(SIZE);
			Buffer.putInt(0, MAGIC);
			Buffer.putInt(4, VERSION);
			Buffer.putLong(8, DurableOffset);
			Buffer.putLong(16, TotalSize);
			Buffer.putShort(24, (short)ETagBytes.length);
			System.arraycopy(ETagBytes, 0, Buffer.array(), ETAG_OFFSET, ETagBytes.length);
			CRC32 Crc = new CRC32();
			Crc.update(Buffer.array(), 0, CRC_OFFSET);
			Buffer.putInt(CRC_OFFSET, (int)Crc.getValue());

			// The directory entry of a newly created sidecar is deliberately not flushed (that can force a filesystem-wide
			// checkpoint on f2fs). If it is lost the partial file has no record and restarts from zero, which is safe.
			try (FileChannel Channel = FileChannel.open(Sidecar.toPath(), StandardOpenOption.CREATE, StandardOpenOption.WRITE)) {
				while (Buffer.hasRemaining()) {
					Channel.write(Buffer, Buffer.position());
				}
				Channel.force(false);
			}
		}

		static void Delete(File file) {
			//noinspection ResultOfMethodCallIgnored
			SidecarFor(file).delete();
		}

		// Serialises record updates for one partial file without holding the downloader monitor across the flush. Keyed by
		// path (retries create new entries for the same file) into a fixed set of locks: bounded memory, and files that
		// share a lock only take turns.
		static Object LockFor(File file) {
			return Locks[(file.getAbsolutePath().hashCode() & 0x7FFFFFFF) % Locks.length];
		}

		private static final Object[] Locks = new Object[64];
		static {
			for (int i = 0; i < Locks.length; ++i) {
				Locks[i] = new Object();
			}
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
		if (Entry.State == EState.COMPLETED || Entry.bFinishing) {	// bFinishing: complete on disk, final flush running on FinishExecutor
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
			// Park it: ResumeAll only restarts PAUSED entries.
			if (Entry.State != EState.PAUSED) {
				Entry.State = EState.PAUSED;
				Entry.Listener.OnPaused(Entry.Request.Id);
			}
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
			final String FilePath = file.getAbsolutePath();
			// With an unknown size no Range is sent, so ignore the bytes on disk (a 206 must not pass as an answer to nothing).
			long CurrentLen = (file.exists() && Entry.Request.bResumeIfPossible && Entry.Request.TotalSize > 0) ? file.length() : 0L;
			final boolean bDurable = DurableSyncInterval > 0;
			ResumeRecord Record = bDurable ? ResumeRecord.Read(file) : null;
			if (Record != null && Entry.Request.TotalSize > 0 && Record.TotalSize != Entry.Request.TotalSize) {
				Log.warn("StartOrQueue: ignoring resume record for a different size (" + Record.TotalSize + " != " + Entry.Request.TotalSize + ") | Id=" + Entry.Request.Id);
				Record = null;
			}
			if (Entry.bRestartFromScratch && CurrentLen > 0) {
				// The previous attempt got a 206 that did not match the bytes on disk: ask for the whole file, sidestepping a
				// server or proxy that mishandles ranges.
				CurrentLen = 0L;
			} else if (CurrentLen > 0 && CurrentLen <= Entry.Request.TotalSize && bDurable && !LengthTrustedThisProcess.contains(FilePath)) {
				// Cold resume: the file predates this process, so an unclean shutdown may have kept its length but lost its newest
				// data (zeros). Only the recorded durable offset is trustworthy. Done under the monitor so the entry keeps its
				// queue position; the truncate happens once per file per process.
				long RecordedLen = Record != null ? Record.DurableOffset : 0L;
				if (RecordedLen > CurrentLen) {
					// Flushed data went missing, so none of the file is trustworthy: start over (keeping CurrentLen would leave
					// the record over-claiming).
					Log.error("StartOrQueue: partial file is shorter than its recorded durable offset (" + CurrentLen + " < " + RecordedLen + "), restarting from scratch | Id=" + Entry.Request.Id);
					RecordedLen = 0L;
				}
				final long KeepLen = Math.min(CurrentLen, RecordedLen);
				Log.debug("StartOrQueue: cold resume, discarding " + (CurrentLen - KeepLen) + " bytes of " + CurrentLen + " | Id=" + Entry.Request.Id);
				try (FileChannel Channel = FileChannel.open(file.toPath(), StandardOpenOption.WRITE)) {
					Channel.truncate(KeepLen);	// onResponse checks the length matches the Range offset
				}
				// From here the length is trustworthy for this process.
				LengthTrustedThisProcess.add(FilePath);
				CurrentLen = KeepLen;
			}
			if (bDurable && CurrentLen > 0 && Record == null) {
				// No usable record, so nothing says which representation these bytes came from: ask for the whole file.
				Log.debug("StartOrQueue: no usable resume record, ignoring " + CurrentLen + " bytes on disk | Id=" + Entry.Request.Id);
				CurrentLen = 0L;
			} else if (bDurable && CurrentLen > 0 && CurrentLen < Entry.Request.TotalSize && !IsStrongETag(Record.ETag)) {
				// Only a strong ETag proves a 206 continues the same bytes.
				Log.debug("StartOrQueue: resume record has no strong ETag, ignoring " + CurrentLen + " bytes on disk | Id=" + Entry.Request.Id);
				CurrentLen = 0L;
			}
			// Representation the bytes on disk came from; resumes are only accepted against it.
			final String ResumeETag = (CurrentLen > 0 && Record != null) ? Record.ETag : null;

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
					// If-Range makes a server answer 200 if the representation changed; some CDNs answer 206 regardless, so
					// onResponse also compares the 206's ETag. Quoted tags only: nginx and Apache read an unquoted one as a date.
					if (IsStrongETag(ResumeETag) && ResumeETag.startsWith("\"")) {
						rb.header("If-Range", ResumeETag);
					}
					//Log.debug("StartOrQueue: requesting partial content for id " + Entry.Request.Id + " | Offset " + CurrentLen);
				} else if (CurrentLen == Entry.Request.TotalSize) {
					// Flush before the file is handed over and renamed. The flush runs on FinishExecutor so the downloader
					// monitor is not held; bFinishing meanwhile keeps the entry from being started or paused.
					if (bDurable) {
						Entry.bFinishing = true;
						final long FinalLen = CurrentLen;
						try {
							FinishExecutor.execute(() -> {
								Throwable FlushError = null;
								try (FileChannel Channel = FileChannel.open(file.toPath(), StandardOpenOption.WRITE)) {
									Channel.force(false);
								} catch (Throwable e) {
									// Must not escape: bFinishing would stay set.
									FlushError = e;
								}
								synchronized (AsyncDownloader.this) {
									Entry.bFinishing = false;
									if (Entries.get(Entry.Request.Id) != Entry) {
										return;	// cancelled or retried meanwhile; a retry's new entry finishes on its own
									}
									if (FlushError != null) {
										HandleAttemptFailure(Entry, null, FlushError, null);
										return;
									}
									CompleteFromDisk(Entry, file, FinalLen);
								}
								CheckIfAllDownloadsCompleted();
							});
						} catch (Throwable t) {
							Entry.bFinishing = false;	// never scheduled (e.g. rejected after shutdown)
							throw t;
						}
						return;
					}
					synchronized(this) {
						CompleteFromDisk(Entry, file, CurrentLen);
					}
					CheckIfAllDownloadsCompleted();
					return;
				} else if (Entry.Request.TotalSize > 0) {
					// Bigger than expected: request the whole file (truncated in place on the full response, not deleted).
					Log.error("StartOrQueue: requesting full file because current file size is too big (" + CurrentLen + " > " + Entry.Request.TotalSize + ")");
					CurrentLen = 0;
				}
			}
			// The offset the Range header asked for (0 = whole file); onResponse checks the server and file still agree with it.
			final long RequestedOffset = CurrentLen;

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
						if (Code == 416) {
							// The Range itself is rejected (the server's object is shorter than our partial): request the whole file next.
							FailAttemptAndRestart(Entry, Call, NextUrl, "HTTP 416, range not satisfiable");
							return;
						}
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

						// A 206 is only usable if it is exactly the range we asked for. Rejected before anything is written; the next
						// attempt requests the whole file.
						if (bIsPartial) {
							if (RequestedOffset <= 0 || !Entry.Request.bResumeIfPossible) {
								FailAttemptAndRestart(Entry, Call, NextUrl, "HTTP 206 without a requested range");
								return;
							}
							final long[] ContentRange = ParseContentRange(response.header("Content-Range"));
							if (ContentRange == null) {
								FailAttemptAndRestart(Entry, Call, NextUrl, "HTTP 206 with missing or malformed Content-Range '" + response.header("Content-Range") + "'");
								return;
							}
							final long RangeStart = ContentRange[0];
							final long RangeEnd = ContentRange[1];
							final long RangeTotal = ContentRange[2];
							if (RangeStart != RequestedOffset) {
								FailAttemptAndRestart(Entry, Call, NextUrl, "Content-Range starts at " + RangeStart + " but " + RequestedOffset + " was requested");
								return;
							}
							if (RangeTotal >= 0 && Entry.Request.TotalSize > 0 && RangeTotal != Entry.Request.TotalSize) {
								FailAttemptAndRestart(Entry, Call, NextUrl, "Content-Range total " + RangeTotal + " != TotalExpectedSize " + Entry.Request.TotalSize);
								return;
							}
							if (ContentLen >= 0 && (RangeEnd - RangeStart + 1) != ContentLen) {
								FailAttemptAndRestart(Entry, Call, NextUrl, "Content-Range covers " + (RangeEnd - RangeStart + 1) + " bytes but Content-Length is " + ContentLen);
								return;
							}
							// A different representation than the one on disk must not be appended to it. ResumeETag is strong whenever
							// set here (see StartOrQueue), so plain equality is the strong comparison (RFC 9110 8.8.3.2).
							final String ResponseETag = response.header("ETag");
							if (ResumeETag != null && ResponseETag != null && !ResumeETag.equals(ResponseETag)) {
								FailAttemptAndRestart(Entry, Call, NextUrl, "ETag changed from " + ResumeETag + " to " + ResponseETag + " on a partial response");
								return;
							}
						}
						// Representation recorded for the bytes this attempt writes.
						final String RecordETag = bIsPartial ? ResumeETag : response.header("ETag");

						// check if the total matches what we expect
						final long FileOnDiskLen = bIsPartial ? RequestedOffset : 0L;
						final long TotalContentLen = bIsPartial
							? (ContentLen >= 0 ? FileOnDiskLen + ContentLen : ContentLen)
							: ContentLen;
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

							// Pause/Retry/Cancel swap currentCall under this monitor, so a call still live here knows no newer attempt
							// has measured or opened the file, and a superseded call never truncates a file a live call is writing.
							// Truncate in place rather than delete: deleting swaps the inode under any writer still holding the old one.
							long WritePos;
							synchronized (syncRoot) {
								if (Entry.currentCall != Call) {
									return;
								}
								if (bIsPartial) {
									final long ActualLen = Channel.size();
									if (ActualLen != RequestedOffset) {
										// The file changed since the Range request (usually a superseded writer's last chunk). Its bytes are
										// still good, so retry (StartOrQueue re-measures) rather than discard the partial.
										Log.error("onResponse: error: partial file is " + ActualLen + " bytes but the range was requested from " + RequestedOffset + " | Id=" + Entry.Request.Id);
										HandleAttemptFailure(Entry, Call, new IOException("resume base changed during request"), NextUrl);
										return;
									}
									WritePos = ActualLen;
								} else {
									Channel.truncate(0L);
									WritePos = 0L;
								}
								Entry.bRestartFromScratch = false;
								LengthTrustedThisProcess.add(FilePath);
							}

							// Rewriting from the start: the old record must be durably reset before the first new byte is written, or a
							// crash could leave it vouching for unflushed data. Truncate first, so until the reset lands a newer attempt
							// sees an empty file and asks for the whole thing. Runs outside the downloader monitor (the write ends in
							// a flush). A call superseded after the truncate leaves the old record, which is safe for an empty file.
							if (!bIsPartial) {
								synchronized (ResumeRecord.LockFor(file)) {
									if (Entry.currentCall != Call) {
										return;
									}
									if (DurableSyncInterval > 0) {
										ResumeRecord.Write(file, 0L, Entry.Request.TotalSize, RecordETag);
									} else {
										ResumeRecord.Delete(file);
									}
								}
							}

							// Checkpoints: flush the partial file, then record the flushed offset. CheckpointScheduler decides when.
							long LastCheckpointPos = WritePos;
							final AtomicLong Backlog = Checkpoints.Register();
							try {
							while (!Source.exhausted()) {
								// Stop as soon as a newer attempt owns the file.
								if (Entry.currentCall != Call) {
									return;
								}

								long NumBytesRead = Channel.transferFrom(Source, WritePos, 64 * 1024);
								if (NumBytesRead <= 0) {
									// transferFrom writes nothing past the end of the file, so it was shortened underneath us: fail, don't spin.
									throw new IOException("no bytes transferred at offset " + WritePos + ", file size " + Channel.size());
								}

								WritePos += NumBytesRead;
								Entry.DownloadedSoFar = WritePos;
								Entry.Listener.OnProgress(Entry.Request.Id, WritePos);

								if (DurableSyncInterval > 0 && Checkpoints.ShouldCheckpoint(Backlog, WritePos - LastCheckpointPos)) {
									Channel.force(false);
									// A superseded call must not advance a record a newer attempt may have reset (the reset takes this lock).
									synchronized (ResumeRecord.LockFor(file)) {
										if (Entry.currentCall != Call) {
											return;
										}
										WriteRecordIfPartialExists(file, WritePos, Entry.Request.TotalSize, RecordETag);
									}
									LastCheckpointPos = WritePos;
									Backlog.set(0L);
								}
							}
							} finally {
								// Finished, failed, superseded or cancelled: stop competing for checkpoint slots.
								Checkpoints.Unregister(Backlog);
							}

							// The body can end before Content-Length or run past it (OkHttp may not enforce it on HTTP/2): fail the attempt
							// rather than hand over a file of the wrong size.
							if (Entry.Request.TotalSize > 0 && WritePos != Entry.Request.TotalSize) {
								throw new IOException("body ended at " + WritePos + " of " + Entry.Request.TotalSize);
							}

							// Data must be on storage before the rename. The record then says the whole file is durable, so a rename
							// lost to a crash costs no re-download.
							if (DurableSyncInterval > 0) {
								Channel.force(false);
								synchronized (ResumeRecord.LockFor(file)) {
									if (Entry.currentCall != Call) {
										Log.debug("onResponse: completed transfer was superseded before the final record write, discarding result | Id=" + Entry.Request.Id);
										return;
									}
									WriteRecordIfPartialExists(file, WritePos, Entry.Request.TotalSize, RecordETag);
								}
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
							DeleteResumeRecordIfHandedOver(file);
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

	// For a 206 that is not the range we asked for: flag the entry to request the whole file next time, then fail the
	// attempt. Same staleness rule as HandleAttemptFailure.
	private synchronized void FailAttemptAndRestart(@NonNull DownloadEntry Entry, @Nullable Call ForCall, URL LastUrl, @NonNull String Reason) {
		Log.error("onResponse: error: " + Reason + " | Id=" + Entry.Request.Id);
		if (ForCall != null && Entry.currentCall != ForCall) {
			return;
		}
		Entry.bRestartFromScratch = true;
		HandleAttemptFailure(Entry, ForCall, new IOException(Reason), LastUrl);
	}

	// "bytes <start>-<end>/<total>" (total may be "*"). Returns {start, end, total} (total -1 if unknown), or null if invalid.
	private static long[] ParseContentRange(@Nullable String Header) {
		if (Header == null) {
			return null;
		}
		Matcher Match = ContentRangePattern.matcher(Header.trim());
		if (!Match.matches()) {
			return null;
		}
		try {
			final long Start = Long.parseLong(Match.group(1));
			final long End = Long.parseLong(Match.group(2));
			final long Total = Match.group(3).equals("*") ? -1L : Long.parseLong(Match.group(3));
			if (End < Start || (Total >= 0 && End >= Total)) {
				return null;
			}
			return new long[] { Start, End, Total };
		} catch (NumberFormatException e) {
			return null;
		}
	}

	private static final Pattern ContentRangePattern = Pattern.compile("^bytes\\s+(\\d+)-(\\d+)/(\\d+|\\*)$", Pattern.CASE_INSENSITIVE);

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

	// Final flushes of files found complete on disk, off the downloader monitor and the retry thread.
	private static final ExecutorService FinishExecutor = Executors.newSingleThreadExecutor(r -> {
		Thread thread = new Thread(r, "AsyncDownloaderFinishThread");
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

	private static final long MB = 1024L * 1024L;
	private final long DurableSyncInterval;		// checkpoint partial files after at least this many bytes; 0 = never
	private final CheckpointScheduler Checkpoints;

	// Partial files this process has written or already rolled back: their length can be trusted on resume. Any other
	// partial may have lost its tail to an unclean shutdown. Static so it survives AsyncDownloader re-creation.
	private static final Set<String> LengthTrustedThisProcess = ConcurrentHashMap.newKeySet();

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
		volatile boolean bRestartFromScratch = false; // a 206 did not match the requested range; next attempt requests the whole file
		volatile boolean bFinishing = false;	// complete on disk; final flush running on FinishExecutor before hand-over

		DownloadEntry(AsyncDownloadRequest Request, AsyncDownloadRequestListener Listener) {
			this.Request = Request;
			this.Listener = Listener;
		}
	}

}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.IO;
using System.IO.Hashing;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Common.Implementation;
using Microsoft.Extensions.Hosting;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace Jupiter.DataStore;

/// <summary>Restart-selected local storage for immutable Block payloads.</summary>
public sealed class BlockPayloadPagingSettings
{
	public bool Enabled { get; set; }
	/// <summary>Use FIFO direct grants for shared payload reads, including replay reads; requires restart.</summary>
	public bool UseFifoAdmission { get; set; }
	public string RootDir { get; set; } = "";
	/// <summary>Optional per-process serving-file limit in bytes; zero allows unlimited growth.</summary>
	public long MaxDiskBytes { get; set; }
	public long MaxResidentBytes { get; set; } = 8L * 1024 * 1024 * 1024;
	public TimeSpan IdleThreshold { get; set; } = TimeSpan.FromHours(24);
	public TimeSpan SweepInterval { get; set; } = TimeSpan.FromMinutes(5);
	public int MaxConcurrentReads { get; set; } = 16;
	public long MaxReadBytes { get; set; } = 64L * 1024 * 1024;
	public int MaxQueuedReads { get; set; } = 128;

	public bool HasValidLimits() => !Enabled || (!string.IsNullOrWhiteSpace(RootDir) && Path.IsPathFullyQualified(RootDir)
		&& MaxDiskBytes >= 0 && MaxResidentBytes >= 0 && IdleThreshold > TimeSpan.Zero && SweepInterval > TimeSpan.Zero
		&& MaxConcurrentReads > 0 && MaxConcurrentReads <= 128 && MaxReadBytes > 0 && MaxQueuedReads >= 0 && MaxQueuedReads <= 65536);
}

/// <summary>A known payload could not be read; callers must not interpret this as a missing record.</summary>
internal sealed class BlockPayloadUnavailableException : RemoteServiceException
{
	public BlockPayloadUnavailableException(string message, Exception? inner = null) : base(message, inner) { }
}

internal readonly record struct BlockPayloadChecksum(ulong Value)
{
	internal static BlockPayloadChecksum Compute(ReadOnlySpan<byte> payload) => new(XxHash3.HashToUInt64(payload));
}

internal readonly record struct BlockPayloadRow(BlockPayloadChecksum Checksum);

internal delegate void PayloadHeaderValidator(ReadOnlySpan<byte> header, int serializedLength);

/// <summary>Retained Block payload ownership, with the same dimensions as logical partition size.</summary>
internal sealed class BlockPayloadMemory(string table, string? keyspace)
{
	private static readonly UpDownCounter<long> s_bytes = DataStoreTelemetry.Meter.CreateUpDownCounter<long>(
		"datastore.block.resident_payload_bytes", "By",
		"Block payload bytes retained in pending records, resident blocks and the payload cache, including retained retired generations; excludes metadata, response copies and temporary buffers.");
	private readonly KeyValuePair<string, object?>[] _tags = new KeyValuePair<string, object?>[]
	{
		new("datastore.table_type", table), new("datastore.keyspace", keyspace),
	};
	internal void Add(long bytes) => s_bytes.Add(bytes, _tags);
}

/// <summary>
/// Process-owned files and bounded requested-record cache. Files remain authoritative for the lifetime of
/// the serving generation; eviction removes only cached arrays. No file I/O runs under a partition lock.
/// </summary>
internal sealed class BlockPayloadStorage : BackgroundService
{
	internal const int HeaderBytes = 32;
	private const long Magic = 0x31464444434B4C42; // BLKCDDF1, local format version 1
	private readonly Lock _gate = new();
	private readonly Lock _cleanupGate = new();
	private readonly Lock _readGate = new();
	private readonly Dictionary<SharedReadKey, SharedRead> _inflightReads = new();
	private LinkedListNode<CacheEntry>? _sweepCursor;
	private readonly ILogger _logger;
	private readonly Meter _meter = new(DataStoreTelemetry.Name);
	private readonly Counter<long> _readBytes;
	private readonly Counter<long> _errors;
	private readonly Counter<long> _hits;
	private readonly Histogram<double> _latency;
	private readonly Histogram<double> _admissionLatency;
	private readonly Histogram<double> _ioLatency;
	private static readonly InstrumentAdvice<double> s_readTimingAdvice = new()
	{
		HistogramBucketBoundaries = [0.0001, 0.0005, 0.001, 0.005, 0.01, 0.05, 0.1, 0.5, 1, 5, 10, 30, 60, 120, 300, 600, 1800, 3600],
	};
	private readonly Dictionary<CacheKey, LinkedListNode<CacheEntry>> _cache = new();
	private readonly LinkedList<CacheEntry> _lru = new();
	private readonly ConcurrentQueue<PayloadFile> _cleanup = new();
	private readonly Channel<byte> _sweepRequests = Channel.CreateBounded<byte>(new BoundedChannelOptions(1)
	{
		SingleReader = true, AllowSynchronousContinuations = false, FullMode = BoundedChannelFullMode.DropWrite,
	});
	private readonly HashSet<PayloadFile> _files = new();
	private readonly BlockMaintenanceBudget _reads;
	private readonly BlockPayloadPagingSettings _limits;
	private readonly string? _directory;
	private readonly FileStream? _ownership;
	private long _diskBytes, _residentBytes, _cacheBytes;
	private const int CacheEntryOverhead = 256;
	private int _requests;
	private int _referencedFiles;
	private bool _disposed;
	private int _shutdownCleanupQueued;
	internal TimeProvider Clock { get; init; } = TimeProvider.System;
	internal Action? BeforeRead { get; set; }
	internal Func<CancellationToken, Task>? BeforeReadAsync { get; set; }
	internal Action? BeforeReadAdmission { get; set; }
	internal Action? BeforeSharedReadCopy { get; set; }
	internal Action? BeforeCacheReadCopy { get; set; }
	internal Action? BeforeDelete { get; set; }
	internal Action? AfterBackgroundSweepBatch { get; set; }
	internal Action? AfterBackgroundSweep { get; set; }
	internal bool Enabled => _limits.Enabled;
	internal string ReplayRoot { get; }
	internal ILogger Logger => _logger;
	private readonly record struct CacheKey(PayloadFile File, int Offset);
	private sealed class CacheEntry(CacheKey key, byte[] payload, long touched)
	{
		// The cache owns one reference; copying readers retain their own until the copy completes.
		private int _references = 1;
		internal void Acquire() => Interlocked.Increment(ref _references);
		internal bool Release() => Interlocked.Decrement(ref _references) == 0;
		internal CacheKey Key { get; } = key;
		internal byte[] Payload { get; } = payload;
		internal long Touched { get; set; } = touched;
	}

	public BlockPayloadStorage(IOptionsMonitor<DataStoreSettings> settings, IOptionsMonitor<BufferedPayloadOptions> buffers, ILogger<BlockPayloadStorage> logger)
	{
		BlockPayloadPagingSettings source = settings.CurrentValue.BlockPartitions.PayloadPaging;
		_limits = new()
		{
			Enabled = source.Enabled, UseFifoAdmission = source.UseFifoAdmission, RootDir = source.RootDir, MaxDiskBytes = source.MaxDiskBytes,
			MaxResidentBytes = source.MaxResidentBytes, IdleThreshold = source.IdleThreshold, SweepInterval = source.SweepInterval,
			MaxConcurrentReads = source.MaxConcurrentReads, MaxReadBytes = source.MaxReadBytes, MaxQueuedReads = source.MaxQueuedReads,
		};
		_logger = logger;
		ReplayRoot = buffers.CurrentValue.FilesystemTempPayloadRoot;
		if (!_limits.HasValidLimits())
		{
			throw new ArgumentException("Invalid Block payload paging settings.", nameof(settings));
		}
		_reads = new(Enabled ? _limits.MaxReadBytes : 1, Enabled ? _limits.MaxConcurrentReads : 1, _limits.UseFifoAdmission);
		_logger.LogInformation("Block payload read limits: {ReadBytes} bytes, {Concurrency} operations, {QueuedReads} queued callers; FIFO admission {UseFifoAdmission}. Limits require restart.",
			_reads.MaxBytes, Enabled ? _limits.MaxConcurrentReads : 1, _limits.MaxQueuedReads, _reads.UseFifoAdmission);
		_readBytes = _meter.CreateCounter<long>("datastore.block.payload.read_bytes", "By");
		_errors = _meter.CreateCounter<long>("datastore.block.payload.errors");
		_hits = _meter.CreateCounter<long>("datastore.block.payload.cache_hits");
		_latency = _meter.CreateHistogram<double>("datastore.block.payload.read_duration", "s");
		_admissionLatency = _meter.CreateHistogram<double>("datastore.block.payload.admission_duration", "s",
			"Shared producer admission wait, including canceled waits; recorded once per producer, not per consumer.", advice: s_readTimingAdvice);
		_ioLatency = _meter.CreateHistogram<double>("datastore.block.payload.io_duration", "s",
			"Shared producer file read and validation time, excluding admission and consumer copies.", advice: s_readTimingAdvice);
		_meter.CreateObservableGauge("datastore.block.payload.pending_reservations", () => _reads.WaitingOperations);
		_meter.CreateObservableGauge("datastore.block.payload.active_reservations", () => _reads.Usage.Operations);
		_meter.CreateObservableGauge("datastore.block.payload.disk_bytes", () => Statistics.DiskBytes, "By");
		_meter.CreateObservableGauge("datastore.block.payload.cache_bytes", () => Statistics.ResidentBytes, "By");
		_meter.CreateObservableGauge("datastore.block.payload.read_buffer_bytes", () => _reads.Usage.ScratchBytes, "By");
		_meter.CreateObservableGauge("datastore.block.payload.read_requests", () => Volatile.Read(ref _requests));
		if (!Enabled)
		{
			return;
		}
		string root = Path.TrimEndingDirectorySeparator(Path.GetFullPath(_limits.RootDir));
		string temporary = Path.TrimEndingDirectorySeparator(Path.GetFullPath(buffers.CurrentValue.FilesystemTempPayloadRoot));
		StringComparison comparison = OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
		if (root.Equals(temporary, comparison) || root.StartsWith(temporary + Path.DirectorySeparatorChar, comparison))
		{
			throw new ArgumentException("Block payload storage must be outside the recursively cleaned temporary payload directory.", nameof(settings));
		}
		Directory.CreateDirectory(root);
		CleanAbandonedRuns(root);
		_directory = Path.Combine(root, $"run-{Guid.NewGuid():N}");
		Directory.CreateDirectory(_directory);
		_ownership = new FileStream(Path.Combine(_directory, "owner.lock"), FileMode.CreateNew, FileAccess.ReadWrite, FileShare.None);
	}

	internal (long DiskBytes, long ResidentBytes, int Files) Statistics
	{
		get
		{
			lock (_gate)
			{
				return (_diskBytes, _residentBytes, _files.Count);
			}
		}
	}

	private static void CleanAbandonedRuns(string root)
	{
		foreach (string directory in Directory.EnumerateDirectories(root, "run-*"))
		{
			string marker = Path.Combine(directory, "owner.lock");
			if (!File.Exists(marker))
			{
				continue; // Another process may be creating its marker.
			}
			using FileStream? ownership = TryOpenOwner(marker);
			if (ownership == null)
			{
				continue; // A live process owns its independent quota.
			}
			try
			{
				using (ownership)
				{
					foreach (string file in Directory.EnumerateFiles(directory, "*.payload"))
					{
						File.Delete(file);
					}
				}
				File.Delete(marker);
				Directory.Delete(directory);
			}
			catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
			{
				throw new BlockPayloadUnavailableException("Cannot reclaim abandoned Block payload storage.", exception);
			}
		}
	}

	private static FileStream? TryOpenOwner(string marker)
	{
		try
		{
			return new FileStream(marker, FileMode.Open, FileAccess.ReadWrite, FileShare.None);
		}
		catch (IOException)
		{
			return null;
		}
	}

	internal ValueTask<Writer> CreateAsync(int length, CancellationToken token) => CreateAsync(length, null, token);

	internal async ValueTask<Writer> CreateAsync(int length, BlockPayloadMemory? memory, CancellationToken token)
	{
		token.ThrowIfCancellationRequested();
		ArgumentOutOfRangeException.ThrowIfNegative(length);
		if (!_cleanup.IsEmpty)
		{
			Sweep(); // Reclaim released generations before testing the disk quota.
		}
		PayloadFile file;
		lock (_gate)
		{
			ObjectDisposedException.ThrowIf(_disposed, this);
			if (!Enabled || (_limits.MaxDiskBytes > 0 && (long)length + HeaderBytes > _limits.MaxDiskBytes - _diskBytes))
			{
				throw new BlockPayloadUnavailableException("Block payload disk allowance exhausted.");
			}
			file = new(this, Path.Combine(_directory!, $"{Guid.NewGuid():N}.payload"), length, memory);
			file.Acquire(); // Writer ownership survives storage shutdown until its stream closes.
			_files.Add(file);
			Interlocked.Increment(ref _referencedFiles);
			_diskBytes += file.DiskBytes;
		}
		FileStreamOptions options = new()
		{
			Mode = FileMode.CreateNew, Access = FileAccess.Write, Share = FileShare.Read,
			Options = FileOptions.Asynchronous | FileOptions.SequentialScan, BufferSize = 64 * 1024,
		};
		if (!OperatingSystem.IsWindows())
		{
			options.UnixCreateMode = UnixFileMode.UserRead | UnixFileMode.UserWrite;
		}
		Writer writer;
		try
		{
			writer = new(file, options);
		}
		catch
		{
			file.Retire();
			file.Release();
			throw;
		}
		try
		{
			await writer.Stream.WriteAsync(file.Header, token);
			return writer;
		}
		catch
		{
			await writer.DisposeAsync();
			throw;
		}
	}

	internal ValueTask<byte[]> ReadAsync(PayloadFile file, int offset, int length, BlockPayloadChecksum checksum, bool foreground, CancellationToken token)
		=> ReadAsync(file, offset, length, checksum, foreground, foreground, null, token);

	// Merges and comparisons may reuse validated cached bytes without filling the cache or extending idle residency.
	internal ValueTask<byte[]> ReadWithoutCachePromotionAsync(PayloadFile file, int offset, int length, BlockPayloadChecksum checksum, CancellationToken token)
		=> ReadWithoutCachePromotionAsync(file, offset, length, checksum, null, token);

	internal ValueTask<byte[]> ReadWithoutCachePromotionAsync(PayloadFile file, int offset, int length, BlockPayloadChecksum checksum, DataStoreReplayDiagnostics? diagnostics, CancellationToken token)
		=> ReadAsync(file, offset, length, checksum, true, false, diagnostics, token);

	private ValueTask<byte[]> ReadAsync(PayloadFile file, int offset, int length, BlockPayloadChecksum checksum, bool useCache, bool populateCache, DataStoreReplayDiagnostics? diagnostics, CancellationToken token)
	{
		token.ThrowIfCancellationRequested();
		byte[]? cached = useCache ? TryReadCached(file, offset, length, populateCache, token) : null;
		if (cached != null)
		{
			if (diagnostics != null)
			{
				diagnostics.CacheHits++;
			}
			return ValueTask.FromResult(cached);
		}
		if (diagnostics != null)
		{
			diagnostics.CacheMisses++;
		}
		BeforeReadAdmission?.Invoke();
		return ReadUncachedAsync(new(file, offset, length, checksum, useCache), populateCache, diagnostics, token);
	}

	private byte[]? TryReadCached(PayloadFile file, int offset, int length, bool touch, CancellationToken token)
	{
		CacheEntry? captured = null;
		try
		{
			CacheKey key = new(file, offset);
			lock (_gate)
			{
				if (_cache.TryGetValue(key, out LinkedListNode<CacheEntry>? cached))
				{
					if (Clock.GetElapsedTime(cached.Value.Touched) >= _limits.IdleThreshold)
					{
						RemoveCache(cached);
					}
					else if (cached.Value.Payload.Length == length)
					{
						captured = cached.Value;
						captured.Acquire();
						if (file.IsRetired)
						{
							RemoveCache(cached);
						}
						else if (touch)
						{
							// Moving the scan cursor to the tail could skip retired entries during this pass.
							if (ReferenceEquals(_sweepCursor, cached))
							{
								_sweepCursor = cached.Next;
							}
							_lru.Remove(cached);
							cached.Value.Touched = Clock.GetTimestamp();
							_lru.AddLast(cached);
						}
					}
				}
			}
			if (captured == null)
			{
				return null;
			}
			// Keep the array and its quota charge alive without serializing response allocations/copies.
			BeforeCacheReadCopy?.Invoke();
			token.ThrowIfCancellationRequested();
			byte[] copy = captured.Payload.AsSpan().ToArray();
			_hits.Add(1);
			return copy;
		}
		finally
		{
			if (captured != null)
			{
				ReleaseCacheReference(captured);
			}
		}
	}

	// Maintenance keeps its cache bypass. Foreground reads and comparisons can share validated bytes.
	private readonly record struct SharedReadKey(PayloadFile File, int Offset, int Length, BlockPayloadChecksum Checksum, bool UseCache);

	private sealed class SharedRead : IDisposable
	{
		internal readonly TaskCompletionSource<byte[]> Completion = new(TaskCreationOptions.RunContinuationsAsynchronously);
		internal CancellationTokenSource Cancellation { get; } = new();
		internal BlockMaintenanceBudget.Lease? Admission { get; set; }
		internal SemaphoreSlim? Copies { get; set; }
		internal int Readers = 1;
		internal bool Completed;
		internal bool PopulateCache;
		private long _admissionTicks;
		internal long AdmissionTicks
		{
			get => Volatile.Read(ref _admissionTicks);
			set => Volatile.Write(ref _admissionTicks, value);
		}
		internal long IoTicks { get; set; }
		internal bool IoCompleted;
		internal bool ReadFromDisk { get; set; }
		internal bool ReadFromCache;
		private readonly PayloadFile _file;

		internal SharedRead(PayloadFile file, bool populateCache)
		{
			_file = file;
			PopulateCache = populateCache;
			try
			{
				// The caller owns a captured generation, which may have retired before this read starts.
				file.Acquire(allowRetired: true);
			}
			catch
			{
				Cancellation.Dispose();
				Copies?.Dispose();
				throw;
			}
		}

		public void Dispose()
		{
			Admission?.Dispose();
			Cancellation.Dispose();
			Copies?.Dispose();
			_file.Release();
		}
	}

	internal (int Requests, int Inflight, long BufferBytes) ReadStatistics
	{
		get
		{
			lock (_readGate)
			{
				return (Volatile.Read(ref _requests), _inflightReads.Count, _reads.Usage.ScratchBytes);
			}
		}
	}

	private async ValueTask<byte[]> ReadUncachedAsync(SharedReadKey key, bool populateCache, DataStoreReplayDiagnostics? diagnostics, CancellationToken token)
	{
		using DataStoreReplayDiagnostics.Timing timing = diagnostics?.Measure(DataStoreReplayStage.PayloadWait) ?? default;
		if (Interlocked.Increment(ref _requests) > _limits.MaxConcurrentReads + _limits.MaxQueuedReads)
		{
			Interlocked.Decrement(ref _requests);
			throw new PartitionAdmissionException("Block payload read queue is full; retry the request.");
		}
		long started = Stopwatch.GetTimestamp();
		SharedRead? read = null;
		try
		{
			token.ThrowIfCancellationRequested();
			bool start = false;
			lock (_readGate)
			{
				if (_inflightReads.TryGetValue(key, out read))
				{
					if (diagnostics != null)
					{
						diagnostics.SharedReads++;
					}
					read.Readers++;
					if (populateCache)
					{
						Volatile.Write(ref read.PopulateCache, true);
					}
				}
				else
				{
					SharedRead created = new(key.File, populateCache);
					try
					{
						_inflightReads.Add(key, created);
					}
					catch
					{
						created.Dispose();
						throw;
					}
					read = created;
					start = true;
				}
			}
			if (start)
			{
				_ = CompleteReadAsync(key, read);
			}
			byte[] payload = await read.Completion.Task.WaitAsync(token);
			BeforeSharedReadCopy?.Invoke();
			token.ThrowIfCancellationRequested();
			SemaphoreSlim copies;
			lock (_readGate)
			{
				if (read.Completed && read.Readers == 1)
				{
					return payload;
				}
				copies = read.Copies ??= new(1, 1);
			}
			// Serialize copies only when readers share this result; one source and one copy stay covered.
			await copies.WaitAsync(token);
			try
			{
				token.ThrowIfCancellationRequested();
				lock (_readGate)
				{
					if (read.Completed && read.Readers == 1)
					{
						// No new caller can join a completed read. Transfer the last result without a copy.
						return payload;
					}
				}
				return payload.AsSpan().ToArray();
			}
			finally
			{
				copies.Release();
			}
		}
		finally
		{
			if (read == null)
			{
				Interlocked.Decrement(ref _requests);
			}
			else
			{
				if (diagnostics != null)
				{
					// Each stage publishes independently; cancellation must not claim unfinished work.
					diagnostics.Add(DataStoreReplayStage.ReadAdmission, read.AdmissionTicks);
					if (Volatile.Read(ref read.IoCompleted))
					{
						diagnostics.Add(DataStoreReplayStage.ReadIo, read.IoTicks);
						if (read.ReadFromDisk)
						{
							diagnostics.DiskReadResults++;
						}
					}
					if (Volatile.Read(ref read.ReadFromCache))
					{
						diagnostics.CacheRecheckHits++;
					}
				}
				ReleaseRead(key, read);
			}
			_latency.Record(Stopwatch.GetElapsedTime(started).TotalSeconds);
		}
	}

	private void ReleaseRead(SharedReadKey key, SharedRead read)
	{
		lock (_readGate)
		{
			if (--read.Readers == 0)
			{
				if (!read.Completed)
				{
					_inflightReads.Remove(key);
					read.Cancellation.Cancel();
					// Keep one request charged until the abandoned I/O actually releases its resources.
					return;
				}
				read.Dispose();
			}
			Interlocked.Decrement(ref _requests);
		}
	}

	private async Task CompleteReadAsync(SharedReadKey key, SharedRead read)
	{
		CancellationToken token = read.Cancellation.Token;
		PayloadFile file = key.File;
		int length = key.Length;
		byte[]? result = null;
		Exception? failure = null;
		bool cancelled = false;
		try
		{
			// Retain coverage through the final consumer copy, including uncached and retired results.
			long admissionStarted = Stopwatch.GetTimestamp();
			try
			{
				read.Admission = await _reads.ReserveAsync(2L * length + HeaderBytes, token, allowOversizedRecord: true);
			}
			finally
			{
				read.AdmissionTicks = Stopwatch.GetTimestamp() - admissionStarted;
				_admissionLatency.Record((double)read.AdmissionTicks / Stopwatch.Frequency,
					new KeyValuePair<string, object?>("outcome", read.Admission != null ? "granted" : token.IsCancellationRequested ? "canceled" : "error"));
			}
			byte[]? cached = key.UseCache ? TryReadCached(file, key.Offset, length, Volatile.Read(ref read.PopulateCache), token) : null;
			if (cached != null)
			{
				Volatile.Write(ref read.ReadFromCache, true);
				result = cached;
				return;
			}
			if (BeforeReadAsync != null)
			{
				await BeforeReadAsync(token);
			}
			BeforeRead?.Invoke();
			byte[] payload;
			long ioStarted = Stopwatch.GetTimestamp();
			string ioOutcome = "error";
			try
			{
				using (Microsoft.Win32.SafeHandles.SafeFileHandle handle = File.OpenHandle(file.Path, FileMode.Open, FileAccess.Read, FileShare.Read, FileOptions.Asynchronous | FileOptions.RandomAccess))
				{
					byte[] header = new byte[HeaderBytes];
					await ReadExactlyAsync(handle, header, 0, token);
					if (!header.AsSpan().SequenceEqual(file.Header) || RandomAccess.GetLength(handle) != file.DiskBytes)
					{
						throw new InvalidDataException("Block payload file header or length does not match its serving generation.");
					}
					payload = new byte[length];
					await ReadExactlyAsync(handle, payload, HeaderBytes + (long)key.Offset, token);
					if (BlockPayloadChecksum.Compute(payload) != key.Checksum)
					{
						throw new InvalidDataException("Block payload checksum mismatch.");
					}
				}
				read.ReadFromDisk = true;
				ioOutcome = "success";
			}
			catch (OperationCanceledException) when (token.IsCancellationRequested)
			{
				ioOutcome = "canceled";
				throw;
			}
			finally
			{
				read.IoTicks = Stopwatch.GetTimestamp() - ioStarted;
				Volatile.Write(ref read.IoCompleted, true);
				_ioLatency.Record((double)read.IoTicks / Stopwatch.Frequency,
					new KeyValuePair<string, object?>("outcome", ioOutcome));
			}
			bool populateCache = Volatile.Read(ref read.PopulateCache);
			_readBytes.Add(length, new KeyValuePair<string, object?>("reason", populateCache ? "foreground" : "maintenance"));
			if (populateCache && (long)length + CacheEntryOverhead <= _limits.MaxResidentBytes)
			{
				// The read reservation covers both arrays until cache ownership is published.
				byte[] cacheCopy = payload.AsSpan().ToArray();
				CacheKey cacheKey = new(file, key.Offset);
				lock (_gate)
				{
					if (!_disposed && !file.IsRetired && !_cache.ContainsKey(cacheKey))
					{
						while (_lru.First != null && (long)length + CacheEntryOverhead > _limits.MaxResidentBytes - _cacheBytes)
						{
							RemoveCache(_lru.First);
						}
						// Evicted entries still held by copying readers retain their quota charge.
						if ((long)length + CacheEntryOverhead <= _limits.MaxResidentBytes - _cacheBytes)
						{
							LinkedListNode<CacheEntry> entry = _lru.AddLast(new CacheEntry(cacheKey, cacheCopy, Clock.GetTimestamp()));
							_cache.Add(cacheKey, entry);
							_residentBytes += length;
							file.Memory?.Add(length);
							_cacheBytes += (long)length + CacheEntryOverhead;
						}
					}
				}
			}
			result = payload;
		}
		catch (OperationCanceledException) when (token.IsCancellationRequested)
		{
			cancelled = true;
		}
		catch (Exception exception)
		{
			if (exception is IOException or UnauthorizedAccessException or InvalidDataException)
			{
				_errors.Add(1, new KeyValuePair<string, object?>("operation", "read"));
				exception = new BlockPayloadUnavailableException("Unable to read a known Block payload.", exception);
			}
			failure = exception;
		}
		finally
		{
			lock (_readGate)
			{
				if (_inflightReads.TryGetValue(key, out SharedRead? current) && ReferenceEquals(current, read))
				{
					_inflightReads.Remove(key);
				}
				// Close producer ownership before waking consumers; a sole reader can then take the array.
				read.Completed = true;
				if (failure != null)
				{
					read.Completion.TrySetException(failure);
					// All callers may have cancelled before a file error arrived.
					_ = read.Completion.Task.Exception;
				}
				else if (cancelled)
				{
					read.Completion.TrySetCanceled(token);
				}
				else
				{
					read.Completion.TrySetResult(result!);
				}
				if (read.Readers == 0)
				{
					read.Dispose();
					Interlocked.Decrement(ref _requests);
				}
			}
		}
	}

	private static async ValueTask ReadExactlyAsync(Microsoft.Win32.SafeHandles.SafeFileHandle handle, Memory<byte> destination, long offset, CancellationToken token)
	{
		while (!destination.IsEmpty)
		{
			int read = await RandomAccess.ReadAsync(handle, destination, offset, token);
			if (read == 0)
			{
				throw new EndOfStreamException("Block payload file is truncated.");
			}
			offset += read;
			destination = destination[read..];
		}
	}

	private void RemoveCache(LinkedListNode<CacheEntry> entry)
	{
		if (ReferenceEquals(_sweepCursor, entry))
		{
			_sweepCursor = entry.Next;
		}
		_cache.Remove(entry.Value.Key);
		_lru.Remove(entry);
		ReleaseCacheReference(entry.Value);
	}

	private void ReleaseCacheReference(CacheEntry entry)
	{
		// Normal hits only release a reader reference; they do not need to reacquire the shared gate.
		if (entry.Release())
		{
			lock (_gate)
			{
				_residentBytes -= entry.Payload.Length;
				entry.Key.File.Memory?.Add(-entry.Payload.LongLength);
				_cacheBytes -= (long)entry.Payload.Length + CacheEntryOverhead;
			}
		}
	}

	internal void Sweep()
	{
		lock (_gate)
		{
			int count = Math.Min(256, _lru.Count);
			for (int i = 0; i < count; i++)
			{
				LinkedListNode<CacheEntry>? entry = _sweepCursor ?? _lru.First;
				if (entry == null)
				{
					break;
				}
				_sweepCursor = entry.Next;
				if (entry.Value.Key.File.IsRetired || Clock.GetElapsedTime(entry.Value.Touched) >= _limits.IdleThreshold)
				{
					RemoveCache(entry);
				}
			}
		}
		lock (_cleanupGate)
		{
			int count = Math.Min(64, _cleanup.Count);
			for (int i = 0; i < count && _cleanup.TryDequeue(out PayloadFile? file); i++)
			{
				try
				{
					BeforeDelete?.Invoke();
					File.Delete(file.Path);
					lock (_gate)
					{
						_files.Remove(file);
						_diskBytes -= file.DiskBytes;
					}
				}
				catch (Exception exception) when (exception is IOException or UnauthorizedAccessException)
				{
					_cleanup.Enqueue(file); // Failed deletion remains charged until a later pass succeeds.
					_errors.Add(1, new KeyValuePair<string, object?>("operation", "cleanup"));
					_logger.LogWarning(exception, "Unable to reclaim Block payload file {PayloadPath}", file.Path);
				}
			}
			bool releaseOwnership;
			lock (_gate)
			{
				// Once all readers/builders have released ownership, a later process may safely retry
				// failed deletion. Never release the marker while a captured reader can still use a file.
				releaseOwnership = _disposed && Volatile.Read(ref _referencedFiles) == 0;
			}
			if (releaseOwnership)
			{
				_ownership?.Dispose();
			}
		}
	}

	private void QueueShutdownCleanup()
	{
		if (Volatile.Read(ref _disposed) && Interlocked.CompareExchange(ref _shutdownCleanupQueued, 1, 0) == 0)
		{
			ThreadPool.QueueUserWorkItem(_ =>
			{
				// Clear before sweeping so a release racing the final ownership check schedules another pass.
				Volatile.Write(ref _shutdownCleanupQueued, 0);
				Sweep();
			});
		}
	}

	private void RequestSweep() => _sweepRequests.Writer.TryWrite(0);

	protected override async Task ExecuteAsync(CancellationToken stoppingToken)
	{
		if (!Enabled)
		{
			return;
		}
		using ITimer timer = Clock.CreateTimer(_ => RequestSweep(), null, _limits.SweepInterval, _limits.SweepInterval);
		await foreach (byte request in _sweepRequests.Reader.ReadAllAsync(stoppingToken))
		{
			// One pending notification coalesces many retirements. Notifications arriving during
			// this pass remain queued for the next pass, including a reader's final file release.
			int batches;
			lock (_gate)
			{
				batches = Math.Max(1, (_cache.Count + 255) / 256);
			}
			batches = Math.Max(batches, (_cleanup.Count + 63) / 64);
			for (int i = 0; i < batches; i++)
			{
				stoppingToken.ThrowIfCancellationRequested();
				Sweep();
				AfterBackgroundSweepBatch?.Invoke();
				await Task.Yield(); // Bound each lock hold while still expiring the complete cache this interval.
			}
			AfterBackgroundSweep?.Invoke();
		}
	}

	public override void Dispose()
	{
		lock (_gate)
		{
			if (_disposed)
			{
				return;
			}
			_disposed = true;
			foreach (PayloadFile file in _files)
			{
				file.Retire();
			}
			while (_lru.First != null)
			{
				RemoveCache(_lru.First);
			}
		}
		_sweepRequests.Writer.TryComplete();
		base.Dispose();
		Sweep();
		// Late readers schedule a final bounded cleanup pass on release.
		_meter.Dispose();
	}

	internal sealed class PayloadFile
	{
		private readonly BlockPayloadStorage _owner;
		private int _references = 1;
		private int _retired;
		internal string Path { get; }
		internal int Length { get; }
		internal long DiskBytes => (long)Length + HeaderBytes;
		internal byte[] Header { get; } = new byte[HeaderBytes];
		internal bool IsRetired => Volatile.Read(ref _retired) != 0;
		internal BlockPayloadMemory? Memory { get; }
		internal PayloadFile(BlockPayloadStorage owner, string path, int length, BlockPayloadMemory? memory)
		{
			_owner = owner;
			Memory = memory;
			Path = path;
			Length = length;
			BinaryPrimitives.WriteInt64LittleEndian(Header, Magic);
			BinaryPrimitives.WriteInt64LittleEndian(Header.AsSpan(8), length);
			Guid.NewGuid().TryWriteBytes(Header.AsSpan(16));
		}
		internal void Acquire(bool allowRetired = false)
		{
			while (true)
			{
				int count = Volatile.Read(ref _references);
				if (count == 0 || (!allowRetired && IsRetired))
				{
					throw new ObjectDisposedException(nameof(PayloadFile));
				}
				if (Interlocked.CompareExchange(ref _references, count + 1, count) == count)
				{
					return;
				}
			}
		}
		internal void Release()
		{
			if (Interlocked.Decrement(ref _references) == 0)
			{
				Interlocked.Decrement(ref _owner._referencedFiles);
				_owner._cleanup.Enqueue(this);
				_owner.RequestSweep();
				_owner.QueueShutdownCleanup();
			}
		}
		internal void Retire()
		{
			if (Interlocked.Exchange(ref _retired, 1) == 0)
			{
				Release();
				_owner.RequestSweep();
			}
		}
	}

	internal sealed class Writer(PayloadFile file, FileStreamOptions options) : IAsyncDisposable
	{
		private readonly FileStream _stream = new(file.Path, options);
		private bool _completed;
		private bool _released;
		internal Stream Stream => _stream;
		internal async ValueTask<PayloadFile> CompleteAsync(CancellationToken token)
		{
			await _stream.FlushAsync(token);
			if (_stream.Length != file.DiskBytes)
			{
				throw new InvalidDataException("Incomplete Block payload block write.");
			}
			await _stream.DisposeAsync();
			_completed = true;
			return file;
		}
		public async ValueTask DisposeAsync()
		{
			try
			{
				await _stream.DisposeAsync();
			}
			finally
			{
				if (!_released)
				{
					_released = true;
					if (!_completed)
					{
						file.Retire();
					}
					file.Release();
				}
			}
		}
	}
}

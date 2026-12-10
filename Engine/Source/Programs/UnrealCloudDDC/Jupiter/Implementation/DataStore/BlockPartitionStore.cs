// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Options;

namespace Jupiter.DataStore;

/// <summary>Immutable layout and admission policy; defaults also support standalone evaluation.</summary>
internal sealed record BlockPartitionStoreOptions
{
	public bool PagePayloads { get; init; }
	public int PayloadHeaderLength { get; init; }
	public PayloadHeaderValidator? ValidatePayloadHeader { get; init; }
	public int TargetBlockBytes { get; init; } = 16 * 1024 * 1024;
	public int MaxBlockRecords { get; init; } = 16384;
	// Native cold replay capacity; independent of Compact's contiguous key-buffer limit.
	public int MaxPartitionRecords { get; init; } = PartitionReplayBuffer.MaxReplayRecords;
	// Independent of payload layout; the default preserves whole-block publication for comparison.
	public int MaxPublishRecords { get; init; } = 65536;
	public bool HandoffToReaders { get; init; }
	// Skip cohort registration only when the reader already owns the store lock.
	public bool HandoffOnlyOnContention { get; init; }
	public TimeSpan RetryDelay { get; init; } = TimeSpan.FromSeconds(1);
	public long MaxPendingBytes { get; init; } = long.MaxValue;
	public int MaxPendingEntries { get; init; } = int.MaxValue;
	public string Table { get; init; } = "standalone";
	public string? Keyspace { get; init; }
	public string? Prefix { get; init; }

	public void Validate()
	{
		if (PayloadHeaderLength < 0 || PayloadHeaderLength > 65536
			|| TargetBlockBytes < 1 || TargetBlockBytes > Array.MaxLength
			|| MaxPartitionRecords < 1 || MaxPartitionRecords > PartitionReplayBuffer.MaxReplayRecords || MaxBlockRecords < 1 || MaxBlockRecords > 65536
			|| MaxPublishRecords < 1 || MaxPublishRecords > 65536 || RetryDelay < TimeSpan.Zero
			|| MaxPendingBytes < 1 || MaxPendingEntries < 1
			|| (HandoffOnlyOnContention && !HandoffToReaders))
		{
			throw new ArgumentException("Invalid block partition limits.");
		}
	}
}

/// <summary>Logical and reachable physical memory are separate; metadata figures exclude CLR object headers.</summary>
internal readonly record struct BlockStoreStatistics(int Count, int Blocks, int PendingEntries, long PendingBytes,
	long LogicalPayloadBytes, long PackedPayloadBytes, long ObsoletePayloadBytes, long BlockMetadataBytes,
	long IndexCapacityBytes, long FlushCount, long CompactionCount, long FlushCopiedBytes, long CompactionCopiedBytes,
	long AdmissionDenials, long ProcessRetiredBytes, int PendingCapacity, long MetadataUpdates,
	long ReaderHandoffs, long HandedOffReaders, int ReadersAwaitingCapture, long PendingMetadataBytes);

/// <summary>
/// Experimental single-value store. A versioned mutable buffer overlays an ordered, paged key-to-location
/// directory. Flushing packs only pending records. Immutable payload blocks own their arrays independently;
/// selective compaction redirects only locations that still name its input. Factory selection is default-off;
/// service-owned admission bounds pending work; integrated validation remains required before production enablement.
/// </summary>
internal sealed partial class BlockPartitionStore : IPartitionRecordStore, IPartitionPayloadStore, IPartitionDiskBuildStore
{
	private static readonly Histogram<long> s_copiedBytes = DataStoreTelemetry.Meter.CreateHistogram<long>("jupiter.datastore.block.copied_bytes", "By");
	private static readonly Histogram<double> s_duration = DataStoreTelemetry.Meter.CreateHistogram<double>("jupiter.datastore.block.duration", "s");
	private readonly IOptionsMonitor<DataStoreSettings> _settings;
	private readonly BlockPartitionStoreOptions _options;
	private readonly BlockMaintenanceBudget _budget;
	private readonly BlockMaintenanceService? _coordinator;
	private readonly BlockPayloadStorage? _payloadStorage;
	internal bool UsesPayloadFiles => _payloadStorage != null;
	internal string Table => _options.Table;
	private readonly Lock _gate = new();
	private readonly BlockMaintenanceGate _maintenance = new();
	private readonly BlockPayloadMemory _residentPayload;
	private readonly BlockReaderHandoff? _readerHandoff;
	private BlockRecordIndex _index;
	private Dictionary<DataStorePartitionKey, Pending> _pending = new();
	private Dictionary<long, Block> _blocks = new();
	private static long s_nextBlockId;
	private long _version, _generation, _logicalBytes, _pendingBytes, _packedBytes, _physicalBytes, _metadataBytes;
	private long _writes, _flushCount, _compactionCount, _flushCopiedBytes, _compactionCopiedBytes, _admissionDenials, _metadataUpdates;
	private long _retryAfter;

	// Instance-scoped deterministic race/failure seams, null outside tests.
	internal Action? BeforeFlushPublish { get; set; }
	internal Action? BeforeCompactionPublish { get; set; }
	internal Action? BetweenFlushPublishBatches { get; set; }
	internal Action? BetweenCompactionPublishBatches { get; set; }
	internal Action? AfterReadCapture { get; set; }
	internal Action? AfterReadAdmission { get; set; }
	internal Action? BeforeContendedReadAdmission { get; set; }
	internal Action? BeforeBulkPublish { get; set; }

	internal readonly record struct Location(long BlockId, int Row);
	private readonly record struct Pending(byte[]? Payload, long Ticks, long Version, bool Finalized);
	// Wide fields precede the 32-bit fields to keep the complete row aligned in 40 bytes.
	internal readonly record struct Row(long Ticks, ulong Prefix, ulong Middle, uint Suffix, int Offset, int Length, bool Finalized)
	{
		public Row(DataStorePartitionKey key, long ticks, int offset, int length, bool finalized)
			: this(ticks, key.Prefix, key.Middle, key.Suffix, offset, length, finalized)
		{
		}

		public DataStorePartitionKey Key => new(Prefix, Middle, Suffix);
	}

	internal sealed class Block(long id, byte[]? payload, Row[] rows, BlockMaintenanceBudget budget, BlockPayloadStorage.PayloadFile? file = null, BlockPayloadRow[]? payloadRows = null, byte[]? headers = null)
	{
		public long Id { get; } = id;
		public byte[] Payload => payload ?? throw new InvalidOperationException("Cold payloads require asynchronous acquisition.");
		public bool IsResident => payload != null;
		public int PayloadLength => payload?.Length ?? File!.Length;
		public BlockPayloadStorage.PayloadFile? File { get; } = file;
		public BlockPayloadRow[]? PayloadRows { get; } = payloadRows;
		public byte[]? Headers { get; } = headers;
		// Metadata is mutable only under _gate; readers capture a row by value under that lock.
		public readonly Row[] Rows = rows;
		public long LiveBytes;
		public int LiveRows;
		// Protected by _gate. A destination may have no live rows between publication batches.
		public bool PublicationInProgress;
		public long Size => (payload?.LongLength ?? 0) + (Rows.LongLength * Unsafe.SizeOf<Row>()) + (long)(PayloadRows?.Length ?? 0) * Unsafe.SizeOf<BlockPayloadRow>() + (Headers?.LongLength ?? 0);
		private readonly Lock _lifetime = new();
		private int _readers;
		private bool _retired;
		private BlockPayloadMemory? _residentPayload;
		public BlockMaintenanceBudget.Lease? ScratchCoverage { get; set; }

		public void TrackResidentPayload(BlockPayloadMemory memory)
		{
			if (payload != null)
			{
				Debug.Assert(_residentPayload == null);
				_residentPayload = memory;
				memory.Add(payload.LongLength);
			}
		}

		private void ReleaseResidentPayload()
		{
			_residentPayload?.Add(-(payload?.LongLength ?? 0));
			_residentPayload = null;
		}

		public void Acquire()
		{
			lock (_lifetime)
			{
				Debug.Assert(!_retired);
				File?.Acquire();
				_readers++;
			}
		}
		public void Release()
		{
			lock (_lifetime)
			{
				File?.Release();
				if (--_readers == 0 && _retired)
				{
					budget.AddRetired(-Size, ScratchCoverage);
					ReleaseResidentPayload();
				}
			}
		}
		public void Retire()
		{
			lock (_lifetime)
			{
				if (_retired)
				{
					return;
				}
				_retired = true;
				File?.Retire();
				if (_readers != 0)
				{
					budget.AddRetired(Size, ScratchCoverage);
				}
				else
				{
					ReleaseResidentPayload();
				}
			}
		}
	}

	// Preserve the standalone harness's reflection constructor.
	public BlockPartitionStore(IOptionsMonitor<DataStoreSettings> settings, BlockPartitionStoreOptions? options, BlockMaintenanceBudget? budget)
		: this(settings, options, budget, null)
	{
	}

	[Microsoft.Extensions.DependencyInjection.ActivatorUtilitiesConstructor]
	public BlockPartitionStore(IOptionsMonitor<DataStoreSettings> settings, BlockPartitionStoreOptions? options = null, BlockMaintenanceBudget? budget = null, BlockMaintenanceService? coordinator = null, BlockPayloadStorage? payloadStorage = null)
	{
		_settings = settings;
		_options = options ?? new();
		_options.Validate();
		_residentPayload = new(_options.Table, _options.Keyspace);
		_residentPayload.Add(0);
		_payloadStorage = _options.PagePayloads ? payloadStorage ?? throw new ArgumentNullException(nameof(payloadStorage)) : null;
		_index = new(_options.MaxPartitionRecords);
		_readerHandoff = _options.HandoffToReaders ? new() { Table = _options.Table } : null;
		_coordinator = coordinator;
		_budget = coordinator?.Budget ?? budget ?? BlockMaintenanceBudget.Shared;
		coordinator?.Register(this);
	}

	public int Count
	{
		get
		{
			lock (_gate)
			{
				return _index.Count;
			}
		}
	}
	public bool IsEmpty => Count == 0;
	public long MergeCount => Interlocked.Read(ref _flushCount);

	public BlockStoreStatistics GetStatistics()
	{
		lock (_gate)
		{
			(long handoffs, long readers, int pendingReads) = _readerHandoff?.GetStatistics() ?? default;
			int pendingCapacity = _pending.EnsureCapacity(0);
			// Estimate dictionary entries plus buckets, excluding array/object headers and runtime-specific padding.
			long pendingMetadataBytes = (long)pendingCapacity * (Unsafe.SizeOf<KeyValuePair<DataStorePartitionKey, Pending>>() + 3 * sizeof(int));
			return new(_index.Count, _blocks.Count, _pending.Count, _pendingBytes, _logicalBytes, _physicalBytes,
				_physicalBytes - _packedBytes, _metadataBytes, _index.Capacity * Unsafe.SizeOf<BlockRecordIndex.Entry>(),
				_flushCount, _compactionCount, _flushCopiedBytes, _compactionCopiedBytes, _admissionDenials, _budget.Usage.RetiredBytes, pendingCapacity, _metadataUpdates, handoffs, readers, pendingReads, pendingMetadataBytes);
		}
	}

	public bool TryGetValue(DataStorePartitionKey key, out DataStorePartitionValue value)
	{
		Block block;
		Row row;
		int cohort = -1;
		bool lockTaken = false;
		try
		{
			if (_options.HandoffOnlyOnContention)
			{
				// An unregistered reader never queues on the store lock. Either it owns the lock
				// before a publisher can acquire it, or it registers before the blocking Enter.
				lockTaken = _gate.TryEnter();
				if (!lockTaken)
				{
					BeforeContendedReadAdmission?.Invoke();
				}
			}
			if (!lockTaken)
			{
				cohort = _readerHandoff?.Enter() ?? -1;
			}
			AfterReadAdmission?.Invoke();
			if (!lockTaken)
			{
				_gate.Enter();
				lockTaken = true;
			}
			if (_pending.TryGetValue(key, out Pending pending))
			{
				if (pending.Payload == null)
				{
					value = default;
					return false;
				}
				value = new(pending.Payload!, pending.Finalized, new DateTime(pending.Ticks, DateTimeKind.Utc));
				return true;
			}
			if (!_index.TryGetValue(key, out Location location))
			{
				value = default;
				return false;
			}
			block = _blocks[location.BlockId];
			row = block.Rows[location.Row];
			// Capture ownership before dropping the metadata lock. Published arrays are never pooled or reused.
			block.Acquire();
		}
		finally
		{
			if (lockTaken)
			{
				_gate.Exit();
			}
			// Handoff waits for metadata/value capture only. Payload copies retain their block independently.
			if (cohort >= 0)
			{
				_readerHandoff!.Exit(cohort);
			}
		}
		try
		{
			AfterReadCapture?.Invoke();
			value = new(block.Payload.AsSpan(row.Offset, row.Length).ToArray(), row.Finalized, new DateTime(row.Ticks, DateTimeKind.Utc));
			return true;
		}
		finally
		{
			block.Release();
		}
	}

	internal ReadLease? CaptureRead(DataStorePartitionKey key)
	{
		Block block;
		Row row;
		BlockPayloadRow? payloadRow;
		ReadOnlyMemory<byte> header;
		int cohort = -1;
		bool lockTaken = false;
		try
		{
			if (_options.HandoffOnlyOnContention)
			{
				// An unregistered reader never queues on the store lock. Either it owns the lock
				// before a publisher can acquire it, or it registers before the blocking Enter.
				lockTaken = _gate.TryEnter();
				if (!lockTaken)
				{
					BeforeContendedReadAdmission?.Invoke();
				}
			}
			if (!lockTaken)
			{
				cohort = _readerHandoff?.Enter() ?? -1;
			}
			AfterReadAdmission?.Invoke();
			if (!lockTaken)
			{
				_gate.Enter();
				lockTaken = true;
			}
			if (_pending.TryGetValue(key, out Pending pending))
			{
				if (pending.Payload == null)
				{
					return null;
				}
				return new ReadLease(new DataStorePartitionValue(pending.Payload!, pending.Finalized, new DateTime(pending.Ticks, DateTimeKind.Utc)), pending.Payload.AsMemory(0, Math.Min(pending.Payload.Length, _options.PayloadHeaderLength)));
			}
			if (!_index.TryGetValue(key, out Location location))
			{
				return null;
			}
			block = _blocks[location.BlockId];
			row = block.Rows[location.Row];
			payloadRow = block.PayloadRows?[location.Row];
			header = block.Headers != null ? block.Headers.AsMemory(location.Row * _options.PayloadHeaderLength, _options.PayloadHeaderLength)
				: block.Payload.AsMemory(row.Offset, Math.Min(row.Length, _options.PayloadHeaderLength));
			// Capture ownership before dropping the metadata lock. Published arrays are never pooled or reused.
			block.Acquire();
		}
		finally
		{
			if (lockTaken)
			{
				_gate.Exit();
			}
			// Handoff waits for metadata/value capture only. Payload copies retain their block independently.
			if (cohort >= 0)
			{
				_readerHandoff!.Exit(cohort);
			}
		}
		return new ReadLease(this, block, row, payloadRow, header);
	}

	public long Upsert(DataStorePartitionKey key, DataStorePartitionValue value, bool deferMerge = false)
		=> UpsertCore(key, value, deferMerge, false, null);

	private long UpsertCore(DataStorePartitionKey key, DataStorePartitionValue value, bool deferMerge, bool payloadMatches, BlockPayloadStorage.PayloadFile? prepared, BlockPayloadRow preparedRow = default, byte[]? preparedHeader = null)
	{
		byte[] payload = value.GetFirstRow();
		long delta;
		lock (_gate)
		{
			bool hadPending = _pending.TryGetValue(key, out Pending oldPending);
			bool wasPendingValue = oldPending.Payload != null;
			Location previous = default;
			bool exists = wasPendingValue || _index.TryGetValue(key, out previous);
			long previousSize = 0;
			if (exists)
			{
				ReadOnlySpan<byte> resident;
				bool canCompare = true;
				long ticks;
				bool finalized;
				if (previous.BlockId == 0)
				{
					resident = oldPending.Payload;
					ticks = oldPending.Ticks;
					finalized = oldPending.Finalized;
				}
				else
				{
					Block block = _blocks[previous.BlockId];
					Row row = block.Rows[previous.Row];
					canCompare = block.IsResident;
					resident = canCompare ? block.Payload.AsSpan(row.Offset, row.Length) : default;
					previousSize = row.Length;
					ticks = row.Ticks;
					finalized = row.Finalized;
				}
				if (payloadMatches || (canCompare && resident.SequenceEqual(payload)))
				{
					if (ticks == value.LastLogWriteTimeUtc.Ticks && finalized == value.IsFinalized)
					{
						return 0;
					}
					long metadataVersion = checked(_version + 1);
					if (previous.BlockId == 0)
					{
						// Invalidate any captured pending version, keeping the existing payload buffer.
						_pending[key] = oldPending with { Ticks = value.LastLogWriteTimeUtc.Ticks, Finalized = value.IsFinalized, Version = metadataVersion };
					}
					else
					{
						Block block = _blocks[previous.BlockId];
						block.Rows[previous.Row] = block.Rows[previous.Row] with { Ticks = value.LastLogWriteTimeUtc.Ticks, Finalized = value.IsFinalized };
					}
					_version = metadataVersion;
					_metadataUpdates++;
					return 0; // Metadata neither invalidates payload nor advances the packing cadence.
				}
				if (canCompare)
				{
					previousSize = resident.Length;
				}
			}
			if (!exists)
			{
				EnsureRecordCapacity();
			}
			// Values above the packing target own a dedicated one-row block. No extra payload copy or
			// impossible scratch reservation is needed, and the pending limit does not cap valid record sizes.
			if (_options.MaxPendingBytes != long.MaxValue && payload.LongLength > Math.Min(_options.MaxPendingBytes, _options.TargetBlockBytes))
			{
				long directVersion = checked(_version + 1);
				if (UsesPayloadFiles && prepared == null)
				{
					throw new InvalidOperationException("Oversized paged writes require asynchronous admission.");
				}
				BlockPayloadRow[]? payloadRows = prepared == null ? null : new[] { preparedRow };
				Row[] directRows = new Row[1];
				directRows[0] = new(key, value.LastLogWriteTimeUtc.Ticks, 0, payload.Length, value.IsFinalized);
				Block direct = new(Interlocked.Increment(ref s_nextBlockId), prepared == null ? payload : null,
					directRows, _budget, prepared, payloadRows, preparedHeader);
				direct.LiveRows = 1;
				direct.LiveBytes = payload.Length;
				AddBlock(direct);
				try
				{
					_index.Set(key, new(direct.Id, 0));
				}
				catch
				{
					Retire(direct);
					throw;
				}
				_pending.Remove(key);
				AdjustPendingBytes(-(oldPending.Payload?.Length ?? 0));
				if (_pending.Count == 0)
				{
					_pendingSince = 0;
				}
				_packedBytes += payload.Length;
				if (exists && previous.BlockId != 0)
				{
					RemoveLive(previous);
				}
				delta = payload.Length - previousSize;
				_logicalBytes += delta;
				_version = directVersion;
				RefreshPackingPressure();
				return delta;
			}
			CheckPendingCapacity(key, payload.Length);
			// Any allocation happens before changing observable state. Versions are assigned under the same lock
			// as publication, so their order is the actual mutation order, including identical delete/reinsert cycles.
			if (!hadPending)
			{
				_pending.EnsureCapacity(_pending.Count + 1);
			}
			long version = checked(_version + 1);
			// Repeated writes already have a pending location. Avoid walking or modifying the packed directory
			// for every hot-key overwrite; the dictionary is the authoritative value until its version is packed.
			if (!wasPendingValue)
			{
				_index.Set(key, default);
			}
			_pending[key] = new(payload, value.LastLogWriteTimeUtc.Ticks, version, value.IsFinalized);
			_version = version;
			AdjustPendingBytes(payload.Length - (oldPending.Payload?.Length ?? 0));
			if (exists && previous.BlockId != 0)
			{
				RemoveLive(previous);
			}
			delta = payload.Length - previousSize;
			_logicalBytes += delta;
			_writes++;
			if (_pendingSince == 0)
			{
				_pendingSince = Stopwatch.GetTimestamp();
			}
			RefreshPackingPressure();
		}
		if (!deferMerge)
		{
			MergeIfDue();
		}
		return delta;
	}

	/// <summary>Early rejection before a foreground append; publication rechecks under the same store lock.</summary>
	internal void EnsureCanUpsert(DataStorePartitionKey key)
	{
		lock (_gate)
		{
			if (!_index.TryGetValue(key, out _))
			{
				EnsureRecordCapacity();
			}
		}
	}

	private void EnsureRecordCapacity()
	{
		if (_index.Count >= _options.MaxPartitionRecords - _reservedKeys.Count)
		{
			_coordinator?.RecordAdmission(_options.Table, "record_capacity");
			throw new PartitionCapacityException($"Block partition has reached its {_options.MaxPartitionRecords} record limit; retry after removing records or remediate partition capacity.");
		}
	}

	public long Remove(DataStorePartitionKey key, bool deferMerge = false)
	{
		long size;
		lock (_gate)
		{
			bool hadPending = _pending.TryGetValue(key, out Pending oldPending);
			Location previous = default;
			if (hadPending ? oldPending.Payload == null : !_index.TryGetValue(key, out previous))
			{
				return 0;
			}
			CheckPendingCapacity(key, 0);
			if (!hadPending)
			{
				_pending.EnsureCapacity(_pending.Count + 1);
			}
			long version = checked(_version + 1);
			size = previous.BlockId == 0 ? oldPending.Payload!.Length : _blocks[previous.BlockId].Rows[previous.Row].Length;
			// Keep a versioned tombstone until a captured flush can no longer publish the deleted version.
			_pending[key] = new(null, 0, version, false);
			_version = version;
			_index.Remove(key);
			AdjustPendingBytes(-(oldPending.Payload?.Length ?? 0));
			if (previous.BlockId != 0)
			{
				RemoveLive(previous);
			}
			_logicalBytes -= size;
			_writes++;
			if (_pendingSince == 0)
			{
				_pendingSince = Stopwatch.GetTimestamp();
			}
			RefreshPackingPressure();
		}
		if (!deferMerge)
		{
			MergeIfDue();
		}
		return -size;
	}

	private void RemoveLive(Location location)
	{
		Block block = _blocks[location.BlockId];
		int length = block.Rows[location.Row].Length;
		block.LiveBytes -= length;
		_packedBytes -= length;
		if (--block.LiveRows == 0 && !block.PublicationInProgress)
		{
			Retire(block);
		}
	}

	private void Retire(Block block)
	{
		_blocks.Remove(block.Id);
		_physicalBytes -= block.PayloadLength;
		_metadataBytes -= (block.Rows.LongLength * Unsafe.SizeOf<Row>()) + (long)(block.PayloadRows?.Length ?? 0) * Unsafe.SizeOf<BlockPayloadRow>() + (block.Headers?.LongLength ?? 0);
		block.Retire();
	}

	private bool FlushDue()
	{
		DataStoreSettings settings = _settings.CurrentValue;
		int floor = Math.Max(1, settings.PartitionMergeMinEntries);
		int threshold = Math.Clamp(_index.Count, floor, Math.Max(floor, settings.PartitionMergeMaxEntries));
		return _pending.Count != 0 && (_pending.Count >= Math.Max(1, _options.MaxPendingEntries / 2) || _pendingBytes >= Math.Max(1, _options.MaxPendingBytes / 2) || _writes >= threshold || (settings.PartitionMergeDeltaBytesBudget > 0 && _pendingBytes >= settings.PartitionMergeDeltaBytesBudget));
	}

	public bool IsFoldDue()
	{
		lock (_gate)
		{
			if (Stopwatch.GetTimestamp() < _retryAfter)
			{
				return false;
			}
			return _packingRequested || FlushDue();
		}
	}

	public long MergeIfDue()
	{
		if (!IsFoldDue())
		{
			return 0;
		}
		if (_coordinator != null)
		{
			lock (_gate)
			{
				RequestPacking(_packingRequested ? _flushTrigger : "cadence");
			}
		}
		else if (!UsesPayloadFiles)
		{
			CompleteResident(MaintainAsync(force: false, CancellationToken.None));
		}
		// Exact logical byte accounting happens at mutation publication; moving payload never changes it.
		return 0;
	}

	/// <summary>Includes retained pending capacity and interrupted handoffs after pending payloads have drained.</summary>
	internal bool HasReclamationWork
	{
		get
		{
			lock (_gate)
			{
				if (_pending.Count != 0 || _pending.EnsureCapacity(0) > 3 || (_readerHandoff?.HasPendingHandoff ?? false))
				{
					return true;
				}
				foreach (Block block in _blocks.Values)
				{
					if (block.LiveRows < block.Rows.Length)
					{
						return true;
					}
				}
				return false;
			}
		}
	}

	/// <summary>Scheduled packing and selective reclamation; concurrent newer work remains eligible for a later pass.</summary>
	internal async ValueTask<bool> ReclaimAsync(CancellationToken token)
	{
		long generation, request;
		lock (_gate)
		{
			generation = _generation;
			request = ++_reclaimRequestVersion;
		}
		try
		{
			bool complete = await MaintainAsync(force: true, token);
			if (!complete)
			{
				QueueReclamationRetry(generation);
			}
			else
			{
				lock (_gate)
				{
					if (_generation == generation && _reclaimRequestVersion == request)
					{
						_reclaimRequested = _reclaimAgain = false;
						_reclaimCandidates = null;
					}
				}
			}
			return complete;
		}
		catch
		{
			QueueReclamationRetry(generation);
			throw;
		}
	}

	/// <summary>Standalone test/benchmark entry point for the same reclamation policy.</summary>
	internal bool Drain(CancellationToken token = default) => Reclaim(token);
	internal bool Reclaim(CancellationToken token)
	{
		if (UsesPayloadFiles)
		{
			throw new InvalidOperationException("Paged maintenance requires the asynchronous API.");
		}
		return CompleteResident(ReclaimAsync(token));
	}
	internal ValueTask<bool> DrainAsync(CancellationToken token = default) => ReclaimAsync(token);

	private bool CompleteResident(ValueTask<bool> operation)
	{
		if (UsesPayloadFiles)
		{
			throw new InvalidOperationException("Paged maintenance requires the asynchronous API.");
		}
		// The resident path has no asynchronous I/O; legacy standalone callers retain their synchronous API.
		return operation.GetAwaiter().GetResult();
	}

	private async ValueTask<bool> MaintainAsync(bool force, CancellationToken token)
	{
		if (!_maintenance.TryEnter())
		{
			return false;
		}
		try
		{
			if (_readerHandoff?.HasPendingHandoff ?? false)
			{
				_readerHandoff.Wait(token);
			}
			long generation, version, writes;
			bool flush;
			lock (_gate)
			{
				generation = _generation;
				version = _version;
				writes = _writes;
				flush = force || _packingRequested || FlushDue();
				_flushTrigger = force ? "schedule" : _packingRequested ? _flushTrigger : "cadence";
			}
			if (flush)
			{
				while (true)
				{
					token.ThrowIfCancellationRequested();
					BlockOperationResult result = await FlushBlockAsync(generation, version, Timeout.InfiniteTimeSpan, token);
					if (!result.Progress)
					{
						return false;
					}
					if (result.Finished)
					{
						break;
					}
				}
				lock (_gate)
				{
					if (_generation == generation)
					{
						_writes = Math.Max(0, _writes - writes);
						// Reuse pending capacity across ordinary packing passes. Scheduled reclamation releases
						// the peak batch capacity; Clear also replaces the dictionary during partition retirement.
						if (_pending.Count == 0)
						{
							_pending.Clear();
							if (force)
							{
								_pending.TrimExcess();
							}
							_pendingSince = 0;
							_packingRequested = false;
						}
					}
				}
			}
			if (!force)
			{
				return true;
			}
			long[] candidates;
			lock (_gate)
			{
				candidates = new long[_blocks.Count];
				_blocks.Keys.CopyTo(candidates, 0);
			}
			foreach (long id in candidates)
			{
				token.ThrowIfCancellationRequested();
				if (!(await CompactBlockAsync(id, generation, Timeout.InfiniteTimeSpan, token)).Finished)
				{
					return false;
				}
			}
			return true;
		}
		catch
		{
			DelayRetry();
			throw;
		}
		finally
		{
			_maintenance.Exit();
		}
	}

	private void DelayRetry()
	{
		lock (_gate)
		{
			_retryAfter = Stopwatch.GetTimestamp() + (long)(_options.RetryDelay.TotalSeconds * Stopwatch.Frequency);
		}
	}

	private BlockMaintenanceBudget.Lease? Reserve(long bytes)
	{
		BlockMaintenanceBudget.Lease? lease = _budget.TryReserve(bytes);
		if (lease == null)
		{
			_admissionDenials++;
			_coordinator?.RecordDenial(_options.Table);
			DelayRetry();
		}
		return lease;
	}

	private readonly record struct BlockOperationResult(bool Progress, bool Finished, bool HandoffPending = false);

	private bool WaitForReaders(TimeSpan waitLimit, CancellationToken token) => _readerHandoff?.TryWait(waitLimit, token) ?? true;

	private async ValueTask<BlockOperationResult> FlushBlockAsync(long generation, long throughVersion, TimeSpan waitLimit, CancellationToken token)
	{
		KeyValuePair<DataStorePartitionKey, Pending>[] captured;
		BlockMaintenanceBudget.Lease? reservation;
		int payloadBytes = 0, rows = 0;
		string trigger;
		bool finished = false;
		lock (_gate)
		{
			trigger = _flushTrigger;
			if (_generation != generation)
			{
				finished = true;
				return new(true, finished);
			}
			int count = 0;
			foreach (Pending pending in _pending.Values)
			{
				if (pending.Version > throughVersion)
				{
					continue;
				}
				int length = pending.Payload?.Length ?? 0;
				if (count > 0 && (count == _options.MaxBlockRecords || (long)payloadBytes + length > _options.TargetBlockBytes))
				{
					break;
				}
				payloadBytes = checked(payloadBytes + length);
				if (pending.Payload != null)
				{
					rows++;
				}
				count++;
			}
			if (count == 0)
			{
				finished = true;
				return new(true, finished);
			}
			// Include captured input ownership (a concurrent overwrite can drop the original dictionary reference),
			// the output payload, and both metadata arrays, before allocating any of them.
			reservation = Reserve((UsesPayloadFiles ? 1L : 2L) * payloadBytes + (long)count * Unsafe.SizeOf<KeyValuePair<DataStorePartitionKey, Pending>>() + (long)rows * (Unsafe.SizeOf<Row>() + (UsesPayloadFiles ? Unsafe.SizeOf<BlockPayloadRow>() + _options.PayloadHeaderLength : 0)));
			if (reservation == null)
			{
				return new(false, finished);
			}
			try
			{
				captured = new KeyValuePair<DataStorePartitionKey, Pending>[count];
				int i = 0;
				foreach (KeyValuePair<DataStorePartitionKey, Pending> pair in _pending)
				{
					if (pair.Value.Version <= throughVersion)
					{
						captured[i++] = pair;
					}
					if (i == count)
					{
						break;
					}
				}
			}
			catch
			{
				reservation.Dispose();
				throw;
			}
		}
		using (reservation)
		{
			long started = Stopwatch.GetTimestamp();
			long bytesCopied = 0;
			bool published = false, anyPublished = false, handoffPending = false;
			Block? block = null;
			try
			{
				byte[]? payload = UsesPayloadFiles ? null : new byte[payloadBytes];
				await using BlockPayloadStorage.Writer? writer = UsesPayloadFiles ? await _payloadStorage!.CreateAsync(payloadBytes, _residentPayload, token) : null;
				BlockPayloadRow[]? payloadRows = UsesPayloadFiles ? new BlockPayloadRow[rows] : null;
				byte[]? headers = UsesPayloadFiles ? new byte[checked(rows * _options.PayloadHeaderLength)] : null;
				Row[] packed = new Row[rows];
				int offset = 0, rowIndex = 0;
				foreach ((DataStorePartitionKey key, Pending pending) in captured)
				{
					token.ThrowIfCancellationRequested();
					if (pending.Payload == null)
					{
						continue;
					}
					if (writer != null)
					{
						CopyPayloadHeader(pending.Payload, pending.Payload.Length, headers!.AsSpan(rowIndex * _options.PayloadHeaderLength, _options.PayloadHeaderLength));
						payloadRows![rowIndex] = new(BlockPayloadChecksum.Compute(pending.Payload));
						await writer.Stream.WriteAsync(pending.Payload, token);
					}
					else
					{
						pending.Payload.CopyTo(payload!, offset);
					}
					packed[rowIndex++] = new(key, pending.Ticks, offset, pending.Payload.Length, pending.Finalized);
					offset += pending.Payload.Length;
					bytesCopied += pending.Payload.Length;
				}
				BlockPayloadStorage.PayloadFile? file = writer != null ? await writer.CompleteAsync(token) : null;
				block = new(Interlocked.Increment(ref s_nextBlockId), payload, packed, _budget, file, payloadRows, headers) { ScratchCoverage = reservation };
				BeforeFlushPublish?.Invoke();
				rowIndex = 0;
				for (int start = 0; start < captured.Length;)
				{
					int end = start + Math.Min(_options.MaxPublishRecords, captured.Length - start);
					lock (_gate)
					{
						token.ThrowIfCancellationRequested();
						if (_generation != generation)
						{
							finished = true;
							return new(true, finished);
						}
						if (start == 0)
						{
							AddBlock(block);
							block.PublicationInProgress = true;
						}
						for (int i = start; i < end; i++)
						{
							(DataStorePartitionKey key, Pending pending) = captured[i];
							int packedRow = pending.Payload != null ? rowIndex++ : -1;
							if (!_pending.TryGetValue(key, out Pending current) || current.Version != pending.Version)
							{
								continue;
							}
							if (pending.Payload != null)
							{
								_index.Set(key, new(block.Id, packedRow)); // updates an existing slot; no page allocation
								block.LiveBytes += pending.Payload.Length;
								block.LiveRows++;
								_packedBytes += pending.Payload.Length;
								AdjustPendingBytes(-pending.Payload.Length);
							}
							_pending.Remove(key);
						}
						anyPublished = true;
						if (end == captured.Length)
						{
							_flushCount++;
							published = true;
						}
					}
					start = end;
					if (start < captured.Length)
					{
						BetweenFlushPublishBatches?.Invoke();
					}
					// Finish the copied block after a timeout; the next operation must drain the handoff.
					if (!handoffPending && !WaitForReaders(waitLimit, token))
					{
						handoffPending = true;
					}
				}
				return new(true, finished, handoffPending);
			}
			finally
			{
				lock (_gate)
				{
					FinishPublication(block, generation);
					RefreshPackingPressure();
					_flushCopiedBytes += bytesCopied;
				}
				RecordOperation("flush", trigger, bytesCopied, started, published, anyPublished);
			}
		}
	}

	// Called under _gate on success, cancellation or failure. Published rows remain valid and the
	// remainder stays pending/in the source for retry. Clear already retires the previous generation.
	// The scratch lease owns all builder arrays until this cleanup finishes, including across Clear.
	private void FinishPublication(Block? block, long generation)
	{
		if (block != null && (!_blocks.TryGetValue(block.Id, out Block? current) || !ReferenceEquals(current, block)))
		{
			block.Retire();
			return;
		}
		if (block != null && _generation == generation && block.PublicationInProgress)
		{
			block.PublicationInProgress = false;
			if (block.LiveRows == 0)
			{
				Retire(block);
			}
		}
	}

	private void AdjustPendingBytes(long delta)
	{
		_pendingBytes += delta;
		_residentPayload.Add(delta);
	}

	private void AddBlock(Block block)
	{
		_blocks.Add(block.Id, block);
		block.TrackResidentPayload(_residentPayload);
		_physicalBytes += block.PayloadLength;
		_metadataBytes += (block.Rows.LongLength * Unsafe.SizeOf<Row>()) + (long)(block.PayloadRows?.Length ?? 0) * Unsafe.SizeOf<BlockPayloadRow>() + (block.Headers?.LongLength ?? 0);
	}

	private async ValueTask<BlockOperationResult> CompactBlockAsync(long id, long generation, TimeSpan waitLimit, CancellationToken token)
	{
		Block source;
		BlockMaintenanceBudget.Lease? reservation;
		int[] selected;
		Row[] rows;
		int payloadBytes;
		string trigger;
		lock (_gate)
		{
			trigger = _flushTrigger;
			if (_generation != generation || !_blocks.TryGetValue(id, out source!)
				|| source.LiveRows == source.Rows.Length)
			{
				return new(true, true);
			}
			payloadBytes = checked((int)source.LiveBytes);
			reservation = Reserve(source.Size + payloadBytes + (long)source.LiveRows * (Unsafe.SizeOf<Row>() + sizeof(int) + (UsesPayloadFiles ? Unsafe.SizeOf<BlockPayloadRow>() + _options.PayloadHeaderLength : 0)));
			if (reservation == null)
			{
				return new(false, false);
			}
			try
			{
				selected = new int[source.LiveRows];
				rows = new Row[source.LiveRows];
				int next = 0;
				for (int i = 0; i < source.Rows.Length; i++)
				{
					if (_index.TryGetValue(source.Rows[i].Key, out Location current) && current == new Location(id, i))
					{
						selected[next] = i;
						rows[next++] = source.Rows[i];
					}
				}
				Debug.Assert(next == selected.Length);
				source.ScratchCoverage = reservation;
				source.Acquire();
			}
			catch
			{
				reservation.Dispose();
				throw;
			}
		}
		using (reservation)
		{
			long started = Stopwatch.GetTimestamp();
			long bytesCopied = 0;
			bool published = false, anyPublished = false, handoffPending = false;
			Block? replacement = null;
			try
			{
				byte[]? payload = UsesPayloadFiles ? null : new byte[payloadBytes];
				await using BlockPayloadStorage.Writer? writer = UsesPayloadFiles ? await _payloadStorage!.CreateAsync(payloadBytes, _residentPayload, token) : null;
				BlockPayloadRow[]? payloadRows = UsesPayloadFiles ? new BlockPayloadRow[rows.Length] : null;
				byte[]? headers = UsesPayloadFiles ? new byte[checked(rows.Length * _options.PayloadHeaderLength)] : null;
				int offset = 0;
				for (int i = 0; i < selected.Length; i++)
				{
					token.ThrowIfCancellationRequested();
					Row row = rows[i];
					if (writer != null)
					{
						byte[] bytes = source.IsResident ? source.Payload.AsSpan(row.Offset, row.Length).ToArray()
							: await _payloadStorage!.ReadAsync(source.File!, row.Offset, row.Length, source.PayloadRows![selected[i]].Checksum, false, token);
						CopyPayloadHeader(bytes, bytes.Length, headers!.AsSpan(i * _options.PayloadHeaderLength, _options.PayloadHeaderLength));
						payloadRows![i] = source.PayloadRows?[selected[i]] ?? new(BlockPayloadChecksum.Compute(bytes));
						await writer.Stream.WriteAsync(bytes, token);
					}
					else
					{
						source.Payload.AsSpan(row.Offset, row.Length).CopyTo(payload!.AsSpan(offset));
					}
					rows[i] = row with { Offset = offset };
					offset += row.Length;
					bytesCopied += row.Length;
				}
				BlockPayloadStorage.PayloadFile? file = writer != null ? await writer.CompleteAsync(token) : null;
				replacement = new(Interlocked.Increment(ref s_nextBlockId), payload, rows, _budget, file, payloadRows, headers) { ScratchCoverage = reservation };
				BeforeCompactionPublish?.Invoke();
				for (int start = 0; start < rows.Length;)
				{
					int end = start + Math.Min(_options.MaxPublishRecords, rows.Length - start);
					lock (_gate)
					{
						token.ThrowIfCancellationRequested();
						if (_generation != generation)
						{
							return new(true, true);
						}
						if (start == 0)
						{
							AddBlock(replacement);
							replacement.PublicationInProgress = true;
						}
						for (int i = start; i < end; i++)
						{
							Location expected = new(id, selected[i]);
							if (!_index.TryGetValue(rows[i].Key, out Location current) || current != expected)
							{
								continue;
							}
							// Carry the latest metadata while publishing each batch; earlier batches are
							// already authoritative and can independently receive metadata updates.
							Row latest = source.Rows[selected[i]];
							rows[i] = rows[i] with { Ticks = latest.Ticks, Finalized = latest.Finalized };
							_index.Set(rows[i].Key, new(replacement.Id, i));
							replacement.LiveBytes += rows[i].Length;
							replacement.LiveRows++;
							_packedBytes += rows[i].Length;
							RemoveLive(expected);
						}
						anyPublished = true;
						if (end == rows.Length)
						{
							_compactionCount++;
							published = true;
						}
					}
					start = end;
					if (start < rows.Length)
					{
						BetweenCompactionPublishBatches?.Invoke();
					}
					// Finish the copied block after a timeout; the next operation must drain the handoff.
					if (!handoffPending && !WaitForReaders(waitLimit, token))
					{
						handoffPending = true;
					}
				}
				return new(true, true, handoffPending);
			}
			finally
			{
				source.Release();
				lock (_gate)
				{
					FinishPublication(replacement, generation);
					_compactionCopiedBytes += bytesCopied;
				}
				RecordOperation("compaction", trigger, bytesCopied, started, published, anyPublished);
			}
		}
	}

	private void RecordOperation(string operation, string trigger, long bytes, long started, bool published, bool anyPublished)
	{
		KeyValuePair<string, object?> tag = new("operation", operation);
		KeyValuePair<string, object?> outcome = new("outcome", published ? "published" : anyPublished ? "partial" : "abandoned");
		TagList tags = new() { tag, outcome, { "datastore.table_type", _options.Table }, { "trigger", trigger }, { "engine", "Block" } };
		s_copiedBytes.Record(bytes, tags);
		s_duration.Record(Stopwatch.GetElapsedTime(started).TotalSeconds, tags);
	}

	public void Clear()
	{
		BlockRecordIndex index = new(_options.MaxPartitionRecords);
		Dictionary<long, Block> blocks = new();
		Dictionary<DataStorePartitionKey, Pending> pending = new();
		lock (_gate)
		{
			foreach (Block block in _blocks.Values)
			{
				block.Retire();
			}
			_index = index;
			_blocks = blocks;
			_pending = pending;
			_generation++;
			_spareWriteReservation = null;
			_reservedKeys.Clear();
			_reservedDirectBytes = _reservedBytes = _reservedEntries = _activeReservations = 0;
			_pendingSince = 0;
			_packingRequested = _packingPressure = _reclaimRequested = _reclaimAgain = false;
			_reclaimCandidates = null;
			_coordinator?.Forget(this);
			LastBulkLoad = null;
			AdjustPendingBytes(-_pendingBytes);
			_logicalBytes = _packedBytes = _physicalBytes = _metadataBytes = _writes = _retryAfter = 0;
		}
	}

	public IEnumerable<DataStorePartitionKey> EnumerateKeys() => EnumerateKeys(null);

	/// <summary>Partition scans follow replacements at page boundaries without retaining detached blocks.</summary>
	internal IEnumerable<DataStorePartitionKey> EnumerateKeys(Func<BlockPartitionStore>? current)
	{
		BlockRecordIndex.Entry[] page = new BlockRecordIndex.Entry[BlockRecordIndex.PageSize];
		DataStorePartitionKey? after = null;
		while (true)
		{
			int count;
			BlockPartitionStore store;
			do
			{
				store = current?.Invoke() ?? this;
				lock (store._gate)
				{
					count = store._index.CopyNext(after, page);
				}
			} while (current != null && !ReferenceEquals(store, current()));
			if (count == 0)
			{
				yield break;
			}
			for (int i = 0; i < count; i++)
			{
				yield return page[i].Key;
			}
			after = page[count - 1].Key;
		}
	}

	public IEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> Enumerate()
	{
		// Weakly consistent, ordered and duplicate-free. A suspended iterator holds a bounded key page and the
		// last materialized value; it does not pin the partition's blocks or prevent maintenance publication.
		foreach (DataStorePartitionKey key in EnumerateKeys())
		{
			if (TryGetValue(key, out DataStorePartitionValue value))
			{
				yield return (key, value);
			}
		}
	}
}

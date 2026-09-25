// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Buffers;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Numerics;
using System.Runtime.CompilerServices;
using System.Runtime.Intrinsics;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;

namespace Jupiter.DataStore;

/// <summary>
/// Storage backend for a single DataStore partition's in-memory records.
/// </summary>
internal interface IPartitionRecordStore
{
	bool TryGetValue(DataStorePartitionKey key, out DataStorePartitionValue value);

	/// <summary>Inserts or replaces a value. Returns the change in tracked byte size (newSize - previousSize).</summary>
	/// <param name="key">Key to write.</param>
	/// <param name="value">Value to store under it.</param>
	/// <param name="deferMerge">
	/// Count the write towards the fold cadence but leave the fold itself to a later <see cref="MergeIfDue"/>. A fold
	/// rebuilds the whole partition and takes seconds on a multi gigabyte one, so a caller holding a lock other
	/// writers need must never perform one inline. This suppresses every fold trigger, the memory bound included -
	/// a deferring caller keeps the pending set in check by watching <see cref="IsFoldDue"/> and folding through
	/// <see cref="MergeIfDue"/> once it has let its lock go.
	/// </param>
	long Upsert(DataStorePartitionKey key, DataStorePartitionValue value, bool deferMerge = false);

	/// <summary>Removes a value if present. Returns the (negative) change in tracked byte size, or 0 if absent.</summary>
	/// <param name="key">Key to remove.</param>
	/// <param name="deferMerge">See <see cref="Upsert"/>.</param>
	long Remove(DataStorePartitionKey key, bool deferMerge = false);

	/// <summary>
	/// Performs a fold that <see cref="Upsert"/> or <see cref="Remove"/> deferred, if one has since come due.
	/// Returns any byte accounting correction the fold produced, or 0 if nothing was folded. Cheap and safe to call
	/// when no fold is due, and safe to call concurrently - at most one thread ever folds.
	/// </summary>
	long MergeIfDue();

	/// <summary>
	/// True when a fold has come due by ANY of the store's limits, so a deferring caller should stop deferring and
	/// fold. Deliberately not just the memory bound: a deferring caller suppresses every trigger, so if this only
	/// tracked bytes then disabling the byte budget would leave a long replay with no bound at all. Cheap enough to
	/// test per entry in a replay loop. Always false for a store that holds no pending set.
	/// </summary>
	bool IsFoldDue();

	/// <summary>
	/// Fills an EMPTY store from a log replay in one pass, applying the entries in the order they arrive with the last
	/// write for a key winning - the same semantics as feeding them through <see cref="Upsert"/> and
	/// <see cref="Remove"/> one at a time, but without paying to reorganise the store once per few thousand entries.
	/// An entry whose value <see cref="DataStorePartitionValue.IsDeleted"/> is a tombstone and removes the key.
	/// Returns the total tracked byte size of the loaded contents, so the caller can set its accounting in one step.
	///
	/// All or nothing: if <paramref name="entries"/> faults part way through, the store is left untouched and empty, so
	/// the caller - which has not applied the returned byte total either - can simply retry the load.
	///
	/// Throws if the store is not empty - the caller must own the store outright for the duration of the load, as this
	/// bypasses the incremental accounting a live partition relies on.
	/// </summary>
	Task<long> BulkLoadAsync(IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> entries);

	void Clear();

	IEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> Enumerate();

	/// <summary>Enumerates the same keys as <see cref="Enumerate"/> without materializing payloads.</summary>
	IEnumerable<DataStorePartitionKey> EnumerateKeys();

	bool IsEmpty { get; }

	int Count { get; }

	/// <summary>
	/// How many snapshot merges this store has performed over its lifetime. Zero for stores that do not merge.
	/// Sampled either side of a bulk load to report how much rebuilding a hydration cost.
	/// </summary>
	long MergeCount { get; }
}

/// <summary>
/// The legacy partition store: a ConcurrentDictionary of boxed <see cref="DataStorePartitionValue"/>.
/// Handles any record type (including multi-row sort-key values).
/// Used for every table when CompactPartitionsEnabled is off, and always for any sort-key table.
/// </summary>
internal sealed class DictionaryRecordStore : IPartitionRecordStore
{
	private readonly ConcurrentDictionary<DataStorePartitionKey, DataStorePartitionValue> _values
		= new ConcurrentDictionary<DataStorePartitionKey, DataStorePartitionValue>(Environment.ProcessorCount, capacity: 4096);

	/// <summary>This store holds records in a dictionary and never merges, so there is nothing to report.</summary>
	public long MergeCount => 0;

	public bool TryGetValue(DataStorePartitionKey key, out DataStorePartitionValue value) => _values.TryGetValue(key, out value);

	/// <inheritdoc/>
	/// <remarks><paramref name="deferMerge"/> is ignored - this store has no snapshot and so never folds.</remarks>
	public long Upsert(DataStorePartitionKey key, DataStorePartitionValue value, bool deferMerge = false)
	{
		long previousSize = 0;
		_values.AddOrUpdate(key, value, (_, existing) =>
		{
			previousSize = existing.Size;
			return value;
		});
		return value.Size - previousSize;
	}

	/// <inheritdoc/>
	/// <remarks><paramref name="deferMerge"/> is ignored - this store has no snapshot and so never folds.</remarks>
	public long Remove(DataStorePartitionKey key, bool deferMerge = false)
	{
		if (_values.TryRemove(key, out DataStorePartitionValue removed))
		{
			return -removed.Size;
		}
		return 0;
	}

	/// <summary>This store never defers a fold because it never performs one.</summary>
	public long MergeIfDue() => 0;

	/// <summary>This store holds no pending set, so there is nothing to bound.</summary>
	public bool IsFoldDue() => false;

	public void Clear() => _values.Clear();

	/// <inheritdoc/>
	/// <remarks>
	/// This store has no snapshot to rebuild, so there is nothing to save by resolving the replay up front - but it is
	/// resolved anyway to keep the all-or-nothing contract: applying entries as they arrive would leave a half loaded
	/// store behind if the log enumeration faulted, which the caller could then neither account for nor retry.
	/// </remarks>
	public async Task<long> BulkLoadAsync(IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> entries)
	{
		if (!IsEmpty)
		{
			throw new InvalidOperationException("Bulk loading a partition store that already holds records would lose those records.");
		}

		Dictionary<DataStorePartitionKey, DataStorePartitionValue> resolved = new Dictionary<DataStorePartitionKey, DataStorePartitionValue>();
		await foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in entries)
		{
			if (value.IsDeleted())
			{
				resolved.Remove(key);
				continue;
			}

			resolved[key] = value;
		}

		// nothing above this line touched the store, so a faulted replay leaves it empty and the caller can retry
		long trackedBytes = 0;
		foreach (KeyValuePair<DataStorePartitionKey, DataStorePartitionValue> pair in resolved)
		{
			_values[pair.Key] = pair.Value;
			trackedBytes += pair.Value.Size;
		}

		return trackedBytes;
	}

	public IEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> Enumerate()
	{
		foreach (KeyValuePair<DataStorePartitionKey, DataStorePartitionValue> pair in _values)
		{
			yield return (pair.Key, pair.Value);
		}
	}

	public IEnumerable<DataStorePartitionKey> EnumerateKeys()
	{
		foreach (KeyValuePair<DataStorePartitionKey, DataStorePartitionValue> pair in _values)
		{
			yield return pair.Key;
		}
	}

	public bool IsEmpty => _values.IsEmpty;

	public int Count => _values.Count;
}

/// <summary>
/// A pointer-free, columnar in-memory store for a single partition of single-value records (Blob, Cid, Ref).
///
/// The bulk of the data lives in an immutable <see cref="Snapshot"/> made of a handful of large primitive arrays
/// The write path is lock-free: recent writes land in a <see cref="ConcurrentDictionary{TKey,TValue}"/> delta
/// layered over the snapshot, with no per-write copying. When the delta reaches the (adaptive) merge cadence it is folded into a
/// freshly built snapshot. That merge runs on a single thread that does NOT block concurrent readers or writers:
/// it builds the new snapshot, publishes it with one volatile reference swap, then removes only the folded keys
/// from the delta with a value-matched remove so any write that landed mid-merge keeps its newer value.
/// </summary>
internal sealed class CompactPartitionStore : IPartitionRecordStore
{
	private static readonly Histogram<long> s_spoolBytes = DataStoreTelemetry.Meter.CreateHistogram<long>("jupiter.datastore.rebuild.spool_bytes", "By");
	private static readonly Histogram<long> s_survivingBytes = DataStoreTelemetry.Meter.CreateHistogram<long>("jupiter.datastore.rebuild.surviving_payload_bytes", "By");
	private static readonly Histogram<double> s_stagingDuration = DataStoreTelemetry.Meter.CreateHistogram<double>("jupiter.datastore.rebuild.staging_duration", "s");
	private static readonly Histogram<double> s_packingDuration = DataStoreTelemetry.Meter.CreateHistogram<double>("jupiter.datastore.rebuild.packing_duration", "s");

	/// <summary>
	/// log2 of the snapshot payload chunk size (16 MB). Chunking is what lets a partition hold more than
	/// <see cref="Array.MaxLength"/> of payload; 16 MB keeps individual allocations modest while making a record
	/// that straddles a chunk boundary rare. Only tests override it, to exercise the straddling path.
	/// </summary>
	private const int DefaultPayloadChunkShift = 24;

	private readonly IOptionsMonitor<DataStoreSettings> _settings;
	private readonly int _payloadChunkShift;

	private readonly ConcurrentDictionary<DataStorePartitionKey, DeltaEntry> _delta = new ConcurrentDictionary<DataStorePartitionKey, DeltaEntry>(Environment.ProcessorCount, capacity: 1024);

	private volatile Snapshot _snapshot = Snapshot.Empty;

	private readonly Lock _mergeLock = new Lock();

	private int _writesSinceMerge;
	/// <summary>
	/// Running total of the payload bytes the delta holds, maintained per write so the fold decision costs nothing.
	/// Best effort: two writes racing on one key can leave it slightly off, which only shifts when a fold happens.
	/// Every fold resets it to the exact remaining total, so drift cannot accumulate.
	/// </summary>
	private long _deltaBytes;
	private long _reportedBytes;
	private long _mergeCount;

	/// <param name="settings">
	/// Read live rather than captured at construction, so the fold limits can be retuned in a running process. Both
	/// are consulted per fold decision, so a changed value takes effect on the next write.
	/// </param>
	/// <param name="payloadChunkShift">
	/// Test seam: shrinks the payload chunk so a test can exercise records that straddle a boundary. Unlike the fold
	/// limits this is NOT configuration - a built snapshot addresses its payload by this shift, so it cannot change
	/// under a partition that already holds one.
	/// </param>
	public CompactPartitionStore(IOptionsMonitor<DataStoreSettings> settings, int payloadChunkShift = DefaultPayloadChunkShift)
	{
		// an upper bound of 30 keeps a chunk inside Array.MaxLength; the floor only needs to be big enough to be sane
		if (payloadChunkShift < 4 || payloadChunkShift > 30)
		{
			throw new ArgumentOutOfRangeException(nameof(payloadChunkShift));
		}
		_settings = settings;
		_payloadChunkShift = payloadChunkShift;
	}

	public bool IsEmpty => Count == 0;

	/// <inheritdoc/>
	public long MergeCount => Interlocked.Read(ref _mergeCount);

	public int Count
	{
		get
		{
			Snapshot snapshot = _snapshot;
			int count = snapshot.Count;
			foreach (KeyValuePair<DataStorePartitionKey, DeltaEntry> pair in _delta)
			{
				bool inSnapshot = snapshot.IndexOf(pair.Key) >= 0;
				if (pair.Value.IsTombstone)
				{
					if (inSnapshot)
					{
						count--;
					}
				}
				else if (!inSnapshot)
				{
					count++;
				}
			}
			return count < 0 ? 0 : count;
		}
	}

	public bool TryGetValue(DataStorePartitionKey key, out DataStorePartitionValue value)
	{
		// Probe the live delta first, then the immutable snapshot. A merge publishes the rebuilt snapshot BEFORE
		// removing the folded keys from the delta, so a delta miss here always reads a snapshot that already
		// carries the key - there is no window for a false negative.
		if (_delta.TryGetValue(key, out DeltaEntry entry))
		{
			if (entry.IsTombstone)
			{
				value = default;
				return false;
			}
			value = entry.ToValue();
			return true;
		}

		Snapshot snapshot = _snapshot;
		int index = snapshot.IndexOf(key);
		if (index >= 0)
		{
			value = snapshot.GetValue(index);
			return true;
		}

		value = default;
		return false;
	}

	public long Upsert(DataStorePartitionKey key, DataStorePartitionValue value, bool deferMerge = false)
	{
		byte[] payload = value.GetFirstRow();

		// A republish that changes nothing must not push the fold cadence. The keep-alive path republishes a record
		// into the store on every touch even when it suppresses the durable write, and a fold rebuilds the whole
		// partition - so counting no-op writes lets pure read traffic drive whole-partition rebuilds. Compared in
		// place against the snapshot, because reading the value out of it allocates a copy of the payload.
		if (IsAlreadyResident(key, payload, value))
		{
			return 0;
		}

		long previousSize = EffectiveSize(key);
		long previousDeltaSize = DeltaPayloadSize(key);

		// lock-free publish of the write; overwrites any prior delta entry or tombstone for this key
		_delta[key] = new DeltaEntry(payload, value.LastLogWriteTimeUtc.Ticks, value.IsFinalized);
		Interlocked.Add(ref _deltaBytes, payload.Length - previousDeltaSize);

		long opDelta = payload.Length - (previousSize < 0 ? 0 : previousSize);
		Interlocked.Add(ref _reportedBytes, opDelta);
		return opDelta + MaybeMerge(deferMerge);
	}

	public long Remove(DataStorePartitionKey key, bool deferMerge = false)
	{
		long previousSize = EffectiveSize(key);
		if (previousSize < 0)
		{
			// not present
			return 0;
		}

		long previousDeltaSize = DeltaPayloadSize(key);

		// Always shadow with a tombstone (rather than dropping a delta-only entry): it overrides any delta upsert
		// and shadows a snapshot entry, and is resolved at the next merge. Deciding "drop vs tombstone" from the
		// snapshot would race a concurrent merge that moves the key from the delta into the snapshot.
		_delta[key] = DeltaEntry.Tombstone;
		Interlocked.Add(ref _deltaBytes, -previousDeltaSize);

		long opDelta = -previousSize;
		Interlocked.Add(ref _reportedBytes, opDelta);
		return opDelta + MaybeMerge(deferMerge);
	}

	/// <summary>
	/// True when the resident value for this key is already exactly what is being written - same payload bytes, same
	/// finalized bit and same durable write time - so publishing it would change nothing observable.
	/// </summary>
	private bool IsAlreadyResident(DataStorePartitionKey key, byte[] payload, DataStorePartitionValue value)
	{
		long ticks = value.LastLogWriteTimeUtc.Ticks;
		if (_delta.TryGetValue(key, out DeltaEntry entry))
		{
			return !entry.IsTombstone
				&& entry.Finalized == value.IsFinalized
				&& entry.Ticks == ticks
				&& entry.Payload!.AsSpan().SequenceEqual(payload);
		}

		Snapshot snapshot = _snapshot;
		int index = snapshot.IndexOf(key);
		return index >= 0
			&& snapshot.GetFinalized(index) == value.IsFinalized
			&& snapshot.GetTicks(index) == ticks
			&& snapshot.PayloadEquals(index, payload);
	}

	/// <summary>Payload bytes this key currently occupies in the DELTA specifically, or 0 if it is absent or tombstoned there.</summary>
	private long DeltaPayloadSize(DataStorePartitionKey key)
	{
		if (_delta.TryGetValue(key, out DeltaEntry entry) && !entry.IsTombstone)
		{
			return entry.Payload!.Length;
		}
		return 0;
	}

	public void Clear()
	{
		lock (_mergeLock)
		{
			_delta.Clear();
			_snapshot = Snapshot.Empty;
			Interlocked.Exchange(ref _writesSinceMerge, 0);
			Interlocked.Exchange(ref _deltaBytes, 0);
			Interlocked.Exchange(ref _reportedBytes, 0);
		}
	}

	/// <inheritdoc/>
	/// <remarks>
	/// Replays once into a flat metadata table and a chunked payload arena, then constructs and publishes one
	/// snapshot. Equal-size updates reuse their slots; deletes and resized values free slots for exact-size reuse.
	/// Incoming arrays are copied, not retained. Variable sizes can strand arena space, so temporary memory follows
	/// replay history rather than just live payload size. Final construction holds the arena and snapshot together;
	/// a shadow rebuild with disk staging disabled additionally retains the live store. No intermediate snapshots or repacking occur.
	/// </remarks>
	public async Task<long> BulkLoadAsync(IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> entries)
	{
		if (!IsEmpty)
		{
			throw new InvalidOperationException("Bulk loading a partition store that already holds records would lose those records.");
		}

		// The caller owns this store exclusively until loading finishes. Nothing is published if replay or building
		// fails, and disposal releases temporary references even when a caller retains the faulted task.
		using PackedBuilder builder = new PackedBuilder(Math.Min(_payloadChunkShift, 20));
		await foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in entries)
		{
			builder.Add(key, value);
		}
		return PublishBulkLoad(builder.Finish(_payloadChunkShift));
	}

	/// <summary>Copies synchronous borrowed payloads into private storage and publishes only after replay succeeds.</summary>
	internal async Task<long> BulkLoadPayloadsAsync(Func<PartitionPayloadConsumer, Task> replay)
	{
		if (!IsEmpty)
		{
			throw new InvalidOperationException("Bulk loading a partition store that already holds records would lose those records.");
		}
		using PackedBuilder builder = new PackedBuilder(Math.Min(_payloadChunkShift, 20));
		await replay(builder.AddPayload);
		return PublishBulkLoad(builder.Finish(_payloadChunkShift));
	}

	private long PublishBulkLoad(Snapshot built)
	{
		lock (_mergeLock)
		{
			_snapshot = built;
			if (built.Count != 0)
			{
				Interlocked.Increment(ref _mergeCount);
			}
			_delta.Clear();
			Interlocked.Exchange(ref _writesSinceMerge, 0);
			Interlocked.Exchange(ref _deltaBytes, 0);
			Interlocked.Exchange(ref _reportedBytes, built.TotalPayloadBytes);
			return built.TotalPayloadBytes;
		}
	}

	private readonly record struct PackedEntry(long Offset, long Ticks, int Length, bool Finalized);

	/// <summary>
	/// Replay-only flat table with sixteen control bytes per probe group. Occupied controls contain a seven-bit
	/// hash fingerprint; their high bit is clear, distinguishing them from empty slots and tombstones.
	/// Payloads remain in the builder's arena, so growth moves only keys and metadata.
	/// </summary>
	private sealed class FlatReplayTable
	{
		private const byte Empty = 0x80;
		private const byte Deleted = 0xfe;
		private const int GroupWidth = 16;
		private byte[] _control = Array.Empty<byte>();
		private FlatSlot[] _slots = Array.Empty<FlatSlot>();
		// Occupied slots include tombstones. Keeping this below capacity guarantees that probes reach an empty group.
		private int _used;
		private int _limit;
		public int Count { get; private set; }

		private struct FlatSlot
		{
			public DataStorePartitionKey Key;
			public PackedEntry Value;
		}

		public int Capacity => _slots.Length;

		private static int NextCapacity(int capacity)
		{
			if (capacity >= 1 << 30)
			{
				throw new InvalidOperationException("Too many records for a flat replay table.");
			}
			return capacity == 0 ? GroupWidth : checked(capacity * 2);
		}

		public ref PackedEntry GetValueRefOrAddDefault(DataStorePartitionKey key, out bool exists)
		{
			if (_slots.Length == 0)
			{
				Resize(GroupWidth);
			}
			uint hash = unchecked((uint)key.GetHashCode());
			int index = Find(key, hash);
			if (index >= 0)
			{
				exists = true;
				return ref _slots[index].Value;
			}
			index = ~index;
			if (Count >= _limit || (_used >= _limit && _control[index] == Empty))
			{
				// Rebuild at the same capacity when tombstones, rather than live keys, fill the table.
				Resize(Count >= _limit ? NextCapacity(_slots.Length) : _slots.Length);
				index = ~Find(key, hash);
			}
			exists = false;
			if (_control[index] == Empty)
			{
				_used++;
			}
			_control[index] = (byte)(hash >> 25);
			_slots[index].Key = key;
			_slots[index].Value = default;
			Count++;
			return ref _slots[index].Value;
		}

		public bool Remove(DataStorePartitionKey key, out PackedEntry value)
		{
			int index = _slots.Length == 0 ? -1 : Find(key, unchecked((uint)key.GetHashCode()));
			if (index < 0)
			{
				value = default;
				return false;
			}
			value = _slots[index].Value;
			_control[index] = Deleted;
			_slots[index] = default;
			Count--;
			return true;
		}

		// Returns the matching slot, or the complement of the first reusable slot on the probe sequence.
		[MethodImpl(MethodImplOptions.AggressiveInlining)]
		private int Find(DataStorePartitionKey key, uint hash)
		{
			int mask = _slots.Length - 1;
			int group = ((int)hash & mask) & -GroupWidth;
			int step = 0;
			int available = -1;
			Vector128<byte> fingerprint = Vector128.Create((byte)(hash >> 25));
			while (true)
			{
				Vector128<byte> control = Vector128.LoadUnsafe(ref MemoryMarshal.GetArrayDataReference(_control), (nuint)group);
				uint matches = Vector128.ExtractMostSignificantBits(Vector128.Equals(control, fingerprint));
				while (matches != 0)
				{
					int index = group + BitOperations.TrailingZeroCount(matches);
					if (_slots[index].Key.Equals(key))
					{
						return index;
					}
					matches &= matches - 1;
				}
				uint unused = Vector128.ExtractMostSignificantBits(control);
				if (unused != 0)
				{
					if (available < 0)
					{
						available = group + BitOperations.TrailingZeroCount(unused);
					}
					// A tombstone is reusable, but the search must continue until an empty group or the key.
					if (Vector128.ExtractMostSignificantBits(Vector128.Equals(control, Vector128.Create(Empty))) != 0)
					{
						return ~available;
					}
				}
				// Triangular probing visits every group because the number of groups is a power of two.
				step += GroupWidth;
				group = (group + step) & mask;
			}
		}

		public void CopyTo(KeyValuePair<DataStorePartitionKey, PackedEntry>[] destination, int index)
		{
			ArgumentNullException.ThrowIfNull(destination);
			if (index < 0 || index > destination.Length - Count)
			{
				throw new ArgumentOutOfRangeException(nameof(index));
			}
			for (int group = 0; group < _slots.Length; group += GroupWidth)
			{
				Vector128<byte> control = Vector128.LoadUnsafe(ref MemoryMarshal.GetArrayDataReference(_control), (nuint)group);
				uint live = ~Vector128.ExtractMostSignificantBits(control) & 0xffff;
				while (live != 0)
				{
					ref FlatSlot slot = ref _slots[group + BitOperations.TrailingZeroCount(live)];
					destination[index++] = new KeyValuePair<DataStorePartitionKey, PackedEntry>(slot.Key, slot.Value);
					live &= live - 1;
				}
			}
		}

		private void Resize(int capacity)
		{
			byte[] control = new byte[capacity];
			Array.Fill(control, Empty);
			FlatSlot[] slots = new FlatSlot[capacity];
			for (int group = 0; group < _slots.Length; group += GroupWidth)
			{
				Vector128<byte> previous = Vector128.LoadUnsafe(ref MemoryMarshal.GetArrayDataReference(_control), (nuint)group);
				uint live = ~Vector128.ExtractMostSignificantBits(previous) & 0xffff;
				while (live != 0)
				{
					ref FlatSlot slot = ref _slots[group + BitOperations.TrailingZeroCount(live)];
					uint hash = unchecked((uint)slot.Key.GetHashCode());
					int target = ((int)hash & (capacity - 1)) & -GroupWidth;
					int step = 0;
					while (true)
					{
						Vector128<byte> current = Vector128.LoadUnsafe(ref MemoryMarshal.GetArrayDataReference(control), (nuint)target);
						uint empty = Vector128.ExtractMostSignificantBits(current);
						if (empty != 0)
						{
							int index = target + BitOperations.TrailingZeroCount(empty);
							slots[index] = slot;
							control[index] = (byte)(hash >> 25);
							break;
						}
						step += GroupWidth;
						target = (target + step) & (capacity - 1);
					}
					live &= live - 1;
				}
			}
			_control = control;
			_slots = slots;
			// At most seven eighths of the slots may be occupied, including tombstones.
			_limit = capacity - capacity / 8;
			_used = Count;
		}
	}

	/// <summary>Resolves replay order without keeping one managed payload array alive per key.</summary>
	private sealed class PackedBuilder : IDisposable
	{
		private FlatReplayTable? _resolved = new FlatReplayTable();
		private readonly PayloadBuffer _payloads;

		public PackedBuilder(int chunkShift) => _payloads = new PayloadBuffer(chunkShift);

		public void Add(DataStorePartitionKey key, DataStorePartitionValue value)
			=> AddPayload(key, value.IsDeleted() ? ReadOnlySpan<byte>.Empty : value.GetFirstRow(), value.LastLogWriteTimeUtc.Ticks, value.IsFinalized);

		public void AddPayload(DataStorePartitionKey key, ReadOnlySpan<byte> payload, long ticks, bool finalized)
		{
			if (payload.IsEmpty)
			{
				if (_resolved!.Remove(key, out PackedEntry old))
				{
					if (_resolved.Count == 0)
					{
						// Drop high-water capacities too. There are no surviving records to copy.
						_resolved = new FlatReplayTable();
						_payloads.Reset();
					}
					else
					{
						_payloads.Free(old.Offset, old.Length);
					}
				}
				return;
			}

			ref PackedEntry entry = ref _resolved!.GetValueRefOrAddDefault(key, out bool exists);
			long offset;
			if (exists && entry.Length == payload.Length)
			{
				offset = entry.Offset;
			}
			else
			{
				if (exists)
				{
					_payloads.Free(entry.Offset, entry.Length);
				}
				offset = _payloads.Allocate(payload.Length);
			}
			_payloads.Write(offset, payload);
			// Enumeration order wins even if this entry has an older timestamp.
			entry = new PackedEntry(offset, ticks, payload.Length, finalized);
		}

		public Snapshot Finish(int chunkShift)
		{
			KeyValuePair<DataStorePartitionKey, PackedEntry>[] entries = new KeyValuePair<DataStorePartitionKey, PackedEntry>[_resolved!.Count];
			_resolved.CopyTo(entries, 0);
			_resolved = null;
			_payloads.DiscardFreeList();
			try
			{
				return Snapshot.BuildPacked(entries, _payloads, chunkShift);
			}
			finally
			{
				Dispose();
			}
		}

		public void Dispose()
		{
			_resolved = null;
			_payloads.Reset();
		}
	}

	/// <summary>
	/// Temporary, unpooled payload storage. Free slots are reused only for the same length; capacity is not bounded
	/// by live bytes. Empty stacks are removed, but backing dictionary/stack capacities may retain their high water.
	/// </summary>
	private sealed class PayloadBuffer
	{
		private readonly int _chunkShift;
		private List<byte[]> _chunks = new List<byte[]>();
		private Dictionary<int, Stack<long>>? _free = new Dictionary<int, Stack<long>>();
		private long _end;

		public PayloadBuffer(int chunkShift) => _chunkShift = chunkShift;

		public void Reset()
		{
			_chunks = new List<byte[]>();
			_free = new Dictionary<int, Stack<long>>();
			_end = 0;
		}

		public void Free(long offset, int length)
		{
			if (!_free!.TryGetValue(length, out Stack<long>? slots))
			{
				slots = new Stack<long>();
				_free.Add(length, slots);
			}
			slots.Push(offset);
		}

		public void DiscardFreeList() => _free = null;

		public long Allocate(int length)
		{
			if (_free!.TryGetValue(length, out Stack<long>? slots))
			{
				long reused = slots.Pop();
				if (slots.Count == 0)
				{
					_free.Remove(length);
				}
				return reused;
			}

			long offset = _end;
			long end = checked(offset + length);
			int chunkCount = PayloadChunkCount(end, _chunkShift);
			while (_chunks.Count < chunkCount)
			{
				_chunks.Add(new byte[1 << _chunkShift]);
			}
			_end = end;
			return offset;
		}

		public void Write(long offset, ReadOnlySpan<byte> source)
		{
			while (!source.IsEmpty)
			{
				int within = (int)(offset & ((1L << _chunkShift) - 1));
				byte[] chunk = _chunks[checked((int)(offset >> _chunkShift))];
				int take = Math.Min(source.Length, chunk.Length - within);
				source[..take].CopyTo(chunk.AsSpan(within));
				offset = checked(offset + take);
				source = source[take..];
			}
		}

		public void CopyTo(long offset, int length, byte[][] destination, int chunkShift, long destinationOffset)
		{
			if (length == 0)
			{
				return;
			}
			int within = (int)(offset & ((1L << _chunkShift) - 1));
			int destinationWithin = (int)(destinationOffset & ((1L << chunkShift) - 1));
			byte[] chunk = _chunks[checked((int)(offset >> _chunkShift))];
			byte[] target = destination[checked((int)(destinationOffset >> chunkShift))];
			// Most records fit within both chunks; avoid the crossing loop for those copies.
			if (length <= chunk.Length - within && length <= target.Length - destinationWithin)
			{
				chunk.AsSpan(within, length).CopyTo(target.AsSpan(destinationWithin));
				return;
			}
			CopyAcrossChunks(offset, length, destination, chunkShift, destinationOffset);
		}

		private void CopyAcrossChunks(long offset, int length, byte[][] destination, int chunkShift, long destinationOffset)
		{
			while (length != 0)
			{
				int within = (int)(offset & ((1L << _chunkShift) - 1));
				int destinationWithin = (int)(destinationOffset & ((1L << chunkShift) - 1));
				byte[] chunk = _chunks[checked((int)(offset >> _chunkShift))];
				byte[] target = destination[checked((int)(destinationOffset >> chunkShift))];
				int take = Math.Min(length, Math.Min(chunk.Length - within, target.Length - destinationWithin));
				chunk.AsSpan(within, take).CopyTo(target.AsSpan(destinationWithin));
				offset = checked(offset + take);
				destinationOffset = checked(destinationOffset + take);
				length -= take;
			}
		}
	}

	private static int PayloadChunkCount(long totalBytes, int chunkShift)
	{
		// Subtract before rounding up so a large logical offset cannot wrap around to a small allocation.
		long count = totalBytes == 0 ? 0 : ((totalBytes - 1) >> chunkShift) + 1;
		if (count > Array.MaxLength)
		{
			throw new InvalidOperationException("Too many payload chunks for a compact partition.");
		}
		return checked((int)count);
	}

	/// <summary>Builds a private replacement snapshot without retaining replay payload arrays. No file I/O holds a store lock.</summary>
	internal async Task<long> BulkLoadFromDiskAsync(
		IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> entries,
		DiskBackedRebuildSettings settings, string tempPayloadRoot, ILogger logger, CancellationToken token,
		Func<System.IO.Stream, System.IO.Stream>? decorate = null)
	{
		if (!IsEmpty)
		{
			throw new InvalidOperationException("Bulk loading a partition store that already holds records would lose those records.");
		}

		PartitionReplaySpool? spool = null;
		string stage = "create";
		long start = Stopwatch.GetTimestamp();
		long packingStart = 0;
		long survivingBytes = 0;
		bool succeeded = false;
		try
		{
			token.ThrowIfCancellationRequested();
			spool = new PartitionReplaySpool(settings, tempPayloadRoot, logger, decorate);
			stage = "replay";
			Dictionary<DataStorePartitionKey, SpoolEntry> resolved = new();
			await foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in entries.WithCancellation(token))
			{
				token.ThrowIfCancellationRequested();
				if (value.IsDeleted())
				{
					if (resolved.Remove(key, out SpoolEntry removed))
					{
						survivingBytes -= removed.Length;
					}
					continue;
				}
				byte[] payload = value.GetFirstRow();
				long offset = await spool.AppendAsync(payload, token);
				resolved.TryGetValue(key, out SpoolEntry previous);
				resolved[key] = new SpoolEntry(offset, payload.Length, value.LastLogWriteTimeUtc.Ticks, value.IsFinalized);
				survivingBytes = checked(survivingBytes + payload.Length - previous.Length);
			}
			stage = "flush";
			await spool.FinishWritesAsync(token);
			packingStart = Stopwatch.GetTimestamp();
			stage = "pack";
			KeyValuePair<DataStorePartitionKey, SpoolEntry>[] sorted = new KeyValuePair<DataStorePartitionKey, SpoolEntry>[resolved.Count];
			((ICollection<KeyValuePair<DataStorePartitionKey, SpoolEntry>>)resolved).CopyTo(sorted, 0);
			resolved.Clear();
			resolved.TrimExcess(); // Release replay index capacity before allocating snapshot columns.
			token.ThrowIfCancellationRequested();
			Array.Sort(sorted, static (left, right) => left.Key.CompareTo(right.Key));
			token.ThrowIfCancellationRequested();
			Snapshot built = await Snapshot.BuildFromSpoolAsync(sorted, spool, _payloadChunkShift, token);
			stage = "publish";
			lock (_mergeLock)
			{
				token.ThrowIfCancellationRequested();
				_snapshot = built;
				_delta.Clear();
				Interlocked.Exchange(ref _writesSinceMerge, 0);
				Interlocked.Exchange(ref _deltaBytes, 0);
				Interlocked.Exchange(ref _reportedBytes, built.TotalPayloadBytes);
				if (built.Count != 0)
				{
					Interlocked.Increment(ref _mergeCount);
				}
			}
			succeeded = true;
			return built.TotalPayloadBytes;
		}
		catch (Exception ex) when (ex is not OperationCanceledException || !token.IsCancellationRequested)
		{
			logger.LogWarning(ex, "Disk-backed rebuild failed during {Stage} after staging {SpoolBytes} bytes with {SurvivingPayloadBytes} surviving payload bytes",
				stage, spool?.BytesWritten ?? 0, survivingBytes);
			throw;
		}
		finally
		{
			long end = Stopwatch.GetTimestamp();
			KeyValuePair<string, object?> outcome = new("outcome", succeeded ? "success" : "failure");
			s_spoolBytes.Record(spool?.BytesWritten ?? 0, outcome);
			s_survivingBytes.Record(survivingBytes, outcome);
			s_stagingDuration.Record(Stopwatch.GetElapsedTime(start, packingStart == 0 ? end : packingStart).TotalSeconds, outcome);
			if (packingStart != 0)
			{
				s_packingDuration.Record(Stopwatch.GetElapsedTime(packingStart, end).TotalSeconds, outcome);
			}
			spool?.Dispose();
		}
	}

	public IEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> Enumerate()
	{
		Snapshot snapshot = _snapshot;
		for (int i = 0; i < snapshot.Count; i++)
		{
			DataStorePartitionKey key = snapshot.GetKey(i);
			if (_delta.ContainsKey(key))
			{
				// updated or tombstoned by the delta - emitted (or suppressed) by the delta pass below instead
				continue;
			}
			yield return (key, snapshot.GetValue(i));
		}

		foreach (KeyValuePair<DataStorePartitionKey, DeltaEntry> pair in _delta)
		{
			if (!pair.Value.IsTombstone)
			{
				yield return (pair.Key, pair.Value.ToValue());
			}
		}
	}

	public IEnumerable<DataStorePartitionKey> EnumerateKeys()
	{
		Snapshot snapshot = _snapshot;
		for (int i = 0; i < snapshot.Count; i++)
		{
			DataStorePartitionKey key = snapshot.GetKey(i);
			if (!_delta.ContainsKey(key))
			{
				yield return key;
			}
		}

		foreach (KeyValuePair<DataStorePartitionKey, DeltaEntry> pair in _delta)
		{
			if (!pair.Value.IsTombstone)
			{
				yield return pair.Key;
			}
		}
	}

	/// <summary>Current byte size of the value stored under a key, or -1 if absent or tombstoned</summary>
	private long EffectiveSize(DataStorePartitionKey key)
	{
		if (_delta.TryGetValue(key, out DeltaEntry entry))
		{
			return entry.IsTombstone ? -1 : entry.Payload!.Length;
		}
		Snapshot snapshot = _snapshot;
		int index = snapshot.IndexOf(key);
		return index >= 0 ? snapshot.GetPayloadLength(index) : -1;
	}

	/// <summary>
	/// Adaptive cadence in ENTRIES: fold after at least the snapshot's own size in writes, which is what would make
	/// the fold amortize to O(1) per write - but clamped, and above the clamp the amortization no longer holds. That
	/// is why this is not the only limit; see the byte budget, which is what bounds a large-record partition.
	/// </summary>
	private int MergeThreshold()
	{
		// One read so the floor and the ceiling always come from the same generation of configuration. Both are
		// clamped rather than validated up front: they are read live, so a nonsensical value is a misconfiguration to
		// absorb, not a reason to fail every write.
		DataStoreSettings settings = _settings.CurrentValue;
		int floor = Math.Max(1, settings.PartitionMergeMinEntries);
		int ceiling = Math.Max(floor, settings.PartitionMergeMaxEntries);
		int n = _snapshot.Count;
		if (n < floor)
		{
			return floor;
		}
		return n > ceiling ? ceiling : n;
	}

	/// <summary>True once the delta holds more pending payload than the configured budget allows.</summary>
	private bool DeltaBytesExceeded()
	{
		// zero or less disables the byte bound, leaving the entry cadence in sole charge
		long budget = _settings.CurrentValue.PartitionMergeDeltaBytesBudget;
		return budget > 0 && Interlocked.Read(ref _deltaBytes) >= budget;
	}

	/// <summary>
	/// Counts the write and, when a limit is reached, attempts a merge. Returns any byte-accounting correction to
	/// fold into the caller's reported delta.
	///
	/// Two independent limits can trigger the fold. The entry cadence bounds how many live objects the delta holds;
	/// the byte budget bounds how much memory it holds, and is what binds for a partition of large records.
	///
	/// <paramref name="deferMerge"/> suppresses BOTH, unconditionally. It is tempting to let the byte budget through
	/// on the grounds that a memory bound cannot wait - but a deferring caller is deferring precisely because it
	/// holds a lock every other writer needs, and during a rebuild every write defers, so the budget would end up
	/// being the only thing that ever folds under that lock. On a large-record partition it also binds before the
	/// entry cadence does, which would make the multi second under-lock stall this deferral exists to remove into
	/// the common case rather than a corner. The pending set is bounded instead by the caller checking
	/// <see cref="IsFoldDue"/> and folding through <see cref="MergeIfDue"/> once it has let the lock go.
	/// </summary>
	private long MaybeMerge(bool deferMerge)
	{
		bool cadenceReached = Interlocked.Increment(ref _writesSinceMerge) >= MergeThreshold();
		if (deferMerge)
		{
			return 0;
		}
		if (!cadenceReached && !DeltaBytesExceeded())
		{
			return 0;
		}
		return TryMerge();
	}

	/// <summary>
	/// The fold trigger, shared by the deferring caller's check and by <see cref="MergeIfDue"/> so the two can never
	/// disagree about what counts as due.
	/// </summary>
	private bool FoldDue() => Volatile.Read(ref _writesSinceMerge) >= MergeThreshold() || DeltaBytesExceeded();

	/// <inheritdoc/>
	public bool IsFoldDue() => FoldDue();

	/// <inheritdoc/>
	public long MergeIfDue() => FoldDue() ? TryMerge() : 0;

	/// <summary>
	/// Folds the current delta into a freshly built snapshot. Only one thread merges at a time and it does NOT
	/// block concurrent readers or writers. The new snapshot is published before the folded keys are removed from
	/// the delta, and the removal is value-matched so a write that landed during the merge keeps its newer value.
	/// </summary>
	private long TryMerge()
	{
		if (!_mergeLock.TryEnter())
		{
			// another thread is already merging; this write is in the delta and will be folded by that merge or the next
			return 0;
		}
		try
		{
			if (!FoldDue())
			{
				// a merge already drained the backlog between our threshold check and acquiring the lock
				return 0;
			}

			KeyValuePair<DataStorePartitionKey, DeltaEntry>[] folded = _delta.ToArray();
			// Both limits are cleared BEFORE the build, not after, so a build that throws leaves the store back under
			// its limits. Clearing only on success would leave the byte budget permanently exceeded and turn one
			// failed fold into a fold attempt on every subsequent write.
			Interlocked.Exchange(ref _writesSinceMerge, 0);
			Interlocked.Exchange(ref _deltaBytes, 0);
			if (folded.Length == 0)
			{
				return 0;
			}

			// ToArray() is a point-in-time copy of a ConcurrentDictionary, so the folded keys are already distinct
			Snapshot merged = Snapshot.Build(_snapshot, folded, _payloadChunkShift);
			_snapshot = merged; // publish BEFORE clearing folded keys so a concurrent reader never misses a key mid-swap
			Interlocked.Increment(ref _mergeCount);

			foreach (KeyValuePair<DataStorePartitionKey, DeltaEntry> pair in folded)
			{
				// value-matched: leaves in place any key a writer overwrote during the merge (its newer value wins)
				_delta.TryRemove(pair);
			}

			// Resync both byte totals to their exact values so per-op best-effort drift cannot accumulate.
			long remainingDeltaBytes = RemainingDeltaBytes();
			Interlocked.Exchange(ref _deltaBytes, remainingDeltaBytes);

			long exact = merged.TotalPayloadBytes + remainingDeltaBytes;
			long correction = exact - Interlocked.Read(ref _reportedBytes);
			Interlocked.Add(ref _reportedBytes, correction);
			return correction;
		}
		finally
		{
			_mergeLock.Exit();
		}
	}

	private long RemainingDeltaBytes()
	{
		long total = 0;
		foreach (KeyValuePair<DataStorePartitionKey, DeltaEntry> pair in _delta)
		{
			if (!pair.Value.IsTombstone)
			{
				total += pair.Value.Payload!.Length;
			}
		}
		return total;
	}

	/// <summary>A pending write held in the delta. A null payload marks a tombstone shadowing a snapshot entry.</summary>
	private readonly struct DeltaEntry : IEquatable<DeltaEntry>
	{
		public readonly byte[]? Payload;
		public readonly long Ticks;
		public readonly bool Finalized;

		public DeltaEntry(byte[]? payload, long ticks, bool finalized)
		{
			Payload = payload;
			Ticks = ticks;
			Finalized = finalized;
		}

		public static readonly DeltaEntry Tombstone = new DeltaEntry(null, 0, false);

		public bool IsTombstone => Payload == null;

		public DataStorePartitionValue ToValue() => new DataStorePartitionValue(Payload!, Finalized, new DateTime(Ticks, DateTimeKind.Utc));

		// Identity on the payload reference, so the merge's value-matched delta removal only removes the exact
		// entry it folded - a concurrent overwrite produces a new payload instance and is therefore left in place.
		public bool Equals(DeltaEntry other) => Ticks == other.Ticks && Finalized == other.Finalized && ReferenceEquals(Payload, other.Payload);

		public override bool Equals(object? obj) => obj is DeltaEntry other && Equals(other);

		public override int GetHashCode() => HashCode.Combine(Ticks, Finalized, Payload?.Length ?? 0);

		public static bool operator ==(DeltaEntry left, DeltaEntry right) => left.Equals(right);

		public static bool operator !=(DeltaEntry left, DeltaEntry right) => !left.Equals(right);
	}

	private readonly record struct SpoolEntry(long Offset, int Length, long Ticks, bool Finalized);

	/// <summary>
	/// Immutable columnar snapshot of a partition. Keys are stored contiguously, sorted in ascending unsigned
	/// byte order. Payloads are concatenated into a chunked buffer addressed by a parallel offset index (entry i
	/// occupies logical payload bytes <c>_offsets[i] .. _offsets[i + 1]</c>), which stores both fixed-stride and
	/// variable-length records. Creation ticks and the finalized bit live in further parallel columns indexed the
	/// same way.
	///
	/// The payload bytes are split across fixed-size chunks rather than one array, so a partition is not capped at
	/// <see cref="Array.MaxLength"/> (~2 GB) of payload - which the variable-length Ref table can reach with only
	/// tens of thousands of large inline records. Offsets are logical positions in the concatenation, so addressing
	/// is pure arithmetic (<c>offset >> ChunkShift</c> / <c>offset &amp; ChunkMask</c>) and individual records are
	/// allowed to straddle a chunk boundary, which wastes no space and imposes no maximum record size. A partition
	/// whose payloads fit in a single chunk allocates exactly one right-sized array, as before.
	/// </summary>
	private sealed class Snapshot
	{
		private readonly int _count;
		private readonly int _keyLength;
		private readonly int _chunkShift;         // log2 of the payload chunk size
		private readonly byte[] _keys;           // _count * _keyLength, sorted ascending (unsigned byte order)
		private readonly byte[][] _payloads;     // all payloads concatenated, split into 1 << _chunkShift chunks (the last is right-sized)
		private readonly long[] _offsets;        // _count + 1 entries; entry i is logical payload bytes _offsets[i].._offsets[i+1]
		private readonly long[] _ticks;          // _count
		private readonly ulong[] _finalized;     // bitset, ceil(_count / 64) words

		private Snapshot(int count, int keyLength, int chunkShift, byte[] keys, byte[][] payloads, long[] offsets, long[] ticks, ulong[] finalized)
		{
			_count = count;
			_keyLength = keyLength;
			_chunkShift = chunkShift;
			_keys = keys;
			_payloads = payloads;
			_offsets = offsets;
			_ticks = ticks;
			_finalized = finalized;
		}

		public static readonly Snapshot Empty = new Snapshot(0, 0, DefaultPayloadChunkShift, Array.Empty<byte>(), Array.Empty<byte[]>(), new long[] { 0 }, Array.Empty<long>(), Array.Empty<ulong>());

		public int Count => _count;

		public long TotalPayloadBytes => _offsets[_count];

		public DataStorePartitionKey GetKey(int index)
		{
			return new DataStorePartitionKey(_keys.AsSpan(index * _keyLength, _keyLength));
		}

		/// <summary>A single record always fits an int - it was stored from a byte[] to begin with.</summary>
		public int GetPayloadLength(int index) => (int)(_offsets[index + 1] - _offsets[index]);

		public DataStorePartitionValue GetValue(int index)
		{
			byte[] payload = new byte[GetPayloadLength(index)];
			ReadPayload(_payloads, _chunkShift, _offsets[index], payload);
			return new DataStorePartitionValue(payload, GetFinalized(index), new DateTime(_ticks[index], DateTimeKind.Utc));
		}

		public bool GetFinalized(int index) => (_finalized[index >> 6] & (1UL << (index & 63))) != 0;

		public long GetTicks(int index) => _ticks[index];

		/// <summary>
		/// Compares a record's payload against <paramref name="other"/> without reading it out, so an equality test
		/// costs no allocation. <see cref="GetValue"/> would copy the record just to throw the copy away.
		/// </summary>
		public bool PayloadEquals(int index, ReadOnlySpan<byte> other)
		{
			if (GetPayloadLength(index) != other.Length)
			{
				return false;
			}

			long mask = (1L << _chunkShift) - 1;
			long offset = _offsets[index];
			int compared = 0;
			while (compared < other.Length)
			{
				byte[] chunk = _payloads[(int)(offset >> _chunkShift)];
				int within = (int)(offset & mask);
				int take = Math.Min(other.Length - compared, chunk.Length - within);
				if (!chunk.AsSpan(within, take).SequenceEqual(other.Slice(compared, take)))
				{
					return false;
				}
				offset += take;
				compared += take;
			}
			return true;
		}

		/// <summary>Allocates the chunk array for a payload total; the final chunk is sized to the remainder so a small partition gets exactly one right-sized buffer.</summary>
		private static byte[][] AllocateChunks(long totalBytes, int chunkShift, CancellationToken token = default)
		{
			if (totalBytes == 0)
			{
				return Array.Empty<byte[]>();
			}

			int chunkSize = 1 << chunkShift;
			int chunkCount = PayloadChunkCount(totalBytes, chunkShift);
			byte[][] chunks = new byte[chunkCount][];
			for (int i = 0; i < chunkCount; i++)
			{
				token.ThrowIfCancellationRequested();
				long remaining = totalBytes - ((long)i << chunkShift);
				chunks[i] = new byte[remaining < chunkSize ? (int)remaining : chunkSize];
			}
			return chunks;
		}

		/// <summary>Copies one record out of the chunked payload buffer, stitching across chunk boundaries if it straddles them.</summary>
		private static void ReadPayload(byte[][] chunks, int chunkShift, long start, byte[] destination)
		{
			long mask = (1L << chunkShift) - 1;
			long offset = start;
			int copied = 0;
			while (copied < destination.Length)
			{
				byte[] chunk = chunks[(int)(offset >> chunkShift)];
				int within = (int)(offset & mask);
				int take = Math.Min(destination.Length - copied, chunk.Length - within);
				chunk.AsSpan(within, take).CopyTo(destination.AsSpan(copied));
				offset += take;
				copied += take;
			}
		}

		/// <summary>Copies bytes into the chunked payload buffer, splitting across chunk boundaries as needed.</summary>
		private static void WritePayload(byte[][] chunks, int chunkShift, long start, ReadOnlySpan<byte> source)
		{
			long mask = (1L << chunkShift) - 1;
			long offset = start;
			int copied = 0;
			while (copied < source.Length)
			{
				byte[] chunk = chunks[(int)(offset >> chunkShift)];
				int within = (int)(offset & mask);
				int take = Math.Min(source.Length - copied, chunk.Length - within);
				source.Slice(copied, take).CopyTo(chunk.AsSpan(within));
				offset += take;
				copied += take;
			}
		}

		/// <summary>
		/// Bulk-copies a run of payload bytes from one chunked buffer to another. The two buffers need not share the
		/// same boundaries - the run is broken at whichever side's boundary comes first.
		/// </summary>
		private static void CopyPayloadRange(byte[][] source, int sourceChunkShift, long sourceStart, byte[][] destination, int destinationChunkShift, long destinationStart, long length)
		{
			long sourceMask = (1L << sourceChunkShift) - 1;
			long from = sourceStart;
			long to = destinationStart;
			long remaining = length;
			while (remaining > 0)
			{
				byte[] chunk = source[(int)(from >> sourceChunkShift)];
				int within = (int)(from & sourceMask);
				int take = (int)Math.Min(remaining, chunk.Length - within);
				WritePayload(destination, destinationChunkShift, to, chunk.AsSpan(within, take));
				from += take;
				to += take;
				remaining -= take;
			}
		}

		/// <summary>Binary search over the sorted key buffer; returns the index of the key or -1 if absent.</summary>
		public int IndexOf(DataStorePartitionKey key)
		{
			if (_count == 0)
			{
				return -1;
			}

			ReadOnlySpan<byte> keys = _keys;
			int lo = 0;
			int hi = _count - 1;
			while (lo <= hi)
			{
				int mid = (int)(((uint)lo + (uint)hi) >> 1);
				// negated because the key is on the right of this comparison, not the left
				int cmp = -key.CompareTo(keys.Slice(mid * _keyLength, _keyLength));
				if (cmp == 0)
				{
					return mid;
				}
				if (cmp < 0)
				{
					lo = mid + 1;
				}
				else
				{
					hi = mid - 1;
				}
			}
			return -1;
		}

		/// <summary>Constructs the final columns directly from resolved replay metadata, without a merge plan.</summary>
		public static Snapshot BuildPacked(KeyValuePair<DataStorePartitionKey, PackedEntry>[] entries, PayloadBuffer arena, int chunkShift)
		{
			int count = entries.Length;
			if (count == 0)
			{
				return Empty;
			}
			const int KeyLength = DataStorePartitionKey.Length;
			int keyBytes = PackedKeyBufferLength(count);
			ulong[] prefixes = ArrayPool<ulong>.Shared.Rent(count);
			int[]? order = null;
			try
			{
				order = ArrayPool<int>.Shared.Rent(count);
				long totalPayload = 0;
				for (int i = 0; i < count; i++)
				{
					prefixes[i] = entries[i].Key.Prefix;
					order[i] = i;
					totalPayload = checked(totalPayload + entries[i].Value.Length);
				}
				SortInitialPrefixes(prefixes, order, count);
				PackedKeyComparer? comparer = null;
				for (int i = 0; i < count;)
				{
					int end = i + 1;
					while (end < count && prefixes[end] == prefixes[i])
					{
						end++;
					}
					if (end - i > 1)
					{
						comparer ??= new PackedKeyComparer(entries);
						Array.Sort(order, i, end - i, comparer);
					}
					i = end;
				}
				byte[] keys = new byte[keyBytes];
				byte[][] payloads = AllocateChunks(totalPayload, chunkShift);
				long[] offsets = new long[count + 1];
				long[] ticks = new long[count];
				ulong[] finalized = new ulong[(count + 63) >> 6];
				long offset = 0;
				for (int i = 0; i < count; i++)
				{
					KeyValuePair<DataStorePartitionKey, PackedEntry> pair = entries[order[i]];
					pair.Key.CopyTo(keys.AsSpan(i * KeyLength, KeyLength));
					arena.CopyTo(pair.Value.Offset, pair.Value.Length, payloads, chunkShift, offset);
					offset = checked(offset + pair.Value.Length);
					offsets[i + 1] = offset;
					ticks[i] = pair.Value.Ticks;
					if (pair.Value.Finalized)
					{
						finalized[i >> 6] |= 1UL << (i & 63);
					}
				}
				return new Snapshot(count, KeyLength, chunkShift, keys, payloads, offsets, ticks, finalized);
			}
			finally
			{
				ArrayPool<ulong>.Shared.Return(prefixes);
				if (order != null)
				{
					ArrayPool<int>.Shared.Return(order);
				}
			}
		}

		private sealed class PackedKeyComparer(KeyValuePair<DataStorePartitionKey, PackedEntry>[] entries) : IComparer<int>
		{
			public int Compare(int x, int y) => entries[x].Key.CompareTo(entries[y].Key);
		}

		// Initial construction only: six stable 11-bit passes over the unsigned 64-bit prefix; ties still use the full key.
		private static void SortInitialPrefixes(ulong[] prefixes, int[] order, int count)
		{
			if (count < 256)
			{
				Array.Sort(prefixes, order, 0, count);
				return;
			}
			ulong[] scratchPrefixes = ArrayPool<ulong>.Shared.Rent(count);
			int[]? scratchOrder = null;
			try
			{
				scratchOrder = ArrayPool<int>.Shared.Rent(count);
				ulong[] source = prefixes;
				ulong[] destination = scratchPrefixes;
				int[] sourceOrder = order;
				int[] destinationOrder = scratchOrder;
				Span<int> buckets = stackalloc int[2048];
				for (int shift = 0; shift < 64; shift += 11)
				{
					buckets.Clear();
					for (int i = 0; i < count; i++)
					{
						buckets[(int)((source[i] >> shift) & 2047)]++;
					}
					int position = 0;
					for (int i = 0; i < buckets.Length; i++)
					{
						int size = buckets[i];
						buckets[i] = position;
						position += size;
					}
					for (int i = 0; i < count; i++)
					{
						ulong prefix = source[i];
						int index = buckets[(int)((prefix >> shift) & 2047)]++;
						destination[index] = prefix;
						destinationOrder[index] = sourceOrder[i];
					}
					(source, destination) = (destination, source);
					(sourceOrder, destinationOrder) = (destinationOrder, sourceOrder);
				}
				// Six passes leave the sorted data in the caller's arrays.
			}
			finally
			{
				ArrayPool<ulong>.Shared.Return(scratchPrefixes);
				if (scratchOrder != null)
				{
					ArrayPool<int>.Shared.Return(scratchOrder);
				}
			}
		}

		private static int PackedKeyBufferLength(int count)
		{
			long length = (long)count * DataStorePartitionKey.Length;
			if (length > Array.MaxLength)
			{
				throw new InvalidOperationException("Too many records for a compact key buffer.");
			}
			return checked((int)length);
		}

		public static async Task<Snapshot> BuildFromSpoolAsync(KeyValuePair<DataStorePartitionKey, SpoolEntry>[] sorted, PartitionReplaySpool spool, int chunkShift, CancellationToken token)
		{
			token.ThrowIfCancellationRequested();
			int count = sorted.Length;
			if (count == 0)
			{
				return Empty;
			}
			int keyLength = DataStorePartitionKey.Length;
			if ((long)count * keyLength > Array.MaxLength)
			{
				throw new InvalidOperationException($"Compact partition holds too many records ({count}) for a single key buffer.");
			}
			long totalBytes = 0;
			foreach (KeyValuePair<DataStorePartitionKey, SpoolEntry> pair in sorted)
			{
				token.ThrowIfCancellationRequested();
				totalBytes = checked(totalBytes + pair.Value.Length);
			}
			byte[] keys = new byte[count * keyLength];
			byte[][] payloads = AllocateChunks(totalBytes, chunkShift, token);
			long[] offsets = new long[count + 1];
			long[] ticks = new long[count];
			ulong[] finalized = new ulong[(count + 63) >> 6];
			long offset = 0;
			int[] readOrder = new int[count];
			for (int i = 0; i < count; i++)
			{
				token.ThrowIfCancellationRequested();
				SpoolEntry entry = sorted[i].Value;
				sorted[i].Key.CopyTo(keys.AsSpan(i * keyLength, keyLength));
				offset = checked(offset + entry.Length);
				offsets[i + 1] = offset;
				ticks[i] = entry.Ticks;
				if (entry.Finalized)
				{
					finalized[i >> 6] |= 1UL << (i & 63);
				}
				readOrder[i] = i;
			}

			// Keep columns in key order, but read surviving payloads in file order into their final locations.
			token.ThrowIfCancellationRequested();
			Array.Sort(readOrder, (left, right) => sorted[left].Value.Offset.CompareTo(sorted[right].Value.Offset));
			long mask = (1L << chunkShift) - 1;
			foreach (int i in readOrder)
			{
				token.ThrowIfCancellationRequested();
				SpoolEntry entry = sorted[i].Value;
				offset = offsets[i];
				int copied = 0;
				while (copied < entry.Length)
				{
					byte[] chunk = payloads[(int)(offset >> chunkShift)];
					int within = (int)(offset & mask);
					int take = Math.Min(entry.Length - copied, chunk.Length - within);
					await spool.ReadExactlyAsync(entry.Offset + copied, chunk.AsMemory(within, take), token);
					copied += take;
					offset += take;
				}
			}
			return new Snapshot(count, keyLength, chunkShift, keys, payloads, offsets, ticks, finalized);
		}

		/// <summary>
		/// Folds a write-delta into a base snapshot, producing a new immutable snapshot. Base entries that the
		/// delta overrides or tombstones are dropped; surviving entries and delta upserts are sorted by unsigned
		/// byte order and packed into fresh columns.
		///
		/// The base snapshot is already sorted, so this is a two-way merge rather than a full rebuild: only the
		/// delta gets sorted (keyed on a big-endian 64-bit key prefix, so it is a primitive sort with no comparison
		/// delegate), and runs of consecutive surviving base entries are bulk-copied straight out of the old
		/// columns. That keeps the merge at O(n + d log d) and, more importantly, allocates nothing per entry -
		/// only the new columns themselves plus pooled scratch.
		/// </summary>
		public static Snapshot Build(Snapshot baseSnapshot, KeyValuePair<DataStorePartitionKey, DeltaEntry>[] delta, int chunkShift)
		{
			int deltaCount = delta.Length;
			if (deltaCount == 0)
			{
				return baseSnapshot;
			}

			int baseCount = baseSnapshot._count;
			int keyLength = DataStorePartitionKey.Length;

			ulong[] prefixes = ArrayPool<ulong>.Shared.Rent(deltaCount);
			int[] order = ArrayPool<int>.Shared.Rent(deltaCount);
			// the merge plan: a base entry is recorded as its own index, a delta entry as the bitwise complement of its index
			int[] plan = ArrayPool<int>.Shared.Rent(baseCount + deltaCount);
			try
			{
				for (int i = 0; i < deltaCount; i++)
				{
					prefixes[i] = delta[i].Key.Prefix;
					order[i] = i;
				}

				Array.Sort(prefixes, order, 0, deltaCount);
				ResolvePrefixTies(prefixes, order, deltaCount, keyLength, delta);

				// two-way merge of the sorted base against the sorted delta
				int planCount = 0;
				long totalPayload = 0;
				int b = 0;
				int d = 0;
				while (b < baseCount && d < deltaCount)
				{
					int deltaIndex = order[d];
					// negated because the base key is on the left of this comparison
					int cmp = -delta[deltaIndex].Key.CompareTo(baseSnapshot._keys.AsSpan(b * keyLength, keyLength));
					if (cmp < 0)
					{
						plan[planCount++] = b;
						totalPayload += baseSnapshot._offsets[b + 1] - baseSnapshot._offsets[b];
						b++;
						continue;
					}

					if (cmp == 0)
					{
						b++; // the delta entry overrides (or tombstones) this base entry
					}
					DeltaEntry entry = delta[deltaIndex].Value;
					if (!entry.IsTombstone)
					{
						plan[planCount++] = ~deltaIndex;
						totalPayload += entry.Payload!.Length;
					}
					d++;
				}
				while (b < baseCount)
				{
					plan[planCount++] = b;
					totalPayload += baseSnapshot._offsets[b + 1] - baseSnapshot._offsets[b];
					b++;
				}
				while (d < deltaCount)
				{
					int deltaIndex = order[d++];
					DeltaEntry entry = delta[deltaIndex].Value;
					if (!entry.IsTombstone)
					{
						plan[planCount++] = ~deltaIndex;
						totalPayload += entry.Payload!.Length;
					}
				}

				if (planCount == 0)
				{
					return Empty;
				}
				if ((long)planCount * keyLength > Array.MaxLength)
				{
					// the payload column is chunked, but the key column is still one buffer so the binary search can
					// slice it directly. That bound is ~107M records in a single partition (20 byte keys), which is
					// far beyond anything real - surface it clearly rather than overflowing the length silently.
					throw new InvalidOperationException($"Compact partition holds too many records ({planCount}) for a single key buffer.");
				}

				byte[] keys = new byte[planCount * keyLength];
				byte[][] payloads = AllocateChunks(totalPayload, chunkShift);
				long[] offsets = new long[planCount + 1];
				long[] ticks = new long[planCount];
				ulong[] finalizedBits = new ulong[(planCount + 63) >> 6];

				int outIndex = 0;
				long payloadOffset = 0;
				while (outIndex < planCount)
				{
					int source = plan[outIndex];
					if (source < 0)
					{
						KeyValuePair<DataStorePartitionKey, DeltaEntry> pair = delta[~source];
						byte[] payload = pair.Value.Payload!;
						pair.Key.CopyTo(keys.AsSpan(outIndex * keyLength, keyLength));
						WritePayload(payloads, chunkShift, payloadOffset, payload);
						payloadOffset += payload.Length;
						offsets[outIndex + 1] = payloadOffset;
						ticks[outIndex] = pair.Value.Ticks;
						if (pair.Value.Finalized)
						{
							finalizedBits[outIndex >> 6] |= 1UL << (outIndex & 63);
						}
						outIndex++;
						continue;
					}

					// a maximal run of surviving base entries is contiguous in every base column, so it copies in bulk
					int runLength = 1;
					while (outIndex + runLength < planCount && plan[outIndex + runLength] == source + runLength)
					{
						runLength++;
					}

					long runPayloadStart = baseSnapshot._offsets[source];
					Buffer.BlockCopy(baseSnapshot._keys, source * keyLength, keys, outIndex * keyLength, runLength * keyLength);
					CopyPayloadRange(baseSnapshot._payloads, baseSnapshot._chunkShift, runPayloadStart, payloads, chunkShift, payloadOffset, baseSnapshot._offsets[source + runLength] - runPayloadStart);
					Array.Copy(baseSnapshot._ticks, source, ticks, outIndex, runLength);
					for (int k = 0; k < runLength; k++)
					{
						payloadOffset += baseSnapshot._offsets[source + k + 1] - baseSnapshot._offsets[source + k];
						offsets[outIndex + k + 1] = payloadOffset;
						if ((baseSnapshot._finalized[(source + k) >> 6] & (1UL << ((source + k) & 63))) != 0)
						{
							finalizedBits[(outIndex + k) >> 6] |= 1UL << ((outIndex + k) & 63);
						}
					}
					outIndex += runLength;
				}

				return new Snapshot(planCount, keyLength, chunkShift, keys, payloads, offsets, ticks, finalizedBits);
			}
			finally
			{
				ArrayPool<ulong>.Shared.Return(prefixes);
				ArrayPool<int>.Shared.Return(order);
				ArrayPool<int>.Shared.Return(plan);
			}
		}

		/// <summary>
		/// Re-orders any delta entries sharing a 64-bit key prefix by their full key, so the prefix sort yields the
		/// exact total byte order. Keys are hashes, so in practice this never fires - but the sort must be total.
		/// </summary>
		private static void ResolvePrefixTies(ulong[] prefixes, int[] order, int count, int keyLength, KeyValuePair<DataStorePartitionKey, DeltaEntry>[] delta)
		{
			if (keyLength <= sizeof(ulong))
			{
				// the prefix carries the whole key and the delta's keys are distinct, so a tie is impossible
				return;
			}

			KeyIndexComparer? comparer = null;
			int i = 0;
			while (i < count)
			{
				int j = i + 1;
				while (j < count && prefixes[j] == prefixes[i])
				{
					j++;
				}
				if (j - i > 1)
				{
					comparer ??= new KeyIndexComparer(delta);
					Array.Sort(order, i, j - i, comparer);
				}
				i = j;
			}
		}

		/// <summary>Orders delta indices by their full key bytes.</summary>
		private sealed class KeyIndexComparer : IComparer<int>
		{
			private readonly KeyValuePair<DataStorePartitionKey, DeltaEntry>[] _delta;

			public KeyIndexComparer(KeyValuePair<DataStorePartitionKey, DeltaEntry>[] delta)
			{
				_delta = delta;
			}

			public int Compare(int x, int y) => _delta[x].Key.CompareTo(_delta[y].Key);
		}
	}
}

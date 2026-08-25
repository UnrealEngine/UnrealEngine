// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;

namespace Jupiter.DataStore;

/// <summary>
/// A partition key: the twenty bytes of a content hash, held inline rather than behind a <c>byte[]</c>, so that
/// comparing or hashing one costs no pointer chase and building one costs no allocation.
///
/// Stored big endian, so comparing the words in order is the same as comparing the bytes in order.
/// </summary>
public readonly struct DataStorePartitionKey : IEquatable<DataStorePartitionKey>, IComparable<DataStorePartitionKey>
{
	/// <summary>Bytes in a key. Every key is a content hash, which is this length.</summary>
	public const int Length = 20;

	private readonly ulong _a;
	private readonly ulong _b;
	private readonly uint _c;

	public DataStorePartitionKey(ReadOnlySpan<byte> key)
	{
		if (key.Length != Length)
		{
			throw new ArgumentException($"A partition key is {Length} bytes, got {key.Length}", nameof(key));
		}

		_a = BinaryPrimitives.ReadUInt64BigEndian(key);
		_b = BinaryPrimitives.ReadUInt64BigEndian(key[sizeof(ulong)..]);
		_c = BinaryPrimitives.ReadUInt32BigEndian(key[(sizeof(ulong) * 2)..]);
	}

	public DataStorePartitionKey(byte[] key) : this(new ReadOnlySpan<byte>(key))
	{
	}

	public DataStorePartitionKey(ReadOnlyMemory<byte> mem) : this(mem.Span)
	{
	}

	public void CopyTo(Span<byte> destination)
	{
		BinaryPrimitives.WriteUInt64BigEndian(destination, _a);
		BinaryPrimitives.WriteUInt64BigEndian(destination[sizeof(ulong)..], _b);
		BinaryPrimitives.WriteUInt32BigEndian(destination[(sizeof(ulong) * 2)..], _c);
	}

	public byte[] ToByteArray()
	{
		byte[] bytes = new byte[Length];
		CopyTo(bytes);
		return bytes;
	}

	/// <summary>The leading eight bytes as a big endian ulong, which orders the same way the whole key does.</summary>
	public ulong Prefix => _a;

	public bool Equals(DataStorePartitionKey other)
	{
		return _a == other._a && _b == other._b && _c == other._c;
	}

	public override bool Equals(object? obj)
	{
		return obj is DataStorePartitionKey other && Equals(other);
	}

	/// <summary>Keys are content hashes, so the words need no mixing, only folding down to 32 bits.</summary>
	public override int GetHashCode()
	{
		return unchecked((int)(_a ^ (_a >> 32) ^ _b ^ (_b >> 32) ^ _c));
	}

	public int CompareTo(DataStorePartitionKey other)
	{
		if (_a != other._a)
		{
			return _a < other._a ? -1 : 1;
		}

		if (_b != other._b)
		{
			return _b < other._b ? -1 : 1;
		}

		return _c.CompareTo(other._c);
	}

	/// <summary>Orders this key against raw key bytes, in the same unsigned byte order.</summary>
	public int CompareTo(ReadOnlySpan<byte> other)
	{
		ulong a = BinaryPrimitives.ReadUInt64BigEndian(other);
		if (_a != a)
		{
			return _a < a ? -1 : 1;
		}

		ulong b = BinaryPrimitives.ReadUInt64BigEndian(other[sizeof(ulong)..]);
		if (_b != b)
		{
			return _b < b ? -1 : 1;
		}

		return _c.CompareTo(BinaryPrimitives.ReadUInt32BigEndian(other[(sizeof(ulong) * 2)..]));
	}

	public override string ToString()
	{
		return StringUtils.FormatAsHexString(ToByteArray());
	}

	public static bool operator ==(DataStorePartitionKey left, DataStorePartitionKey right)
	{
		return left.Equals(right);
	}

	public static bool operator !=(DataStorePartitionKey left, DataStorePartitionKey right)
	{
		return !(left == right);
	}

	public static bool operator <(DataStorePartitionKey left, DataStorePartitionKey right) => left.CompareTo(right) < 0;

	public static bool operator >(DataStorePartitionKey left, DataStorePartitionKey right) => left.CompareTo(right) > 0;

	public static bool operator <=(DataStorePartitionKey left, DataStorePartitionKey right) => left.CompareTo(right) <= 0;

	public static bool operator >=(DataStorePartitionKey left, DataStorePartitionKey right) => left.CompareTo(right) >= 0;
}

public readonly struct DataStorePartitionValue : IEquatable<DataStorePartitionValue>
{
	public static bool operator ==(DataStorePartitionValue left, DataStorePartitionValue right)
	{
		return left.Equals(right);
	}

	public static bool operator !=(DataStorePartitionValue left, DataStorePartitionValue right)
	{
		return !left.Equals(right);
	}

	private static readonly ByteArrayComparer s_comparer = new ByteArrayComparer();

	private readonly byte[] _value;
	private readonly byte[] _sortKey;
	private readonly SortedList<byte[], byte[]>? _rows;

	public DataStorePartitionValue(byte[] bytes, bool isFinalized, byte[]? sortKey = null) : this(bytes, isFinalized, DateTime.UtcNow, sortKey)
	{
	}

	public DataStorePartitionValue(byte[] bytes, bool isFinalized, DateTime lastLogWriteTimeUtc, byte[]? sortKey = null)
	{
		_value = bytes;
		_sortKey = sortKey ?? Array.Empty<byte>();
		_rows = null;
		IsFinalized = isFinalized;
		LastLogWriteTimeUtc = lastLogWriteTimeUtc;
	}

	private DataStorePartitionValue(SortedList<byte[], byte[]> rows, bool isFinalized, DateTime lastLogWriteTimeUtc)
	{
		_value = Array.Empty<byte>();
		_sortKey = Array.Empty<byte>();
		_rows = rows;
		IsFinalized = isFinalized;
		LastLogWriteTimeUtc = lastLogWriteTimeUtc;
	}

	/// <summary>
	/// Returns a new immutable value holding this value's rows with <paramref name="sortKey"/> set
	/// (or overwritten) to <paramref name="value"/>. 
	/// </summary>
	public DataStorePartitionValue WithRow(byte[] sortKey, byte[] value, bool isFinalized)
	{
		SortedList<byte[], byte[]> rows = new SortedList<byte[], byte[]>(s_comparer);
		if (_rows != null)
		{
			foreach (KeyValuePair<byte[], byte[]> pair in _rows)
			{
				rows[pair.Key] = pair.Value;
			}
		}
		else
		{
			rows[_sortKey] = _value;
		}
		rows[sortKey] = value;

		return new DataStorePartitionValue(rows, isFinalized, LastLogWriteTimeUtc);
	}

	public void AsObject<TObjectType>(out TObjectType record) where TObjectType : struct, IDataStoreTableObject<TObjectType>
	{
		if (!HasSingleValue)
		{
			throw new Exception("Required sort key");
		}

		TObjectType.Deserialize(GetFirstRow(), out record);
	}

	public bool IsDeleted()
	{
		if (_rows == null)
		{
			return _value.Length == 0;
		}

		if (_rows.Count == 0)
		{
			return true;
		}

		// if any sort key has a value then this partition value is valid
		foreach (KeyValuePair<byte[], byte[]> pair in _rows)
		{
			if (pair.Value.Length != 0)
			{
				return false;
			}
		}

		return true;
	}

	public byte[]? GetRow(byte[] sortKey)
	{
		if (_rows == null)
		{
			return s_comparer.Equals(sortKey, _sortKey) ? _value : null;
		}

		return _rows.TryGetValue(sortKey, out byte[]? value) ? value : null;
	}

	public byte[] GetFirstRow()
	{
		return _rows == null ? _value : _rows.GetValueAtIndex(0);
	}

	/// <summary>
	/// Total byte size of the data held by this value
	/// </summary>
	public long Size
	{
		get
		{
			if (_rows == null)
			{
				return (long)_value.Length + _sortKey.Length;
			}

			long total = 0;
			foreach (KeyValuePair<byte[], byte[]> pair in _rows)
			{
				total += (long)pair.Key.Length + pair.Value.Length;
			}
			return total;
		}
	}

	private bool HasSingleValue => _rows == null || _rows.Count == 1;

	public DateTime LastLogWriteTimeUtc { get; init; }
	public bool IsFinalized { get; init; }

	public bool Equals(DataStorePartitionValue other)
	{
		return _value.Equals(other._value) && _sortKey.Equals(other._sortKey) && Equals(_rows, other._rows);
	}

	public override bool Equals(object? obj)
	{
		return obj is DataStorePartitionValue other && Equals(other);
	}

	public override int GetHashCode()
	{
		return HashCode.Combine(_value, _sortKey, _rows);
	}
}

public interface IDataStoreTableObject<TObjectType>
{
	static abstract byte[] Serialize(TObjectType self);
	static abstract void Deserialize(byte[] payload, out TObjectType record);
	static abstract bool HasSortKey();
	static abstract byte[] GetSortKey(TObjectType self);
}

/// <summary>
/// Raised instead of reporting a lookup as not-found from a degraded partition, for callers that opted in. Such a
/// partition skipped an unreadable segment, so it can not tell a record that was never written from one it failed to
/// read. A hit is still answered normally - only the "does not exist" answer is withheld.
/// </summary>
public class PartitionStateIncompleteException : Exception
{
	public PartitionStateIncompleteException(TableType tableType, KeyspaceId keyspace, string prefix) : base($"Partition {prefix} in keyspace {keyspace} of type {tableType} is missing state from at least one unreadable log segment, so it can not answer whether a record exists")
	{
		TableType = tableType;
		Keyspace = keyspace;
		Prefix = prefix;
	}

	public TableType TableType { get; }
	public KeyspaceId Keyspace { get; }
	public string Prefix { get; }
}

/// <summary>
/// Test-only seams into the partition rebuild. Left null in production; the rebuild only pays a null check for them.
/// </summary>
internal static class DataStoreRebuildTestHooks
{
	/// <summary>
	/// Awaited after a rebuild has finished reading the log but before it reconciles and publishes, letting a test
	/// land writes deterministically in the window that the dirty-key tracking exists to cover.
	/// </summary>
	internal static Func<Task>? BeforeSwapAsync;
}

internal class DataStoreTablePartition<TObjectType> : IDisposable where TObjectType : struct, IDataStoreTableObject<TObjectType>
{
	private readonly ILogger<DataStoreTablePartition<TObjectType>> _logger;
	private readonly Tracer _tracer;
	private readonly KeyspaceId _keyspaceId;
	private readonly TableType _type;
	private readonly string _prefix;
	private readonly Func<KeyspaceId, TObjectType, Task>? _onObjectWritten;
	private readonly bool _compactPartitions;
	private volatile IPartitionRecordStore _store;
	private readonly IDataStoreTableLog _tableLog;
	private DataStoreSegmentId? _lastHydratedSegment;
	private volatile bool _isHydrated;
	/// <summary>
	/// Set when the load that produced the resident state skipped an unreadable segment, so what we serve is known to be
	/// missing records. We keep serving it - one bad segment must not take a partition offline - but callers that cannot
	/// afford a false "does not exist" can ask to be told, see <see cref="PartitionStateIncompleteException"/>.
	/// </summary>
	private volatile bool _isDegraded;
	private volatile Lazy<Task> _hydration = null!;
	private DateTime _lastOperationTimeUtc = DateTime.UtcNow;
	private int _inFlightOperations;
	/// <summary>
	/// Keys mutated by live traffic while a background rebuild is running, so <see cref="RebuildPartitionAsync"/> can
	/// copy their authoritative live values into the shadow store before publishing it. Non-null only for the
	/// duration of a rebuild, which doubles as the "a rebuild is in flight" flag.
	/// </summary>
	private volatile ConcurrentDictionary<DataStorePartitionKey, bool>? _dirtyKeys;
	private readonly Lock _swapLock = new Lock();
	private int _rebuildGeneration;
#pragma warning disable CA1000 // static field is okay here, its usage does not matter on the generic type
	private static UpDownCounter<long>? s_partitionSizeCounter;
	private static Histogram<double>? s_partitionLoadDuration;
	private static Histogram<long>? s_partitionLoadEntries;
	private static Counter<long>? s_partitionSegmentsSkipped;
	private static Counter<long>? s_partitionHydrationWaits;
#pragma warning restore CA1000
	private readonly KeyValuePair<string, object?>[] _metricTags;
	private long _trackedBytes;

	public DataStoreTablePartition(IServiceProvider provider, KeyspaceId keyspaceId, TableType type, string prefix, bool compactPartitions, Func<KeyspaceId, TObjectType, Task>? onObjectWritten = null)
	{
		_logger = provider.GetRequiredService<ILogger<DataStoreTablePartition<TObjectType>>>();
		_tracer = provider.GetRequiredService<Tracer>();
		_keyspaceId = keyspaceId;
		_type = type;
		_prefix = prefix;
		_onObjectWritten = onObjectWritten;
		_tableLog = provider.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspaceId, type, prefix);

		_compactPartitions = compactPartitions;
		_store = CreateRecordStore();

		LazyInitializer.EnsureInitialized(ref s_partitionSizeCounter, () =>
			DataStoreTelemetry.Meter.CreateUpDownCounter<long>(
				"datastore.partition.size",
				unit: "Byte",
				description: "Current total byte size of all values held in a DataStore partition."));

		// Only duration and entry count go to the meter, and deliberately without the prefix - a tag per prefix would be
		// thousands of series per table. The per load log line carries the prefix and the rest of the detail.
		LazyInitializer.EnsureInitialized(ref s_partitionLoadDuration, () =>
			DataStoreTelemetry.Meter.CreateHistogram<double>(
				"datastore.partition.load.duration",
				unit: "ms",
				description: "Wall time spent reading a DataStore partition's log into memory."));
		LazyInitializer.EnsureInitialized(ref s_partitionLoadEntries, () =>
			DataStoreTelemetry.Meter.CreateHistogram<long>(
				"datastore.partition.load.entries",
				description: "Log entries replayed to load a DataStore partition into memory."));
		// A partition quietly serving an incomplete view of its log is what this counter exists to make alertable
		LazyInitializer.EnsureInitialized(ref s_partitionSegmentsSkipped, () =>
			DataStoreTelemetry.Meter.CreateCounter<long>(
				"datastore.partition.load.segments_skipped",
				description: "Log segments that could not be read and were skipped while loading a DataStore partition, leaving it missing records."));
		// The count of reqiests that has needed to wait on hydration.
		LazyInitializer.EnsureInitialized(ref s_partitionHydrationWaits, () =>
			DataStoreTelemetry.Meter.CreateCounter<long>(
				"datastore.partition.hydration.waits",
				description: "Requests that had to wait for a DataStore partition to be hydrated before they could be served."));

		_metricTags = new KeyValuePair<string, object?>[]
		{
			new("datastore.table_type", _type.ToString()),
			new("datastore.keyspace", _keyspaceId.ToString()),
		};

		_hydration = CreateHydrationLazy();
	}

	/// <summary>
	/// Builds a record store for this partition. Any single-value (no sort key) table can use the compact
	/// pointer-free store when enabled.
	/// </summary>
	private IPartitionRecordStore CreateRecordStore()
	{
		if (_compactPartitions && !TObjectType.HasSortKey())
		{
			return new CompactPartitionStore();
		}

		return new DictionaryRecordStore();
	}

	/// <summary>
	/// Builds the single-flight hydration gate. <see cref="LazyThreadSafetyMode.ExecutionAndPublication"/>
	/// guarantees the factory runs exactly once even under concurrent access, so a single caller performs
	/// the hydration and every other caller awaits the same Task. Hydration runs with
	/// <see cref="CancellationToken.None"/> so that one caller cancelling its request never aborts the shared
	/// hydration for the others.
	/// </summary>
	private Lazy<Task> CreateHydrationLazy()
	{
		return new Lazy<Task>(RunHydrationAsync, LazyThreadSafetyMode.ExecutionAndPublication);
	}

	private async Task RunHydrationAsync()
	{
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.hydrate")
			.SetAttribute("type", _type.ToString())
			.SetAttribute("keyspace", _keyspaceId.ToString())
			.SetAttribute("prefix", _prefix);

		await HydratePartitionAsync(cancellationToken: CancellationToken.None);

		// Mark hydrated once the (single) hydration attempt has run to completion, including the case where a
		// corrupt segment stream was logged and skipped inside HydratePartitionAsync. If hydration throws an
		// unhandled exception the Task faults instead, and EnsureHydrationAsync drops the cached gate so the
		// next access retries - matching the old retry-on-next-operation behaviour.
		_isHydrated = true;
	}

	public bool IsEmpty => _store.IsEmpty;

	public bool IsHydrated => _isHydrated;

	/// <summary>True when the load that produced the resident state could not read every segment of the log.</summary>
	public bool IsDegraded => _isDegraded;

	/// <summary>
	/// Reports what it cost to read this partition's log into memory. <paramref name="entriesRead"/> against
	/// <paramref name="recordsResident"/> gives the duplicate ratio - how much of the replay was superseded by a later
	/// entry for the same key - and <paramref name="merges"/> is how often the record store rebuilt its snapshot while
	/// absorbing the load, which is what makes a large partition expensive to hydrate one entry at a time.
	/// <paramref name="segmentsSkipped"/> is non zero when part of the log could not be read, so the records those
	/// segments held are missing from what is now resident.
	/// </summary>
	private void ReportLoad(string operation, long startTimestamp, long entriesRead, long payloadBytes, int segmentsRead, int segmentsSkipped, int recordsResident, long merges)
	{
		double elapsedMs = Stopwatch.GetElapsedTime(startTimestamp).TotalMilliseconds;

		KeyValuePair<string, object?>[] tags = new KeyValuePair<string, object?>[_metricTags.Length + 1];
		_metricTags.CopyTo(tags, 0);
		tags[^1] = new KeyValuePair<string, object?>("datastore.load_operation", operation);

		s_partitionLoadDuration!.Record(elapsedMs, tags);
		s_partitionLoadEntries!.Record(entriesRead, tags);
		if (segmentsSkipped != 0)
		{
			s_partitionSegmentsSkipped!.Add(segmentsSkipped, tags);
		}

		_logger.LogInformation("Loaded partition {Type} {Keyspace} {Prefix} by {LoadOperation}: replayed {EntriesRead} entries from {SegmentsRead} segments ({PayloadBytes} payload bytes) leaving {RecordsResident} records resident, {SnapshotMerges} snapshot merges, {SegmentsSkipped} segments skipped, in {ElapsedMs} ms", _type, _keyspaceId, _prefix, operation, entriesRead, segmentsRead, payloadBytes, recordsResident, merges, segmentsSkipped, elapsedMs);

		if (segmentsSkipped != 0)
		{
			_logger.LogWarning("Partition {Type} {Keyspace} {Prefix} skipped {SegmentsSkipped} unreadable segments during {LoadOperation} and is serving an incomplete view of its log", _type, _keyspaceId, _prefix, segmentsSkipped, operation);
		}
	}

	/// <summary>Applies a signed byte-size delta (returned by the record store) to the tracked size and the partition size counter.</summary>
	private void ApplyTrackedBytesDelta(long delta)
	{
		if (delta == 0)
		{
			return;
		}
		Interlocked.Add(ref _trackedBytes, delta);
		s_partitionSizeCounter!.Add(delta, _metricTags);
	}

	/// <summary>
	/// Applies an upsert to the resident store, recording the key while a background rebuild is running so the
	/// rebuild copies this (newer) live value into its shadow store before publishing.
	/// </summary>
	private void UpsertRecord(DataStorePartitionKey key, DataStorePartitionValue value)
	{
		if (_dirtyKeys == null)
		{
			ApplyTrackedBytesDelta(_store.Upsert(key, value));
			_dirtyKeys?.TryAdd(key, true);
			return;
		}

		lock (_swapLock)
		{
			// Re-read both fields: if the swap happened while we waited, this lands in the freshly published store
			// and no longer needs to be tracked.
			ApplyTrackedBytesDelta(_store.Upsert(key, value));
			_dirtyKeys?.TryAdd(key, true);
		}
	}

	/// <summary>Removal counterpart to <see cref="UpsertRecord"/>.</summary>
	private void RemoveRecord(DataStorePartitionKey key)
	{
		if (_dirtyKeys == null)
		{
			ApplyTrackedBytesDelta(_store.Remove(key));
			// see UpsertRecord: closes the window where a rebuild publishes between the check and the write
			_dirtyKeys?.TryAdd(key, true);
			return;
		}

		lock (_swapLock)
		{
			ApplyTrackedBytesDelta(_store.Remove(key));
			_dirtyKeys?.TryAdd(key, true);
		}
	}

	/// <summary>
	/// Records a user-facing operation: refreshes the idle timer and tracks the operation as in-flight until disposed.
	/// </summary>
	/// <returns></returns>
	private OperationScope BeginOperation()
	{
		_lastOperationTimeUtc = DateTime.UtcNow;
		Interlocked.Increment(ref _inFlightOperations);
		return new OperationScope(this);
	}

	private readonly struct OperationScope(DataStoreTablePartition<TObjectType> partition) : IDisposable
	{
		public void Dispose() => Interlocked.Decrement(ref partition._inFlightOperations);
	}

	/// <summary>
	/// Makes sure the partition is resident, hydrating it if it is not, and returns true when this call was the one that
	/// performed the hydration rather than joining one already in flight.
	/// </summary>
	/// <param name="token">Cancels this caller's wait only, never the shared hydration.</param>
	/// <param name="onRequestPath">
	/// Clear for the speculative startup hydration and the background incremental hydration, which exist precisely to pay
	/// this cost off the request path. Those calls are excluded from the hydration wait counter - counting the work that
	/// removes request stalls as if it were one would make the counter useless.
	/// </param>
	public async Task<bool> EnsureHydrationAsync(CancellationToken token, bool onRequestPath = true)
	{
		if (_isHydrated)
		{
			return false;
		}

		if (onRequestPath)
		{
			s_partitionHydrationWaits!.Add(1, _metricTags);
		}

		Lazy<Task> hydration = _hydration;
		bool startedHydration = !hydration.IsValueCreated;
		Task hydrationTask = hydration.Value;

		try
		{
			await hydrationTask.WaitAsync(token);
		}
		catch
		{
			// If the shared hydration itself faulted, drop the cached gate so the next access retries rather than
			// replaying the same failure forever. A caller-only cancellation (task still pending/succeeded) leaves
			// the gate in place for the other callers.
			if (hydrationTask.IsFaulted && ReferenceEquals(_hydration, hydration))
			{
				_hydration = CreateHydrationLazy();
			}
			throw;
		}

		return startedHydration;
	}

	/// <summary>
	/// Rebuilds the resident state from the durable log without ever leaving the hydrated state.
	///
	/// </summary>
	private async Task RebuildPartitionAsync(CancellationToken token)
	{
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.rebuild")
			.SetAttribute("type", _type.ToString())
			.SetAttribute("keyspace", _keyspaceId.ToString())
			.SetAttribute("prefix", _prefix);

		long startTimestamp = Stopwatch.GetTimestamp();
		long entriesRead = 0;
		long payloadBytes = 0;
		int segmentsRead = 0;
		int segmentsSkipped = 0;
		DataStoreSegmentId? countedSegment = null;

		int generation = Volatile.Read(ref _rebuildGeneration);

		IPartitionRecordStore shadow = CreateRecordStore();
		// The bulk load reports the total it wrote and each later reconciliation returns its own delta, so we never have
		// to enumerate the finished shadow to size it - that would materialize every value in the partition.
		long shadowBytes = 0;
		DataStoreSegmentId? lastSegment = null;

		bool storeWasUpdated = false;
		// Publish the tracking set BEFORE flushing, so a write cannot land in the gap between the two: anything from
		// here on is recorded, and anything earlier is closed into a segment by the flush below.
		_dirtyKeys = new ConcurrentDictionary<DataStorePartitionKey, bool>();
		try
		{
			// Close the open segment so its entries are persisted and visible to the enumeration below, which
			// deliberately skips the segment still being written. Without this, a write that had only reached the open
			// segment would be dropped by the swap - the same hazard TryDehydrateIfIdleAsync flushes to avoid. We are
			// on the background GC poll and hold no lock here, so the upload costs no request latency.
			await _tableLog.FlushAsync();

			// The shadow is private to this rebuild until the swap below, so it can be filled in one pass rather than
			// absorbing the replay one entry at a time.
			async IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> ReadLogAsync()
			{
				await foreach ((DataStoreSegmentId segmentId, DataStorePartitionKey key, byte[] b) in _tableLog.GetEntriesAsync(startSegment: null, onSegmentSkipped: (_, _) => segmentsSkipped++, cancellationToken: token))
				{
					if (token.IsCancellationRequested)
					{
						yield break;
					}

					entriesRead++;
					payloadBytes += b.Length;
					if (countedSegment == null || !countedSegment.Value.Equals(segmentId))
					{
						// entries arrive grouped by segment, so a change of id means we moved on to the next one
						segmentsRead++;
						countedSegment = segmentId;
					}

					lastSegment = segmentId;
					// an empty payload is a tombstone, which the bulk load resolves as a delete
					yield return (key, new DataStorePartitionValue(b, isFinalized: true, segmentId.AsTimeOffset().DateTime));
				}
			}

			shadowBytes = await shadow.BulkLoadAsync(ReadLogAsync());

			if (token.IsCancellationRequested)
			{
				// abandon the partial shadow, the resident store is untouched and the next GC pass retries
				return;
			}

			Func<Task>? beforeSwap = DataStoreRebuildTestHooks.BeforeSwapAsync;
			if (beforeSwap != null)
			{
				await beforeSwap();
			}

			lock (_swapLock)
			{
				if (Volatile.Read(ref _rebuildGeneration) != generation)
				{
					// the partition was dropped or dehydrated under us - publishing now would resurrect stale state
					return;
				}

				storeWasUpdated = true;
				// Whatever live traffic wrote during the rebuild wins over what the enumeration read for that key.
				foreach (DataStorePartitionKey dirtyKey in _dirtyKeys.Keys)
				{
					if (_store.TryGetValue(dirtyKey, out DataStorePartitionValue live))
					{
						shadowBytes += shadow.Upsert(dirtyKey, live);
					}
					else
					{
						shadowBytes += shadow.Remove(dirtyKey);
					}
				}

				// Re-point the size counter at the rebuilt total in one step so it cannot drift across the swap.
				long previousTrackedBytes = Interlocked.Exchange(ref _trackedBytes, shadowBytes);
				s_partitionSizeCounter!.Add(shadowBytes - previousTrackedBytes, _metricTags);

				_store = shadow;
				// A rebuild reads the whole log, so it also decides completeness - this is what clears the flag once an
				// unreadable segment has been re-downloaded or aged out.
				_isDegraded = segmentsSkipped != 0;
				// The full enumeration is authoritative for where an incremental hydration should resume. If one ran
				// concurrently and got further, this walks it back and the next incremental re-reads a segment or two,
				// which is harmless because applying an entry twice is idempotent.
				_lastHydratedSegment = lastSegment;
			}
		}
		catch (InvalidStreamException e)
		{
			// The replay isolates bad segments, so reaching here means the failure was not contained to one of them and the
			// rebuilt state cannot be trusted - keep serving what we already have, unchanged.
			_logger.LogError(e, "Invalid stream when rebuilding table log {Type} {Keyspace} {Prefix}, keeping the current in memory state", _type, _keyspaceId, _prefix);
		}
		finally
		{
			_dirtyKeys = null;
			if (storeWasUpdated)
			{
				ReportLoad("rebuild", startTimestamp, entriesRead, payloadBytes, segmentsRead, segmentsSkipped, shadow.Count, shadow.MergeCount);
			}
		}
	}

	/// <summary>
	/// Evicts this partition's in-memory contents if it has been idle for at least <paramref name="idleThreshold"/>.
	/// This is the dehydration counterpart to hydration: the data remains durable in the segment logs and is lazily
	/// reloaded by EnsureHydrationAsync on the next operation, so dropping the in-memory state is lossless.
	/// </summary>
	/// <returns>true if the partition was dehydrated.</returns>
	public async Task<bool> TryDehydrateIfIdleAsync(TimeSpan idleThreshold, CancellationToken cancellationToken)
	{
		if (!_isHydrated)
		{
			// Also covers the case where the first (full) hydration is still running: _isHydrated is only set
			// once RunHydrationAsync has completed, so we never dehydrate a partition mid-hydration.
			return false;
		}

		if (Volatile.Read(ref _inFlightOperations) > 0)
		{
			// an operation is mid-flight, evicting now could pull the resident records out from under it
			return false;
		}

		if (_dirtyKeys != null)
		{
			// a background rebuild is running; let it finish rather than racing its swap - the next pass can evict
			return false;
		}

		if (DateTime.UtcNow - _lastOperationTimeUtc < idleThreshold)
		{
			// touched too recently
			return false;
		}

		if (cancellationToken.IsCancellationRequested)
		{
			return false;
		}

		// Flush the log first so the current (still open) segment is closed and persisted. Until that happens the
		// latest writes live only in the in-memory store and the open segment file, which GetEntriesAsync cannot
		// re-read, so clearing the store without flushing would lose those writes until the next periodic flush. Flushing here
		// keeps dehydration lossless regardless of caller.
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.dehydrate");
		await _tableLog.FlushAsync();

		// a write may have started during the flush - if so, leave the partition resident and try again next pass
		if (Volatile.Read(ref _inFlightOperations) > 0)
		{
			return false;
		}

		// discard the resident state, so any rebuild that started before this point must not publish
		Interlocked.Increment(ref _rebuildGeneration);
		_store.Clear();
		long previousTrackedBytes = Interlocked.Exchange(ref _trackedBytes, 0);
		if (previousTrackedBytes != 0)
		{
			s_partitionSizeCounter!.Add(-previousTrackedBytes, _metricTags);
		}
		_lastHydratedSegment = null;
		// nothing resident to be incomplete any more, and the next hydration re-reads the whole log and decides this again
		_isDegraded = false;
		// Publish a fresh single-flight gate before dropping _isHydrated so the next access re-hydrates via the
		// new gate instead of awaiting the stale, already-completed hydration Task. The volatile write ordering
		// guarantees any caller that observes _isHydrated == false also observes the new gate.
		_hydration = CreateHydrationLazy();
		_isHydrated = false;
		return true;
	}

	/// <param name="incremental">Resume from where this partition last read instead of replaying the whole log.</param>
	/// <param name="announcedSegment">
	/// The segment an incremental hydration was triggered for, if any. The replay starts no later than this segment, so
	/// it can only pull the start point back - an announced segment newer than where we last read changes nothing,
	/// because that replay already reaches it.
	/// </param>
	/// <param name="cancellationToken"></param>
	private async Task HydratePartitionAsync(bool incremental = false, DataStoreSegmentId? announcedSegment = null, CancellationToken cancellationToken = default(CancellationToken))
	{
		long startTimestamp = Stopwatch.GetTimestamp();
		long mergesBefore = _store.MergeCount;
		long entriesRead = 0;
		long payloadBytes = 0;
		int segmentsRead = 0;
		int segmentsSkipped = 0;
		DataStoreSegmentId? countedSegment = null;

		try
		{
			DataStoreSegmentId? startSegment = incremental ? _lastHydratedSegment : null;
			if (incremental && announcedSegment != null && startSegment != null && announcedSegment.Value.CompareTo(startSegment.Value) < 0)
			{
				// The announced segment is the whole reason this hydration runs, and the replay starts at the segment it
				// is given and covers everything newer. Segment ids only have second granularity and come from other
				// pods, so an announced segment can sort older than where we last read - starting from
				// _lastHydratedSegment would then skip exactly the segment we were told to pick up. Clamp back to
				// whichever of the two is older; re-reading entries we have already applied is idempotent.
				// A null _lastHydratedSegment is already the oldest possible start - it replays the entire log - so it
				// is deliberately left alone rather than narrowed to the announced segment.
				startSegment = announcedSegment;
			}

			DataStoreSegmentId? lastSegmentRead = null;
			async IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> ReadLogAsync()
			{
				await foreach ((DataStoreSegmentId segmentId, DataStorePartitionKey key, byte[] b) in _tableLog.GetEntriesAsync(startSegment: startSegment, onSegmentSkipped: (_, _) => segmentsSkipped++, cancellationToken: cancellationToken))
				{
					if (cancellationToken.IsCancellationRequested)
					{
						yield break;
					}

					entriesRead++;
					payloadBytes += b.Length;
					if (countedSegment == null || !countedSegment.Value.Equals(segmentId))
					{
						// entries arrive grouped by segment, so a change of id means we moved on to the next one
						segmentsRead++;
						countedSegment = segmentId;
					}

					lastSegmentRead = segmentId;
					// an empty payload is a tombstone - this entry was deleted
					yield return (key, new DataStorePartitionValue(b, isFinalized: true, segmentId.AsTimeOffset().DateTime));
				}
			}

			if (incremental)
			{
				// An incremental hydration runs against a live, already hydrated partition, so every entry has to go
				// through the normal write path - it is what keeps the size accounting straight and lets a rebuild see
				// these as writes it must not overwrite.
				await foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in ReadLogAsync())
				{
					if (value.IsDeleted())
					{
						RemoveRecord(key);
					}
					else
					{
						UpsertRecord(key, value);
					}

					_lastHydratedSegment = lastSegmentRead;
				}
			}
			else
			{
				// A cold hydration replaces the whole resident state, so anything still in the store is stale - a write
				// that raced dehydration, which is durable in the log and about to be replayed anyway. Clearing rather
				// than assuming empty also keeps a bulk load, which rejects a non-empty store, from being able to wedge
				// a partition that can then never hydrate again.
				_store.Clear();
				long residentBytes = await _store.BulkLoadAsync(ReadLogAsync());

				// Point the size accounting at the loaded total in one step rather than tracking it per entry.
				long previousTrackedBytes = Interlocked.Exchange(ref _trackedBytes, residentBytes);
				s_partitionSizeCounter!.Add(residentBytes - previousTrackedBytes, _metricTags);

				// Only once the load has completed - a load that published nothing must not move the resume point.
				_lastHydratedSegment = lastSegmentRead;
			}

			// A cold hydration reads the whole log and so decides completeness outright. An incremental one only reads the
			// tail: it can discover missing state but never establish that there is none, so it can only set the flag.
			if (!incremental)
			{
				_isDegraded = segmentsSkipped != 0;
			}
			else if (segmentsSkipped != 0)
			{
				_isDegraded = true;
			}

			_isHydrated = true;
		}
		catch (InvalidStreamException e)
		{
			// The replay isolates bad segments, so reaching here means the load stopped part way through and what is
			// resident is only what it managed to apply - flag that rather than serving it as if it were complete.
			_isDegraded = true;
			_logger.LogError(e, "Invalid stream when parsing table log {Type} {Keyspace} {Prefix}, the partition is missing records until it is rebuilt", _type, _keyspaceId, _prefix);
		}
		finally
		{
			ReportLoad(incremental ? "incremental hydration" : "hydration", startTimestamp, entriesRead, payloadBytes, segmentsRead, segmentsSkipped, _store.Count, _store.MergeCount - mergesBefore);
		}
	}

	public async Task InsertAsync(DataStorePartitionKey key, TObjectType record, bool isFinalized, CancellationToken cancellationToken)
	{
		using OperationScope op = BeginOperation();
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.insert_record");
		await EnsureHydrationAsync(cancellationToken);

		cancellationToken.ThrowIfCancellationRequested();

		bool hasSortKey = TObjectType.HasSortKey();
		byte[] payload = TObjectType.Serialize(record);
		
		// only commit to the log if this record is finalized
		// we have to always commit values to the log even if they are not finalized as they are needed in redis to be able to finalize a put from a separate pod
		// TODO: Could we insert it only into the value cache of redis while avoiding commiting it to log? That way its automatically only short lived
		//if (isFinalized)
		{
			bool writeToLog = true;
			bool forceWriteToLog = false;
			if (_store.TryGetValue(key, out DataStorePartitionValue value))
			{
				byte[] oldPayload;
				if (hasSortKey)
				{
					byte[] sortKey = TObjectType.GetSortKey(record);
					byte[]? p = value.GetRow(sortKey);

					if (p != null)
					{
						oldPayload = p;
					}
					else
					{
						// if we had no payload then we should always refresh
						forceWriteToLog = true;
						oldPayload = null!;
					}
				}
				else
				{
					oldPayload = value.GetFirstRow();
				}

				// do not write the same bytes again if we wrote them recently. Not conditioned on IsFinalized - the log
				// holds payloads only, so finalization says nothing about whether these bytes are already durable
				if (!forceWriteToLog && !ShouldRefresh(value.LastLogWriteTimeUtc) && ByteArrayComparer.Default.Equals(payload, oldPayload))
				{
					writeToLog = false;
				}
			}

			if (writeToLog)
			{
				using DataStoreOperation _ = _tracer.BeginDataStoreOperation("datastore.update_log");
				await _tableLog.InsertAsync(key, payload, cancellationToken: cancellationToken);

				if (_onObjectWritten != null)
				{
					await _onObjectWritten.Invoke(_keyspaceId, record);
				}
			}

			// Always republish: the caller's isFinalized has to win, since a put whose blobs went missing must take a
			// finalized record back to non-finalized. A suppressed write left the durable copy alone, so keep its write
			// time - restamping it would stop the keep-alive from ever firing.
			DataStorePartitionValue newValue = writeToLog
				? new DataStorePartitionValue(payload, isFinalized)
				: new DataStorePartitionValue(payload, isFinalized, value.LastLogWriteTimeUtc);
			UpsertRecord(key, newValue);
		}
	}

	private async Task RefreshAsync(DataStorePartitionKey key, DataStorePartitionValue partitionValue, bool isFinalized, CancellationToken cancellationToken)
	{
		await EnsureHydrationAsync(cancellationToken);

		cancellationToken.ThrowIfCancellationRequested();

		if (!isFinalized)
		{
			throw new Exception("Refreshing non-finalized records is not supported");
		}

		// TODO: Refresh all sort key permutations of the value
		byte[] payload = partitionValue.GetFirstRow();
		bool writeToLog = true;
		if (_store.TryGetValue(key, out DataStorePartitionValue value))
		{
			// see InsertAsync for why this does not test IsFinalized
			if (!ShouldRefresh(value.LastLogWriteTimeUtc) && ByteArrayComparer.Default.Equals(payload, value.GetFirstRow()))
			{
				writeToLog = false;
			}
		}

		if (writeToLog)
		{
			using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.update_log");
			Task? onObjectWrittenTask = null;
			if (_onObjectWritten != null)
			{
				TObjectType.Deserialize(payload, out TObjectType record);
				onObjectWrittenTask = _onObjectWritten.Invoke(_keyspaceId, record);
			}
			await _tableLog.InsertAsync(key, payload, cancellationToken: cancellationToken);
			if (onObjectWrittenTask != null)
			{
				await onObjectWrittenTask;
			}
		}

		// see InsertAsync - a suppressed refresh keeps the durable copy's write time
		DataStorePartitionValue newValue = writeToLog
			? new DataStorePartitionValue(payload, isFinalized)
			: new DataStorePartitionValue(payload, isFinalized, value.LastLogWriteTimeUtc);
		UpsertRecord(key, newValue);
	}

	/// <summary>
	/// True when the durable copy is old enough that the next write must go through even if nothing changed, landing the
	/// record in a fresh segment. The log GC drops whole segment files past <see cref="GCSettings.LastAccessCutoff"/>,
	/// so this is the only thing keeping an unchanging record alive.
	/// </summary>
	private static bool ShouldRefresh(DateTime lastLogWriteTimeUtc)
	{
		// UtcNow, not Now - DateTime carries no Kind here, so a local Now silently shifted this by the pod's offset
		if (lastLogWriteTimeUtc < DateTime.UtcNow.AddDays(-7))
		{
			// if the record is more than 7 days old we touch it to make sure its kept alive
			return true;
		}

		return false;
	}

	public async Task EnsureRefreshAsync(DataStorePartitionKey key, CancellationToken cancellationToken)
	{
		using OperationScope op = BeginOperation();
		await EnsureHydrationAsync(cancellationToken);

		cancellationToken.ThrowIfCancellationRequested();

		if (_store.TryGetValue(key, out DataStorePartitionValue value))
		{
			await RefreshAsync(key, value, isFinalized: true, cancellationToken);
		}
	}

	/// <summary>
	/// Looks up a key. With <paramref name="throwOnIncompleteState"/> a miss against a degraded partition raises
	/// <see cref="PartitionStateIncompleteException"/> instead of reporting the record as absent - for the callers where a
	/// wrong "no" destroys data, not for ordinary reads which are happy to treat a degraded miss as a miss.
	/// </summary>
	public async Task<DataStorePartitionValue?> FindAsync(DataStorePartitionKey key, bool consistentRead, bool throwOnIncompleteState, CancellationToken cancellationToken)
	{
		using OperationScope op = BeginOperation();
		bool shouldAttemptConsistentRead = consistentRead && _tableLog.ReadRecentValueSupported;
		Task<byte[]?> readTask = shouldAttemptConsistentRead ? _tableLog.ReadRecentValueAsync(key) : Task.FromResult<byte[]?>(null);
		await EnsureHydrationAsync(cancellationToken);

		cancellationToken.ThrowIfCancellationRequested();

		if (_store.TryGetValue(key, out DataStorePartitionValue value))
		{
			// object was requested, refresh it if we last read it a while ago to make sure it stays alive
			bool shouldRefresh = ShouldRefresh(value.LastLogWriteTimeUtc);
			
			try
			{
				if (shouldRefresh)
				{
					await RefreshAsync(key, value, isFinalized: true, cancellationToken);
				}
			}
			catch (Exception)
			{
				// invalid object, ignore it
				return null;
			}

			if (shouldAttemptConsistentRead)
			{
				// old value exists but consistent read was requested so we use the recent value if present as that should always be more up to date
				byte[]? recentValue = await readTask;
				if (recentValue != null)
				{
					// if we had an old value we just assume the finalization is the same
					return new DataStorePartitionValue(recentValue, isFinalized: value.IsFinalized);
				}
				// if the partition hasn't been changed recently we return the value we have in our local lookup
			}

			if (value.IsDeleted())
			{
				// a skipped segment could hold a write that came after this delete, so on a degraded partition a tombstone
				// is no more trustworthy than any other miss
				ThrowIfStateIncomplete(throwOnIncompleteState);
				return null;
			}
			return value;
		}

		// no old value found
		if (shouldAttemptConsistentRead)
		{
			// consistent read requested - we check to see if this was recently written
			byte[]? recentValue = await readTask;
			if (recentValue != null)
			{
				// no old value found which means it is likely not finalized, but technically it could be and we just haven't read it back from object store yet
				return new DataStorePartitionValue(recentValue, isFinalized: false);
			}
		}

		ThrowIfStateIncomplete(throwOnIncompleteState);
		return null;
	}

	/// <summary>
	/// Refuses to answer "this record does not exist" from a partition that is missing part of its log. Only misses need
	/// this - finding a record proves it is there whatever else was lost.
	/// </summary>
	private void ThrowIfStateIncomplete(bool throwOnIncompleteState)
	{
		if (throwOnIncompleteState && _isDegraded)
		{
			throw new PartitionStateIncompleteException(_type, _keyspaceId, _prefix);
		}
	}

	public async Task DeleteAsync(DataStorePartitionKey key, CancellationToken cancellationToken)
	{
		using OperationScope op = BeginOperation();
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.delete_record");
		await EnsureHydrationAsync(cancellationToken);

		// insert the delete record into the log
		await _tableLog.InsertAsync(key, Array.Empty<byte>(), cancellationToken: cancellationToken);

		RemoveRecord(key);
	}

	public async IAsyncEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> EnumerateRecordsAsync([EnumeratorCancellation] CancellationToken cancellationToken)
	{
		using OperationScope op = BeginOperation();
		// this is a full scan, used by the ref GC to walk every record, so a hydration here is not a request stalling on a
		// cold partition - counting it would drown out the signal the wait counter exists for
		await EnsureHydrationAsync(cancellationToken, onRequestPath: false);

		foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in _store.Enumerate())
		{
			yield return (key, value);
		}
	}

	public async Task<long> DropPartitionAsync(CancellationToken cancellationToken)
	{
		// tell any in-flight rebuild not to publish over the dropped state
		Interlocked.Increment(ref _rebuildGeneration);
		await _tableLog.DropPartitionAsync(cancellationToken);
		long countOfEntries = _store.Count;
		_store.Clear();
		long previousTrackedBytes = Interlocked.Exchange(ref _trackedBytes, 0);
		if (previousTrackedBytes != 0)
		{
			s_partitionSizeCounter!.Add(-previousTrackedBytes, _metricTags);
		}
		return countOfEntries;
	}

	public async Task RunGarbageCollectionAsync(CancellationToken cancellationToken)
	{
		bool gcHappened = await _tableLog.RunGarbageCollectionAsync(cancellationToken);

		if (!gcHappened)
		{
			return;
		}

		Lazy<Task> hydration = _hydration;
		if (!_isHydrated && !hydration.IsValueCreated)
		{
			// Nothing is resident and nobody is hydrating, so no in-memory state can still reference a collected
			// segment. Rebuilding would pull the entire partition into memory for no reason.
			return;
		}

		if (!_isHydrated)
		{
			// A first hydration is in flight; let it finish rather than rebuilding on top of a half-built store. We
			// are on the background GC poll here, so waiting costs no request latency.
			try
			{
				await hydration.Value;
			}
			catch (Exception e)
			{
				_logger.LogError(e, "Hydration faulted while waiting to rebuild {Type} {Keyspace} {Prefix}, skipping the post GC rebuild", _type, _keyspaceId, _prefix);
				return;
			}
		}

		await RebuildPartitionAsync(cancellationToken);
	}

	public void Dispose()
	{
		long previousTrackedBytes = Interlocked.Exchange(ref _trackedBytes, 0);
		if (previousTrackedBytes != 0)
		{
			s_partitionSizeCounter!.Add(-previousTrackedBytes, _metricTags);
		}
	}

	public async Task IncrementallyHydrateAsync(DataStoreSegmentId newSegment, CancellationToken cancellationToken)
	{
		// driven by a cloud event announcing a new segment, so this is a background hydration and not a request stalling on one
		bool hydrationHappened = await EnsureHydrationAsync(cancellationToken, onRequestPath: false);
		if (hydrationHappened)
		{
			// we were not hydrated at all so this hydration will have included the latest segment
			return;
		}

		// Hydrate everything from where we last read onwards, which normally already covers the announced segment. It is
		// passed in only to pull that starting point back if it turns out to be older, never to narrow the replay down
		// to itself - any other segment written since we last hydrated has to come along too.
		await HydratePartitionAsync(incremental: true, announcedSegment: newSegment, cancellationToken: cancellationToken);
	}
}
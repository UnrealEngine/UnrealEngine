// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.Diagnostics.Metrics;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using Jupiter.Common;
using Jupiter.Common.Implementation;
using Microsoft.Extensions.DependencyInjection;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Options;
using OpenTelemetry.Trace;

namespace Jupiter.DataStore;

/// <summary>
/// A partition key: the twenty bytes hash
/// Stored big endian, so comparing the words in order is the same as comparing the bytes in order.
/// </summary>
public readonly struct DataStorePartitionKey : IEquatable<DataStorePartitionKey>, IComparable<DataStorePartitionKey>
{
	/// <summary>Bytes in a key. Every key is an iohash, which is this length.</summary>
	public const int Length = 20;

	private readonly ulong _a;
	private readonly ulong _b;
	private readonly uint _c;

	// Word access avoids serialization when projecting Block-local compact keys.
	internal ulong Middle => _b;
	internal uint Suffix => _c;
	[MethodImpl(MethodImplOptions.AggressiveInlining)]
	internal DataStorePartitionKey(ulong prefix, ulong middle, uint suffix)
	{
		_a = prefix;
		_b = middle;
		_c = suffix;
	}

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
		Span<byte> bytes = stackalloc byte[Length];
		CopyTo(bytes);
		return Convert.ToHexString(bytes);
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
		record = TObjectType.WithStorageState(record, IsFinalized);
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

public interface IDataStoreTableObject<TObjectType> where TObjectType : struct, IDataStoreTableObject<TObjectType>
{
	static abstract byte[] Serialize(TObjectType self);
	static abstract void Deserialize(byte[] payload, out TObjectType record);

	/// <summary>Describe a source inconsistency that does not prevent importing a complete record.</summary>
	static virtual string? GetImportWarning(TObjectType record) => null;

	/// <summary>Merge observed state for one key without I/O, use refresh or mutation allocation.</summary>
	/// <remarks>Only tables declaring merge capabilities implement this; regional presence is not inferred.</remarks>
	static virtual DataStoreMergeResult<TObjectType> Merge(TObjectType? resident, TObjectType incoming)
		=> throw new NotSupportedException("This table does not support record merging.");

	/// <summary>Supported merge semantics. Mutation enables native replay merging independently of writer rollout.</summary>
	static virtual DataStoreMergeCapabilities MergeCapabilities => DataStoreMergeCapabilities.None;

	/// <summary>Bounded prefix needed to merge records without loading their bodies. Required with Mutation.</summary>
	internal static virtual int MergeHeaderLength => 0;

	/// <summary>Decode a merge projection, including payload identity, from the bounded prefix and full serialized length.</summary>
	/// <remarks>The projection must support the same validation and Merge decisions as a complete record.</remarks>
	internal static virtual TObjectType ReadMergeHeader(ReadOnlySpan<byte> header, int serializedLength)
		=> throw new NotSupportedException("Mutation replay requires merge-header decoding.");

	/// <summary>Read the mutation metadata from a complete record or merge projection.</summary>
	internal static virtual DataStoreMergeMetadata GetMergeMetadata(TObjectType record)
		=> throw new NotSupportedException("Mutation replay requires merge metadata.");

	/// <summary>Update metadata in an existing native header without changing its size or payload identity.</summary>
	internal static virtual void WriteMergeMetadata(Span<byte> header, DataStoreMergeMetadata metadata)
		=> throw new NotSupportedException("Mutation replay requires merge-header updates.");

	/// <summary>Whether the resident payload projection may carry a native mutation. False avoids loading legacy bodies.</summary>
	internal static virtual bool MayHaveNativeMutation(ReadOnlySpan<byte> header) => true;

	/// <summary>Decode logical visibility and persisted finalization; empty bodies remain physical deletes.</summary>
	static virtual (bool IsDeleted, bool IsFinalized) ReadStorageState(ReadOnlySpan<byte> payload, bool legacyFinalized)
		=> (payload.IsEmpty, legacyFinalized);

	/// <summary>Whether this write carries merge state and must join the retained record under the mutation lock.</summary>
	static virtual bool MergeOnWrite(TObjectType record) => false;

	/// <summary>Whether a serialized record of this length could be a logical tombstone.</summary>
	static virtual bool MayContainTombstone(long serializedLength) => false;

	/// <summary>Bridge legacy physical flags without changing its serialization.</summary>
	static virtual TObjectType WithStorageState(TObjectType record, bool isFinalized) => record;

	/// <summary>Persist finalization for records that carry native metadata.</summary>
	static virtual TObjectType WithFinalization(TObjectType record, bool isFinalized) => record;

	/// <summary>Advance genuine-use evidence without allocating a mutation.</summary>
	static virtual TObjectType Refresh(TObjectType record, DateTime utcNow, bool nativeWrites) => record;

	static abstract bool HasSortKey();
	static abstract byte[] GetSortKey(TObjectType self);

	/// <summary>Serialized prefix retained in memory when payload paging is selected; zero opts out.</summary>
	static virtual int PayloadHeaderLength => 0;

	/// <summary>Validates the resident prefix against the complete serialized length without reading the payload.</summary>
	static virtual void ValidatePayloadHeader(ReadOnlySpan<byte> header, int serializedLength) { }
}

/// <summary>
/// Raised instead of reporting a lookup as not-found from a degraded partition, for callers that opted in. Such a
/// partition skipped an unreadable segment, so it can not tell a record that was never written from one it failed to
/// read. A hit is still answered normally - only the "does not exist" answer is withheld.
/// </summary>
public class PartitionStateIncompleteException : Exception
{
	public PartitionStateIncompleteException(TableType tableType, KeyspaceId keyspace, string prefix) : base($"Partition {prefix} in keyspace {keyspace} of type {tableType} has incomplete log replay state, so it can not answer whether a record exists")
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

	/// <summary>
	/// Invoked with the segment id once a rebuild has drained an announcement it deferred. From outside, a deferred
	/// replay is indistinguishable from one that ran inline, so without this the defer-then-drain handover - the part
	/// that must not lose an announcement - cannot be tested at all.
	/// </summary>
	internal static Action<DataStoreSegmentId>? DeferredSegmentReplayed;
}

internal partial class DataStoreTablePartition<TObjectType> : IDisposable where TObjectType : struct, IDataStoreTableObject<TObjectType>
{
	private readonly ILogger<DataStoreTablePartition<TObjectType>> _logger;
	private readonly Tracer _tracer;
	private readonly KeyspaceId _keyspaceId;
	private readonly TableType _type;
	private readonly string _prefix;
	private readonly Func<KeyspaceId, string, TObjectType, CancellationToken, Task>? _onObjectWritten;
	private readonly PartitionStoreSelection _storeSelection;
	private volatile IPartitionRecordStore _store;
	private readonly IDataStoreTableLog _tableLog;
	private DataStoreSegmentId? _lastHydratedSegment;
	private readonly DataStoreReplayCoordinator _replays = new();
	private volatile bool _isHydrated;
	/// <summary>
	/// Set when the load that produced the resident state skipped an unreadable segment, so what we serve is known to be
	/// missing records. We keep serving it - one bad segment must not take a partition offline - but callers that cannot
	/// afford a false "does not exist" can ask to be told, see <see cref="PartitionStateIncompleteException"/>.
	/// </summary>
	private volatile bool _isDegraded;
	// Guarded by _swapLock. A rebuild may clear only failures observed before its replay began.
	private long _degradedGeneration;
	// Admission retries can establish completeness without rereading previously unreadable segments.
	private volatile bool _isAdmissionIncomplete;
	private volatile Lazy<Task> _hydration = null!;
	private DateTime _lastOperationTimeUtc = DateTime.UtcNow;
	private int _inFlightOperations;
	private readonly DataStoreMutationLock _mutations = new();
	private readonly bool _backgroundRefreshEnabled;
	private readonly DataStoreRefreshService? _refreshService;
	// Changes are guarded by _swapLock; the concurrent lookup coalesces reads without taking that lock.
	private readonly ConcurrentDictionary<DataStorePartitionKey, RefreshWork> _pendingRefreshes = new();
	// A failed callback can follow a successful append/replay. Keep only the key/generation when attempts
	// are exhausted, so a future read retries even with a fresh timestamp, without pinning resident payloads.
	private readonly ConcurrentDictionary<DataStorePartitionKey, int> _refreshFailures = new();
	private int _refreshGeneration;
	/// <summary>
	/// Keys mutated by live traffic while a background rebuild is running, so <see cref="RebuildPartitionAsync"/> can
	/// copy their authoritative live values into the shadow store before publishing it. Non-null only for the
	/// duration of a rebuild, which doubles as the "a rebuild is in flight" flag.
	/// </summary>
	private volatile ConcurrentDictionary<DataStorePartitionKey, bool>? _dirtyKeys;
	private readonly Lock _swapLock = new Lock();
	private int _rebuildGeneration;
	private readonly IServiceProvider _provider;
	private readonly IOptionsMonitor<DataStoreSettings> _settings;
	private readonly bool _serializeMutations;
	private readonly BlockMaintenanceService? _blockMaintenance;
	/// <summary>
	/// Guards the two pending rebuild fields together. Kept off <see cref="_swapLock"/>, which live writes contend on.
	/// </summary>
	private readonly Lock _pendingRebuildLock = new Lock();
	/// <summary>
	/// Segments garbage collected out from under this partition since the last rebuild published. Non-zero means the
	/// resident state still holds records whose backing segments are gone, so a rebuild owes it a pass.
	/// </summary>
	private int _pendingRebuildSegments;
	/// <summary>
	/// Shared exclusion for retention rebuilds and scheduled resident reclamation. Separate from <see cref="_pendingRebuildLock"/>
	/// because it is held across the whole rebuild, which awaits.
	/// </summary>
	private int _rebuildInFlight;
	/// <summary>
	/// When the oldest still-pending collection happened. Only meaningful while
	/// <see cref="_pendingRebuildSegments"/> is non-zero; this is what makes "the scheduled pass has stopped firing"
	/// visible, which is the failure the removed count backstop would otherwise have caught.
	/// </summary>
	private DateTime _oldestPendingRebuildUtc;
	/// <summary>
	/// Oldest segment whose incremental replay was held back because a rebuild was in flight, so the rebuild can run
	/// it once it has published. Holding the OLDEST means the replay covers every announcement that was deferred.
	/// </summary>
	private DataStoreSegmentId? _deferredSegment;
	private DataStoreSegmentId? _admissionRetrySegment;
	private long _admissionRetryVersion;
#pragma warning disable CA1000 // static field is okay here, its usage does not matter on the generic type
	private static UpDownCounter<long>? s_partitionSizeCounter;
	private static Histogram<double>? s_partitionLoadDuration;
	private static Histogram<long>? s_partitionLoadEntries;
	private static Counter<long>? s_partitionSegmentsSkipped;
	private static Counter<long>? s_partitionHydrationWaits;
	private static Counter<long>? s_partitionHydrationSlowWaits;
	private static Histogram<double>? s_partitionHydrationWaitDuration;
#pragma warning restore CA1000
	private readonly KeyValuePair<string, object?>[] _metricTags;
	private long _trackedBytes;

	public DataStoreTablePartition(IServiceProvider provider, KeyspaceId keyspaceId, TableType type, string prefix, bool compactPartitions, Func<KeyspaceId, string, TObjectType, CancellationToken, Task>? onObjectWritten = null)
		: this(provider, keyspaceId, type, prefix, PartitionStoreSelection.Resolve(provider.GetRequiredService<IOptionsMonitor<DataStoreSettings>>().CurrentValue, TObjectType.HasSortKey(), compactPartitions), onObjectWritten)
	{
	}

	internal DataStoreTablePartition(IServiceProvider provider, KeyspaceId keyspaceId, TableType type, string prefix, PartitionStoreSelection selection, Func<KeyspaceId, string, TObjectType, CancellationToken, Task>? onObjectWritten = null)
	{
		_logger = provider.GetRequiredService<ILogger<DataStoreTablePartition<TObjectType>>>();
		_tracer = provider.GetRequiredService<Tracer>();
		_keyspaceId = keyspaceId;
		_type = type;
		_prefix = prefix;
		_onObjectWritten = onObjectWritten;
		_tableLog = provider.GetRequiredService<IDataStoreTableLogService>().GetLogFor(keyspaceId, type, prefix);

		_storeSelection = selection;
		_blockMaintenance = selection.Engine == PartitionStoreEngine.Block ? provider.GetService<BlockMaintenanceService>() : null;
		_provider = provider;
		_settings = provider.GetRequiredService<IOptionsMonitor<DataStoreSettings>>();
		_backgroundRefreshEnabled = _settings.CurrentValue.BackgroundReadRefreshEnabled;
		_serializeMutations = _backgroundRefreshEnabled || selection.Engine == PartitionStoreEngine.Block || TObjectType.MergeCapabilities != DataStoreMergeCapabilities.None;
		_refreshService = _backgroundRefreshEnabled ? provider.GetRequiredService<DataStoreRefreshService>() : null;
		_store = CreateRecordStore();

		LazyInitializer.EnsureInitialized(ref s_partitionSizeCounter, () =>
			DataStoreTelemetry.Meter.CreateUpDownCounter<long>(
				"datastore.partition.size",
				// "By" is the UCUM code for bytes, which is what OpenTelemetry expects here - "Byte" is not a
				// unit any consumer recognises
				unit: "By",
				description: "Logical serialized-value bytes in hydrated DataStore partitions, including paged-out payloads; excludes metadata."));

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
		// Counts cold encounters, including multiple operations from one request and near-instant empty loads.
		LazyInitializer.EnsureInitialized(ref s_partitionHydrationWaits, () =>
			DataStoreTelemetry.Meter.CreateCounter<long>(
				"datastore.partition.hydration.waits",
				description: "Request-path operations that encountered an unhydrated DataStore partition."));
		LazyInitializer.EnsureInitialized(ref s_partitionHydrationSlowWaits, () =>
			DataStoreTelemetry.Meter.CreateCounter<long>(
				"datastore.partition.hydration.slow_waits",
				description: "Request-path hydration waits longer than 100 ms, by initiator/joiner and outcome; counted when the caller's wait ends."));
		LazyInitializer.EnsureInitialized(ref s_partitionHydrationWaitDuration, () =>
			DataStoreTelemetry.Meter.CreateHistogram<double>(
				"datastore.partition.hydration.wait.duration",
				unit: "ms",
				description: "Time a request-path operation waited for hydration, by initiator/joiner and outcome; cancellation ends only that caller's wait."));

		_metricTags = new KeyValuePair<string, object?>[]
		{
			new("datastore.table_type", _type.ToString()),
			new("datastore.keyspace", _keyspaceId.ToString()),
		};

		_hydration = CreateHydrationLazy();
	}

	/// <summary>
	/// Builds a record store using the engine and layout captured when the table was constructed.
	/// </summary>
	private IPartitionRecordStore CreateRecordStore()
	{
		return _storeSelection.Engine switch
		{
			PartitionStoreEngine.Block => ActivatorUtilities.CreateInstance<BlockPartitionStore>(_provider, _storeSelection.BlockOptions with { PayloadHeaderLength = TObjectType.PayloadHeaderLength, ValidatePayloadHeader = TObjectType.ValidatePayloadHeader, PagePayloads = _type == TableType.Ref && _provider.GetService<BlockPayloadStorage>()?.Enabled == true, Table = _type.ToString(), Keyspace = _keyspaceId.ToString(), Prefix = _prefix }),
			PartitionStoreEngine.Compact => ActivatorUtilities.CreateInstance<CompactPartitionStore>(_provider),
			_ => new DictionaryRecordStore(),
		};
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

	/// <summary>True when log replay skipped unreadable data or still owes an admission retry.</summary>
	public bool IsDegraded => _isDegraded || _isAdmissionIncomplete;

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
	private void UpsertRecord(DataStorePartitionKey key, DataStorePartitionValue value, bool deferMerge = false, BlockPartitionStore.WriteReservation? admission = null)
	{
		if (_storeSelection.Engine != PartitionStoreEngine.Block && _dirtyKeys == null)
		{
			ApplyTrackedBytesDelta(_store.Upsert(key, value, deferMerge));
			_dirtyKeys?.TryAdd(key, true);
			return;
		}

		IPartitionRecordStore store;
		lock (_swapLock)
		{
			// Re-read both fields: if the swap happened while we waited, this lands in the freshly published store
			// and no longer needs to be tracked.
			store = _store;
			ApplyTrackedBytesDelta(admission != null ? admission.Value.Publish(value) : store.Upsert(key, value, deferMerge: true));
			_dirtyKeys?.TryAdd(key, true);
		}

		// The fold rebuilds the entire partition - seconds on a multi gigabyte one - so it must never happen while we
		// hold _swapLock, which every other write to this partition needs. Deferring it to here is what stops a
		// background segment replay from blocking live writes for the duration of a rebuild.
		FoldOutsideSwapLock(store, deferMerge);
	}

	/// <summary>Removal counterpart to <see cref="UpsertRecord"/>.</summary>
	private void RemoveRecord(DataStorePartitionKey key, bool deferMerge = false, BlockPartitionStore.WriteReservation? admission = null)
	{
		if (_storeSelection.Engine != PartitionStoreEngine.Block && _dirtyKeys == null)
		{
			ApplyTrackedBytesDelta(_store.Remove(key, deferMerge));
			// Track writes that overlap the beginning of replay.
			_dirtyKeys?.TryAdd(key, true);
			return;
		}

		IPartitionRecordStore store;
		lock (_swapLock)
		{
			store = _store;
			ApplyTrackedBytesDelta(admission != null ? admission.Value.Publish(null) : store.Remove(key, deferMerge: true));
			_dirtyKeys?.TryAdd(key, true);
		}

		FoldOutsideSwapLock(store, deferMerge);
	}

	/// <summary>
	/// Runs a fold that the write deferred, on the store the write actually landed in.
	///
	/// The byte accounting needs care. The correction a fold returns is relative to that store's own running total,
	/// and a rebuild's swap re-points <see cref="_trackedBytes"/> at the shadow's authoritative total. So if the swap
	/// happened while we folded, the correction belongs to a store nothing reads any more and applying it would
	/// corrupt the counter - drop it instead. The re-check takes <see cref="_swapLock"/> for a comparison only, which
	/// is the microsecond hold this whole method exists to keep the fold out of.
	/// </summary>
	private void FoldOutsideSwapLock(IPartitionRecordStore store, bool deferMerge)
	{
		if (deferMerge)
		{
			// the caller is batching and will fold once when it is done
			return;
		}

		if (!ReferenceEquals(_store, store))
		{
			// A rebuild published over this store while we were getting here, so nothing reads it any more. Folding
			// it would allocate and copy the whole partition to produce a snapshot that is immediately garbage - on
			// the partitions this matters for that is several GB of pointless churn.
			return;
		}

		long correction = store.MergeIfDue();
		if (correction == 0)
		{
			return;
		}

		lock (_swapLock)
		{
			if (ReferenceEquals(_store, store))
			{
				ApplyTrackedBytesDelta(correction);
			}
		}
	}

	/// <summary>
	/// Records a user-facing operation: refreshes the idle timer and tracks the operation as in-flight until disposed.
	/// </summary>
	/// <returns></returns>
	private OperationScope BeginOperation(bool touchIdle = true)
	{
		SpinWait wait = new();
		while (true)
		{
			int active = Volatile.Read(ref _inFlightOperations);
			// -1 only covers the short dehydration publication; clearing the detached store happens later.
			if (active >= 0 && Interlocked.CompareExchange(ref _inFlightOperations, active + 1, active) == active)
			{
				if (touchIdle)
				{
					_lastOperationTimeUtc = DateTime.UtcNow;
				}
				return new OperationScope(this);
			}
			wait.SpinOnce();
		}
	}

	private readonly struct OperationScope(DataStoreTablePartition<TObjectType> partition) : IDisposable
	{
		public void Dispose() => Interlocked.Decrement(ref partition._inFlightOperations);
	}

	private bool HasFailedRefresh(DataStorePartitionKey key) =>
		_refreshFailures.TryGetValue(key, out int generation) && generation == Volatile.Read(ref _refreshGeneration);

	private bool NeedsReadRefresh(DataStorePartitionKey key, DataStorePartitionValue value) =>
		value.IsFinalized && !value.IsDeleted() && (ShouldRefresh(value.LastLogWriteTimeUtc) || HasFailedRefresh(key));

	private bool TryReadRecord(DataStorePartitionKey key, out DataStorePartitionValue value) => TryReadRecord(key, out value, out _);

	private bool TryReadRecord(DataStorePartitionKey key, out DataStorePartitionValue value, out IPartitionRecordStore store)
	{
		do
		{
			store = _store;
			if (store.TryGetValue(key, out value))
			{
				return true;
			}
			// A detached Block store can be cleared before this reader captures a block. Retry that miss
			// against the replacement; successfully captured values already own their payload lifetime.
		} while (!ReferenceEquals(store, _store));
		return false;
	}

	private bool TryFindAndQueueRefresh(DataStorePartitionKey key, Task<byte[]?>? recentValueTask, out DataStorePartitionValue value)
	{
		if (!TryReadRecord(key, out value, out IPartitionRecordStore store))
		{
			return false;
		}

		if (!NeedsReadRefresh(key, value))
		{
			return true;
		}
		if (_pendingRefreshes.TryGetValue(key, out RefreshWork? existing) && existing.Generation == Volatile.Read(ref _refreshGeneration) && ReferenceEquals(store, _store))
		{
			// An existing job already protects this store's value. Keep coalesced reads off the publication lock.
			return true;
		}
		RefreshWork? work = null;
		bool found;
		lock (_swapLock)
		{
			// The first lookup was only a probe. Select the response value and reserve its refresh together:
			// a rebuild must see the reservation before it can remove a record whose segment was collected.
			found = TryReadRecord(key, out value);
			if (found && NeedsReadRefresh(key, value) &&
				(!_pendingRefreshes.TryGetValue(key, out existing) || existing.Generation != _refreshGeneration))
			{
				work = new(this, key, _refreshGeneration, recentValueTask);
				_pendingRefreshes[key] = work;
				Interlocked.Increment(ref _inFlightOperations);
			}
		}
		if (work != null && !_refreshService!.TryEnqueue(work))
		{
			// Admission logs/counts the rejection. Release outside _swapLock; the read can still return
			// its value, and no lock reentrancy is needed to undo this reservation.
			work.Dispose();
		}
		return found;
	}

	private sealed class RefreshWork(DataStoreTablePartition<TObjectType> partition, DataStorePartitionKey key, int generation, Task<byte[]?>? recentValueTask) : IDataStoreRefreshWork
	{
		private int _disposed;
		private Task<byte[]?>? _recentValueTask = recentValueTask;
		public int Generation { get; } = generation;
		public TableType Type => partition._type;
		public byte[]? AttemptedPayload { get; set; }
		public byte[]? SourcePayload { get; set; }
		public async Task ExecuteAsync(CancellationToken cancellationToken)
		{
			// The request's Redis read has no request cancellation token. Share its result so a newer
			// consistent value suppresses this reserved refresh, without keeping the request waiting on us.
			// Consume it once: a failed Redis read must not poison every retry with the same faulted task.
			Task<byte[]?>? recentTask = _recentValueTask;
			_recentValueTask = null;
			byte[]? recentValue = recentTask != null ? await recentTask.WaitAsync(cancellationToken) : null;
			await partition.RefreshAsync(key, cancellationToken, this, knownRecentValue: recentValue);
			partition._refreshFailures.TryRemove(new KeyValuePair<DataStorePartitionKey, int>(key, Generation));
		}
		public void Abandon()
		{
			lock (partition._swapLock)
			{
				if (Generation == partition._refreshGeneration)
				{
					partition._refreshFailures[key] = Generation;
				}
			}
		}
		public override string ToString() => $"{partition._type}/{partition._keyspaceId}/{partition._prefix}/{Convert.ToHexString(key.ToByteArray())}";

		public void Dispose()
		{
			if (Interlocked.Exchange(ref _disposed, 1) != 0)
			{
				return;
			}
			lock (partition._swapLock)
			{
				if (partition._pendingRefreshes.TryGetValue(key, out RefreshWork? current) && ReferenceEquals(this, current))
				{
					partition._pendingRefreshes.TryRemove(key, out _);
				}
				Interlocked.Decrement(ref partition._inFlightOperations);
			}
		}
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

		bool measureRequestWait = onRequestPath && _refreshService?.IsExecuting != true;
		long startTimestamp = Stopwatch.GetTimestamp();
		using DataStoreOperation? waitScope = measureRequestWait
			? _tracer.BeginDataStoreOperation("datastore.hydration_wait")
				.SetAttribute("type", _type.ToString())
				.SetAttribute("keyspace", _keyspaceId.ToString())
				.SetAttribute("prefix", _prefix)
			: null;
		TagList waitTags = default;
		if (measureRequestWait)
		{
			waitTags = new TagList(_metricTags);
			s_partitionHydrationWaits!.Add(1, waitTags);
		}

		Lazy<Task> hydration = _hydration;
		bool startedHydration = false;
		Task? hydrationTask = null;
		string outcome = "success";

		try
		{
			// Lazy serializes the factory, but a separate IsValueCreated check can report several initiators.
			// Guard the check and task creation together. Include any synchronous factory/lock time in the wait.
			lock (hydration)
			{
				startedHydration = !hydration.IsValueCreated;
				hydrationTask = hydration.Value;
			}
			await hydrationTask.WaitAsync(token);
		}
		catch (Exception ex)
		{
			outcome = ex is OperationCanceledException ? "canceled" : "error";
			// If the shared hydration itself faulted, drop the cached gate so the next access retries rather than
			// replaying the same failure forever. A caller-only cancellation (task still pending/succeeded) leaves
			// the gate in place for the other callers.
			if (hydrationTask?.IsFaulted == true && ReferenceEquals(_hydration, hydration))
			{
				_hydration = CreateHydrationLazy();
			}
			throw;
		}
		finally
		{
			if (measureRequestWait)
			{
				string role = startedHydration ? "initiator" : "joiner";
				TagList tags = waitTags;
				tags.Add("datastore.hydration.role", role);
				tags.Add("datastore.hydration.outcome", outcome);
				double elapsedMs = Stopwatch.GetElapsedTime(startTimestamp).TotalMilliseconds;
				s_partitionHydrationWaitDuration!.Record(elapsedMs, tags);
				if (elapsedMs > 100.0)
				{
					s_partitionHydrationSlowWaits!.Add(1, tags);
				}
				waitScope?.SetAttribute("datastore.hydration.role", role).SetAttribute("datastore.hydration.outcome", outcome);
			}
		}

		return startedHydration;
	}

	/// <summary>
	/// Rebuilds the resident state from the durable log without ever leaving the hydrated state.
	/// </summary>
	/// <returns>
	/// true only if the rebuilt shadow was actually published. It is not the same question as "did this throw": the
	/// replay abandons its shadow without faulting when it is cancelled, when the partition was dropped or dehydrated
	/// under it, and when the log turns out to be unreadable. The caller retires its pending segment count on this, so
	/// treating any of those as success would let a partition that can never rebuild silently stop trying.
	/// </returns>
	private async Task<bool> RebuildPartitionAsync(CancellationToken token)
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
		long degradedGeneration;
		DataStorePartitionKey? replayKey = null;
		DataStorePartitionKey? reconcileKey = null;

		IPartitionRecordStore shadow = CreateRecordStore();
		IPartitionRecordStore? detached = null;
		// The bulk load reports the total it wrote and each later reconciliation returns its own delta, so we never have
		// to enumerate the finished shadow to size it - that would materialize every value in the partition.
		long shadowBytes = 0;
		DataStoreSegmentId? lastSegment = null;

		HashSet<DataStorePartitionKey> replayedDeletes = new();
		bool storeWasUpdated = false;
		ConcurrentDictionary<DataStorePartitionKey, bool> dirtyKeys = new();
		// Publish the tracking set BEFORE flushing, so a write cannot land in the gap between the two: anything from
		// here on is recorded, and anything earlier is closed into a segment by the flush below.
		lock (_swapLock)
		{
			degradedGeneration = _degradedGeneration;
			_dirtyKeys = dirtyKeys;
		}
		try
		{
			// Close the open segment so its entries are persisted and visible to the enumeration below, which
			// deliberately skips the segment still being written. Without this, a write that had only reached the open
			// segment would be dropped by the swap - the same hazard TryDehydrateIfIdleAsync flushes to avoid. We are
			// on background maintenance and hold no lock here, so the upload costs no request latency.
			await DataStoreFlush.FlushAsync(_tableLog, "maintenance");

			// The shadow is private to this rebuild until the swap below, so it can be filled in one pass rather than
			// absorbing the replay one entry at a time.
			async IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> ReadLogAsync()
			{
				await foreach ((DataStoreSegmentId segmentId, DataStorePartitionKey key, byte[] b) in _tableLog.GetEntriesAsync(startSegment: null, onSegmentSkipped: (_, _) => segmentsSkipped++, cancellationToken: token))
				{
					token.ThrowIfCancellationRequested();

					entriesRead++;
					payloadBytes += b.Length;
					if (countedSegment == null || !countedSegment.Value.Equals(segmentId))
					{
						// entries arrive grouped by segment, so a change of id means we moved on to the next one
						segmentsRead++;
						countedSegment = segmentId;
					}

					lastSegment = segmentId;
					replayKey = key;
					// Keep deletion evidence for pending-read preservation: absence alone can also mean a
					// newer tombstone, which must never be resurrected by our stale resident value.
					if (b.Length == 0)
					{
						replayedDeletes.Add(key);
					}
					else
					{
						replayedDeletes.Remove(key);
					}
					yield return (key, DecodeStoredValue(b, true, segmentId.AsTimeOffset().UtcDateTime));
				}
			}

			DiskBackedRebuildSettings staging = _settings.CurrentValue.DiskBackedRebuild;
			if (shadow is IPartitionDiskBuildStore disk && (staging.Enabled || shadow is BlockPartitionStore { UsesPayloadFiles: true }))
			{
				using IDisposable? stagingScope = _logger.BeginScope(new Dictionary<string, object>
				{
					["Type"] = _type,
					["Keyspace"] = _keyspaceId,
					["Prefix"] = _prefix,
				});
				shadowBytes = await disk.BulkLoadFromDiskAsync<TObjectType>(ReadLogAsync(), staging,
					_provider.GetRequiredService<IOptionsMonitor<BufferedPayloadOptions>>().CurrentValue.FilesystemTempPayloadRoot, _logger, token: token);
			}
			else if (shadow is IPartitionPayloadStore payloadStore)
			{
				shadowBytes = await payloadStore.BulkLoadPayloadsAsync<TObjectType>(async append =>
				{
					await foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in ReadLogAsync())
					{
						append(key, value.IsDeleted() ? ReadOnlySpan<byte>.Empty : value.GetFirstRow(), value.LastLogWriteTimeUtc.Ticks, value.IsFinalized);
					}
				}, token);
			}
			else
			{
				shadowBytes = await shadow.BulkLoadAsync<TObjectType>(ReadLogAsync());
			}

			if (token.IsCancellationRequested)
			{
				// abandon the partial shadow, the resident store is untouched and the next pass retries
				return false;
			}

			Func<Task>? beforeSwap = DataStoreRebuildTestHooks.BeforeSwapAsync;
			if (beforeSwap != null)
			{
				await beforeSwap();
			}

			if (token.IsCancellationRequested || Volatile.Read(ref _rebuildGeneration) != generation)
			{
				return false;
			}
			async Task ReconcileBlockMutationAsync(DataStorePartitionKey key, DataStorePartitionValue? value)
			{
				reconcileKey = key;
				if (value is { } incoming && PartitionReplayBuffer.HasNativeMutation<TObjectType>(incoming.GetFirstRow()))
				{
					using BlockPartitionStore.ReadLease? read = ((BlockPartitionStore)shadow).CaptureRead(key);
					if (read != null && TObjectType.MayHaveNativeMutation(read.Header))
					{
						value = PartitionReplayBuffer.ResolveValue<TObjectType>(await read.ReadForMergeAsync(token), incoming);
					}
				}
				while (true)
				{
					token.ThrowIfCancellationRequested();
					try
					{
						using BlockPartitionStore.WriteReservation admission = await ((BlockPartitionStore)shadow).ReserveWriteAsync(key, value?.GetFirstRow(), token);
						shadowBytes += admission.Publish(value);
						return;
					}
					catch (PartitionAdmissionException)
					{
						// This private replacement has no foreground reservations. Pack bounded work and
						// retry this mutation, waiting cooperatively if other stores own the shared budget.
						if (!await ((BlockPartitionStore)shadow).TryPackPendingAsync(token))
						{
							await Task.Delay(10, token);
						}
					}
				}
			}

			async ValueTask<DataStorePartitionValue?> ReadPendingAsync(DataStorePartitionKey key)
			{
				reconcileKey = key;
				return !dirtyKeys.ContainsKey(key) && !replayedDeletes.Contains(key) && !((BlockPartitionStore)shadow).ContainsKey(key)
					? await ReadRecordAsync(key, token) : null;
			}
			HashSet<DataStorePartitionKey> reconciledReads = new();

			// Finish in-flight native read/merge/write operations before selecting dirty state and swapping.
			using (IDisposable? publication = _serializeMutations ? await _mutations.AcquireExclusiveAsync(token) : null)
			{
				if (token.IsCancellationRequested || Volatile.Read(ref _rebuildGeneration) != generation)
				{
					return false;
				}
				bool block = shadow is BlockPartitionStore;
				if (block)
				{
					// Exclusive mutation admission freezes live writes while reads continue. Packing and
					// budget waits must stay outside the publication monitor used by read reservations.
					foreach (DataStorePartitionKey key in dirtyKeys.Keys)
					{
						reconcileKey = key;
						await ReconcileBlockMutationAsync(key, await ReadRecordAsync(key, token));
					}
				}

				while (true)
				{
					if (block)
					{
						foreach (DataStorePartitionKey key in _pendingRefreshes.Keys)
						{
							if (reconciledReads.Add(key) && await ReadPendingAsync(key) is DataStorePartitionValue live)
							{
								await ReconcileBlockMutationAsync(key, live);
							}
						}
					}
					lock (_swapLock)
					{
						if (token.IsCancellationRequested || Volatile.Read(ref _rebuildGeneration) != generation)
						{
							return false;
						}
						if (block && _pendingRefreshes.Keys.Any(key => !reconciledReads.Contains(key)))
						{
							// A read reserved another expired record while we packed. Include it before
							// publishing; the final check is atomic with read reservation admission.
							continue;
						}
						if (!block)
						{
							// Native writes join the shadow; physical legacy writes remain authoritative. Defer folds until after publication.
							foreach (DataStorePartitionKey dirtyKey in dirtyKeys.Keys)
							{
								reconcileKey = dirtyKey;
								if (TryReadRecord(dirtyKey, out DataStorePartitionValue live))
								{
									if (PartitionReplayBuffer.HasNativeMutation<TObjectType>(live.GetFirstRow()))
									{
										live = PartitionReplayBuffer.ResolveValue<TObjectType>(shadow.TryGetValue(dirtyKey, out DataStorePartitionValue resident) ? resident : null, live);
									}
									shadowBytes += shadow.Upsert(dirtyKey, live, deferMerge: true);
								}
								else
								{
									shadowBytes += shadow.Remove(dirtyKey, deferMerge: true);
								}
							}
							// A pending read is not a write. Preserve only records missing because their segments have
							// gone, never overwrite a replayed update or resurrect a replayed/local deletion.
							foreach (DataStorePartitionKey key in _pendingRefreshes.Keys)
							{
								reconcileKey = key;
								if (!dirtyKeys.ContainsKey(key) && !replayedDeletes.Contains(key) && !shadow.TryGetValue(key, out _) && TryReadRecord(key, out DataStorePartitionValue live))
								{
									shadowBytes += shadow.Upsert(key, live, deferMerge: true);
								}
							}
						}

						token.ThrowIfCancellationRequested();

						// Re-point the size counter at the rebuilt total in one step so it cannot drift across the swap.
						long previousTrackedBytes = Interlocked.Exchange(ref _trackedBytes, shadowBytes);
						s_partitionSizeCounter!.Add(shadowBytes - previousTrackedBytes, _metricTags);

						detached = _store;
						_store = shadow;
						// Only a published shadow discharges the pending rebuild.
						storeWasUpdated = true;
						// A complete rebuild clears earlier failures, but cannot cover failures observed after its replay began.
						_isDegraded = segmentsSkipped != 0 || _degradedGeneration != degradedGeneration;
						_isAdmissionIncomplete = _admissionRetrySegment != null;
						// The full enumeration is authoritative for where an incremental hydration should resume. If one ran
						// concurrently and got further, this walks it back and the next incremental re-reads a segment or two,
						// which is harmless because applying an entry twice is idempotent.
						_lastHydratedSegment = lastSegment;
						break;
					}
				}
			}

			if (detached is BlockPartitionStore)
			{
				detached.Clear();
				detached = null;
			}

			// The swap has published the shadow, so this folds the now live store with nothing held. The writes above
			// deferred precisely so the fold lands here rather than inside the swap.
			FoldOutsideSwapLock(shadow, deferMerge: false);

			return true;
		}
		catch (ObjectDisposedException) when (Volatile.Read(ref _rebuildGeneration) != generation)
		{
			return storeWasUpdated;
		}
		catch (InvalidDataException exception)
		{
			if (reconcileKey is { } key)
			{
				_logger.LogError(exception, "Invalid replay data while reconciling key {RecordKey} in rebuilt table log {Type} {Keyspace} {Prefix}",
					key, _type, _keyspaceId, _prefix);
			}
			else
			{
				_logger.LogError(exception, "Invalid replay data for key {RecordKey} in segment {Segment} while rebuilding table log {Type} {Keyspace} {Prefix}",
					replayKey, lastSegment, _type, _keyspaceId, _prefix);
			}
			throw;
		}
		catch (InvalidStreamException e)
		{
			// The replay isolates bad segments, so reaching here means the failure was not contained to one of them and the
			// rebuilt state cannot be trusted - keep serving what we already have, unchanged.
			_logger.LogError(e, "Invalid stream when rebuilding table log {Type} {Keyspace} {Prefix}, keeping the current in memory state", _type, _keyspaceId, _prefix);

			// storeWasUpdated is what decides this rather than the exception, because the throw can also come from the
			// fold that runs after the swap has already published - in that case the rebuild did land and the caller
			// should retire its pending count for it.
			return storeWasUpdated;
		}
		finally
		{
			if (!storeWasUpdated)
			{
				shadow.Clear();
			}
			if (detached is BlockPartitionStore)
			{
				detached.Clear();
			}
			// Clearing the flag under the lock is what makes the handover in TryDeferDuringRebuild atomic: an
			// announcement either gets in before this and is drained by ReplayDeferredSegmentAsync, or sees no
			// rebuild in flight and replays for itself. Without the lock an announcement could land in the gap
			// between the two and never be replayed at all.
			lock (_swapLock)
			{
				_dirtyKeys = null;
			}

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
		await DataStoreFlush.FlushAsync(_tableLog, "maintenance");

		IPartitionRecordStore replacement = CreateRecordStore();
		IPartitionRecordStore previous;
		long previousTrackedBytes;
		lock (_swapLock)
		{
			// Acquire exclusive publication only if no reader or refresh owns the current store. The
			// read path uses CAS rather than a monitor; it never waits for our lock acquisition or Clear.
			if (!_isHydrated || _dirtyKeys != null || DateTime.UtcNow - _lastOperationTimeUtc < idleThreshold ||
				Interlocked.CompareExchange(ref _inFlightOperations, -1, 0) != 0)
			{
				return false;
			}
			try
			{
				Interlocked.Increment(ref _rebuildGeneration);
				previous = _store;
				_store = replacement;
				previousTrackedBytes = Interlocked.Exchange(ref _trackedBytes, 0);
				_lastHydratedSegment = null;
				_isDegraded = false;
				_isAdmissionIncomplete = false;
				_admissionRetrySegment = null;
				_admissionRetryVersion++;
				_blockMaintenance?.Forget(this);
				ClearPendingRebuild();
				_hydration = CreateHydrationLazy();
				_isHydrated = false;
			}
			finally
			{
				Volatile.Write(ref _inFlightOperations, 0);
			}
		}

		if (previousTrackedBytes != 0)
		{
			s_partitionSizeCounter!.Add(-previousTrackedBytes, _metricTags);
		}
		previous.Clear();
		return true;
	}

	/// <param name="incremental">Resume from where this partition last read instead of replaying the whole log.</param>
	/// <param name="announcedSegment">
	/// The segment an incremental hydration was triggered for, if any. The replay starts no later than this segment, so
	/// it can only pull the start point back - an announced segment newer than where we last read changes nothing,
	/// because that replay already reaches it.
	/// </param>
	/// <param name="packOnAdmission">Allow background retries to pack pending work before retrying the same entry.</param>
	/// <param name="diagnostics">Optional incremental replay stage totals.</param>
	/// <param name="cancellationToken"></param>
	private async Task HydratePartitionAsync(bool incremental = false, DataStoreSegmentId? announcedSegment = null, bool packOnAdmission = false, DataStoreReplayDiagnostics? diagnostics = null, CancellationToken cancellationToken = default(CancellationToken))
	{
		long startTimestamp = Stopwatch.GetTimestamp();
		long mergesBefore = _store.MergeCount;
		long entriesRead = 0;
		long payloadBytes = 0;
		int segmentsRead = 0;
		int segmentsSkipped = 0;
		DataStoreSegmentId? countedSegment = null;
		DataStorePayloadSink? payloadSink = null;
		DataStoreSegmentId? lastSegmentRead = null;
		DataStorePartitionKey? lastKeyRead = null;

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

			if (diagnostics != null)
			{
				diagnostics.StartSegment = startSegment;
			}
			async IAsyncEnumerable<(DataStorePartitionKey Key, DataStorePartitionValue Value)> ReadLogAsync()
			{
				await using IAsyncEnumerator<(DataStoreSegmentId, DataStorePartitionKey, byte[])> entries = _tableLog.GetEntriesAsync(startSegment: startSegment, onSegmentSkipped: (_, _) => segmentsSkipped++, cancellationToken: cancellationToken).GetAsyncEnumerator(cancellationToken);
				while (true)
				{
					bool moved;
					using (diagnostics?.Measure(DataStoreReplayStage.Enumeration) ?? default)
					{
						moved = await entries.MoveNextAsync();
					}
					if (!moved)
					{
						break;
					}
					cancellationToken.ThrowIfCancellationRequested();
					(DataStoreSegmentId segmentId, DataStorePartitionKey key, byte[] b) = entries.Current;
					if (diagnostics != null)
					{
						diagnostics.Entries++;
						diagnostics.LastSegment = segmentId;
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
					lastKeyRead = key;
					// an empty payload is a tombstone - this entry was deleted
					DataStorePartitionValue decoded;
					using (diagnostics?.Measure(DataStoreReplayStage.Enumeration) ?? default)
					{
						decoded = DecodeStoredValue(b, true, segmentId.AsTimeOffset().UtcDateTime);
					}
					yield return (key, decoded);
				}
			}

			if (incremental)
			{
				// An incremental hydration runs against a live, already hydrated partition, so every entry has to go
				// through the normal write path - it is what keeps the size accounting straight and lets a rebuild see
				// these as writes it must not overwrite.
				//
				// The fold is deferred across the whole replay and paid once, in the finally below. A fold rebuilds
				// the entire partition, and a replay of a few tens of thousands of entries used to cross the cadence
				// once or twice on the way through - which was essentially the whole cost of an incremental hydration
				// on a large partition, dwarfing the log read it is named after.
				// Keep deletion out between entries; the keyed leases alone deliberately end after every mutation.
				using IDisposable? replayFence = await AcquireReplayFenceAsync(diagnostics, cancellationToken);
				await foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in ReadLogAsync())
				{
					while (true)
					{
						try
						{
							await ApplyReplayMutationAsync(key, value, diagnostics, cancellationToken);
							if (diagnostics != null)
							{
								diagnostics.Applied++;
							}
							break;
						}
						catch (PartitionAdmissionException) when (packOnAdmission && _store is BlockPartitionStore blockStore)
						{
							// Keep this entry and enumeration position while making room. Restarting the segment
							// can repeatedly consume the allowance on older versions of these same keys.
							using DataStoreReplayDiagnostics.Timing packing = diagnostics?.Measure(DataStoreReplayStage.Packing) ?? default;
							if (!await blockStore.TryPackPendingAsync(_blockMaintenance?.ReaderHandoffWaitLimit ?? TimeSpan.FromMilliseconds(100), cancellationToken))
							{
								throw;
							}
						}
					}

					_lastHydratedSegment = lastSegmentRead;

					// Deferring is unconditional, so this is what keeps the pending set bounded on a replay big enough
					// to matter. It folds with no lock held, which is the whole point - the alternative, letting the
					// store fold inline once a limit is hit, would put the multi second rebuild back under _swapLock
					// and undo the deferral.
					if (_store.IsFoldDue())
					{
						using DataStoreReplayDiagnostics.Timing folding = diagnostics?.Measure(DataStoreReplayStage.Fold) ?? default;
						FoldOutsideSwapLock(_store, deferMerge: false);
					}
				}
			}
			else
			{
				// A cold hydration replaces the whole resident state, so anything still in the store is stale - a write
				// that raced dehydration, which is durable in the log and about to be replayed anyway. Clearing rather
				// than assuming empty also keeps a bulk load, which rejects a non-empty store, from being able to wedge
				// a partition that can then never hydrate again.
				_store.Clear();
				long residentBytes;
				if (_store is BlockPartitionStore { UsesPayloadFiles: true } paged)
				{
					residentBytes = await paged.BulkLoadFromDiskAsync<TObjectType>(ReadLogAsync(), _settings.CurrentValue.DiskBackedRebuild,
						_provider.GetRequiredService<IOptionsMonitor<BufferedPayloadOptions>>().CurrentValue.FilesystemTempPayloadRoot, _logger, token: cancellationToken);
				}
				else if (_store is IPartitionPayloadStore payloadStore && _tableLog is IDataStoreHydrationSource source)
				{
					residentBytes = await payloadStore.BulkLoadPayloadsAsync<TObjectType>(async append =>
					{
						payloadSink = new DataStorePayloadSink((DataStoreSegmentId segmentId, DataStorePartitionKey key, ReadOnlySpan<byte> payload) =>
						{
							cancellationToken.ThrowIfCancellationRequested();
							entriesRead++;
							payloadBytes += payload.Length;
							if (countedSegment == null || !countedSegment.Value.Equals(segmentId))
							{
								segmentsRead++;
								countedSegment = segmentId;
							}
							lastSegmentRead = segmentId;
							lastKeyRead = key;
							append(key, payload, segmentId.AsTimeOffset().UtcDateTime.Ticks, TObjectType.ReadStorageState(payload, true).IsFinalized);
						});
						await source.ReplayPayloadsAsync(payloadSink, startSegment, (_, _) => segmentsSkipped++, cancellationToken);
					}, cancellationToken);
				}
				else if (_store is IPartitionPayloadStore ownedPayloadStore)
				{
					residentBytes = await ownedPayloadStore.BulkLoadPayloadsAsync<TObjectType>(async append =>
					{
						await foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in ReadLogAsync())
						{
							append(key, value.IsDeleted() ? ReadOnlySpan<byte>.Empty : value.GetFirstRow(), value.LastLogWriteTimeUtc.Ticks, value.IsFinalized);
						}
					}, cancellationToken);
				}
				else
				{
					residentBytes = await _store.BulkLoadAsync<TObjectType>(ReadLogAsync());
				}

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
				_isAdmissionIncomplete = false;
			}
			else if (segmentsSkipped != 0)
			{
				MarkDegraded();
			}

			_isHydrated = true;
		}
		catch (Exception exception) when (exception is PartitionCapacityException or PartitionAdmissionException)
		{
			if (incremental)
			{
				// Resume inclusively at the failed entry's segment, including an older announcement.
				// Accepted earlier entries stay resident; never report this as a corrupt segment to skip.
				_lastHydratedSegment = lastSegmentRead;
				if (exception is PartitionAdmissionException)
				{
					_isAdmissionIncomplete = true;
				}
				else
				{
					MarkDegraded();
				}
			}
			throw;
		}
		catch (InvalidDataException exception)
		{
			MarkDegraded();
			if (incremental)
			{
				_lastHydratedSegment = lastSegmentRead;
			}
			if (diagnostics != null)
			{
				diagnostics.Outcome = "incomplete";
			}
			_logger.LogError(exception, "Invalid replay data for key {RecordKey} in segment {Segment} of table log {Type} {Keyspace} {Prefix}; hydration could not complete",
				lastKeyRead, lastSegmentRead, _type, _keyspaceId, _prefix);
			throw;
		}
		catch (InvalidStreamException e) when (!ReferenceEquals(e, payloadSink?.Failure))
		{
			// The replay isolates bad segments, so reaching here means the load stopped part way through and what is
			// resident is only what it managed to apply - flag that rather than serving it as if it were complete.
			MarkDegraded();
			if (diagnostics != null)
			{
				diagnostics.Outcome = "incomplete";
			}
			_logger.LogError(e, "Invalid stream when parsing table log {Type} {Keyspace} {Prefix}, the partition is missing records until it is rebuilt", _type, _keyspaceId, _prefix);
		}
		finally
		{
			if (incremental)
			{
				// Preserve unreadable-segment evidence even when admission interrupted this enumeration.
				if (segmentsSkipped != 0)
				{
					MarkDegraded();
					if (diagnostics != null)
					{
						diagnostics.Outcome = "incomplete";
					}
				}
				// Pay the one fold the deferred replay owes, before reporting, so the load line still attributes the
				// snapshot rebuild to the replay that caused it. Doing it here also covers a replay that faulted part
				// way through, whose writes are already resident and would otherwise sit unfolded until some
				// unrelated write happened to cross the cadence.
				using (diagnostics?.Measure(DataStoreReplayStage.Fold) ?? default)
				{
					FoldOutsideSwapLock(_store, deferMerge: false);
				}
			}

			ReportLoad(incremental ? "incremental hydration" : "hydration", startTimestamp, entriesRead, payloadBytes, segmentsRead, segmentsSkipped, _store.Count, _store.MergeCount - mergesBefore);
		}
	}

	private void MarkDegraded()
	{
		lock (_swapLock)
		{
			_degradedGeneration++;
			_isDegraded = true;
		}
	}

	private async Task ApplyReplayMutationAsync(DataStorePartitionKey key, DataStorePartitionValue value, DataStoreReplayDiagnostics? diagnostics, CancellationToken token)
	{
		using IDisposable? mutation = await AcquireReplayMutationAsync(key, diagnostics, token);
		DataStorePartitionValue? resolved = await ResolveReplayValueAsync(key, value, diagnostics, token);
		if (!resolved.HasValue)
		{
			return;
		}
		value = resolved.Value;
		using BlockPartitionStore.WriteReservation? admission = await ReserveReplayWriteAsync(key, value, diagnostics, token);
		using DataStoreReplayDiagnostics.Timing publication = diagnostics?.Measure(DataStoreReplayStage.Publication) ?? default;
		if (value.IsDeleted())
		{
			RemoveRecord(key, deferMerge: true, admission: admission);
		}
		else
		{
			UpsertRecord(key, value, deferMerge: true, admission: admission);
		}
	}

	private async ValueTask<DataStorePartitionValue?> ResolveReplayValueAsync(DataStorePartitionKey key, DataStorePartitionValue value,
		DataStoreReplayDiagnostics? diagnostics, CancellationToken token)
	{
		if (!PartitionReplayBuffer.HasNativeMutation<TObjectType>(value.IsDeleted() ? ReadOnlySpan<byte>.Empty : value.GetFirstRow()))
		{
			return value;
		}
		DataStorePartitionValue? resident;
		if (_store is BlockPartitionStore)
		{
			using BlockPartitionStore.ReadLease? read = CapturePagedRead(key);
			if (read == null || !TObjectType.MayHaveNativeMutation(read.Header))
			{
				return value;
			}
			resident = await read.ReadForReplayAsync(diagnostics, token);
		}
		else
		{
			resident = await ReadRecordAsync(key, forMerge: true, token);
		}
		DataStorePartitionValue resolved = PartitionReplayBuffer.ResolveValue<TObjectType>(resident, value);
		return resident is { } current && ReferenceEquals(current.GetFirstRow(), resolved.GetFirstRow())
			&& current.LastLogWriteTimeUtc == resolved.LastLogWriteTimeUtc && current.IsFinalized == resolved.IsFinalized ? null : resolved;
	}

	private async ValueTask<IDisposable?> AcquireReplayFenceAsync(DataStoreReplayDiagnostics? diagnostics, CancellationToken token)
	{
		using DataStoreReplayDiagnostics.Timing timing = diagnostics?.Measure(DataStoreReplayStage.Fence) ?? default;
		return _serializeMutations ? await _mutations.AcquireFenceAsync(token) : null;
	}

	private async ValueTask<IDisposable?> AcquireReplayMutationAsync(DataStorePartitionKey key, DataStoreReplayDiagnostics? diagnostics, CancellationToken token)
	{
		using DataStoreReplayDiagnostics.Timing timing = diagnostics?.Measure(DataStoreReplayStage.KeyLock) ?? default;
		return _serializeMutations ? await _mutations.AcquireAsync(key, token) : null;
	}

	private async ValueTask<BlockPartitionStore.WriteReservation?> ReserveReplayWriteAsync(DataStorePartitionKey key, DataStorePartitionValue value, DataStoreReplayDiagnostics? diagnostics, CancellationToken token)
	{
		using DataStoreReplayDiagnostics.Timing timing = diagnostics?.Measure(DataStoreReplayStage.Admission) ?? default;
		return _store is BlockPartitionStore replayBlock ? await replayBlock.ReserveWriteAsync(key, value.IsDeleted() ? null : value.GetFirstRow(), diagnostics, token) : null;
	}

	public async Task InsertAsync(DataStorePartitionKey key, TObjectType record, bool isFinalized, CancellationToken cancellationToken)
	{
		using OperationScope op = BeginOperation();
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.insert_record");
		await EnsureHydrationAsync(cancellationToken);

		cancellationToken.ThrowIfCancellationRequested();

		using IDisposable? mutation = _serializeMutations ? await _mutations.AcquireAsync(key, cancellationToken) : null;

		bool hasSortKey = TObjectType.HasSortKey();
		record = TObjectType.WithFinalization(record, isFinalized);
		if (TObjectType.MergeOnWrite(record))
		{
			TObjectType? resident = null;
			if (await ReadRecordAsync(key, forMerge: true, cancellationToken) is DataStorePartitionValue retained && !retained.IsDeleted())
			{
				retained.AsObject(out TObjectType decoded);
				resident = decoded;
			}
			record = TObjectType.Merge(resident, record).Record;
		}
		byte[] payload = TObjectType.Serialize(record);
		(bool deleted, bool finalized) = TObjectType.ReadStorageState(payload, isFinalized);
		isFinalized = finalized;
		using BlockPartitionStore.WriteReservation? admission = _store is BlockPartitionStore writeBlock ? await writeBlock.ReserveWriteAsync(key, payload, cancellationToken) : null;

		// only commit to the log if this record is finalized
		// we have to always commit values to the log even if they are not finalized as they are needed in redis to be able to finalize a put from a separate pod
		// TODO: Could we insert it only into the value cache of redis while avoiding commiting it to log? That way its automatically only short lived
		//if (isFinalized)
		{
			bool writeToLog = true;
			bool forceWriteToLog = false;
			DateTime lastLogWriteTimeUtc = default;
			if (admission != null)
			{
				// Admission already compared the payload under the Block gate. The mutation lease keeps that
				// result valid until publication, including across asynchronous appends and store replacement.
				if (admission.Value.MatchingPayloadWriteTimeUtc is DateTime written && !HasFailedRefresh(key) && !ShouldRefresh(written))
				{
					writeToLog = false;
					lastLogWriteTimeUtc = written;
				}
			}
			else if (TryReadRecord(key, out DataStorePartitionValue value))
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
					lastLogWriteTimeUtc = value.LastLogWriteTimeUtc;
				}
			}

			if (writeToLog)
			{
				if (admission != null && _onObjectWritten != null && !deleted)
				{
					// Block writes must finish dependency keepalive before creating durable retention evidence.
					await _onObjectWritten.Invoke(_keyspaceId, _prefix, record, cancellationToken);
					cancellationToken.ThrowIfCancellationRequested();
				}
				await InsertIntoLogAsync(key, payload, cancellationToken);

				if (_onObjectWritten != null && !deleted)
				{
					if (admission == null)
					{
						await _onObjectWritten.Invoke(_keyspaceId, _prefix, record, cancellationToken);
					}
					else
					{
						_refreshFailures.TryRemove(new KeyValuePair<DataStorePartitionKey, int>(key, Volatile.Read(ref _refreshGeneration)));
					}
				}
			}

			// Republish the effective finalization. Native records carry their own sticky flag; legacy records
			// retain the caller flag. A suppressed append must keep its physical log-write time.
			DataStorePartitionValue newValue = writeToLog
				? new DataStorePartitionValue(payload, isFinalized)
				: new DataStorePartitionValue(payload, isFinalized, lastLogWriteTimeUtc);
			UpsertRecord(key, newValue, admission: admission);
		}
	}

	private async Task<bool> RefreshAsync(DataStorePartitionKey key, CancellationToken cancellationToken, RefreshWork? pending = null, bool onRequestPath = true, byte[]? knownRecentValue = null, bool throwOnIncompleteState = false)
	{
		// A queued refresh holds an operation reservation; explicit callers hold their own. Resolve the value
		// only after taking the mutation gate, never republish the payload captured by the original read.
		await EnsureHydrationAsync(cancellationToken, onRequestPath: pending == null && onRequestPath);
		using IDisposable? mutation = _serializeMutations ? await _mutations.AcquireAsync(key, cancellationToken) : null;
		cancellationToken.ThrowIfCancellationRequested();
		if (pending != null && pending.Generation != Volatile.Read(ref _refreshGeneration))
		{
			return true;
		}
		DataStorePartitionValue? selected;
		if (_store is BlockPartitionStore)
		{
			using BlockPartitionStore.ReadLease? read = CapturePagedRead(key);
			if (read == null)
			{
				ThrowIfStateIncomplete(throwOnIncompleteState);
				// Recent state can retain another pod's mutation after a local rebuild removes the record.
				return _tableLog.ReadRecentValueSupported && await ReadRecentValueAsync(key, cancellationToken) != null;
			}
			// Fresh dependencies need no payload read, but replayed appends may still owe a callback.
			// Explicit refresh must also check possible tombstones before accepting an incomplete partition.
			bool needsVisibilityCheck = throwOnIncompleteState && IsDegraded && !read.IsFinalized && TObjectType.MayContainTombstone(read.Length);
			if (!needsVisibilityCheck && !ShouldRefresh(read.LastLogWriteTimeUtc) && pending?.AttemptedPayload == null && !HasFailedRefresh(key))
			{
				return true;
			}
			selected = await read.ReadAsync(false, cancellationToken);
		}
		else
		{
			selected = await ReadRecordAsync(key, cancellationToken);
		}
		if (!selected.HasValue || !IsVisible(selected.Value))
		{
			ThrowIfStateIncomplete(throwOnIncompleteState);
			return selected.HasValue || (_tableLog.ReadRecentValueSupported && await ReadRecentValueAsync(key, cancellationToken) != null);
		}
		if (!selected.Value.IsFinalized)
		{
			return true;
		}

		DataStorePartitionValue value = selected.Value;
		byte[] payload = value.GetFirstRow();
		// Preserve knowledge from the consistent read even if that Redis entry has since expired.
		if (knownRecentValue != null && !ByteArrayComparer.Default.Equals(payload, knownRecentValue)
			&& !(pending?.AttemptedPayload != null && ByteArrayComparer.Default.Equals(payload, pending.AttemptedPayload)))
		{
			return true;
		}
		// An append can commit before reporting failure. Retain the attempted refresh across replay.
		bool unfinishedAttempt = pending?.AttemptedPayload != null && ByteArrayComparer.Default.Equals(payload, pending.AttemptedPayload);
		if (!ShouldRefresh(value.LastLogWriteTimeUtc) && !unfinishedAttempt && !HasFailedRefresh(key))
		{
			return true;
		}
		if ((_backgroundRefreshEnabled || TObjectType.MergeCapabilities != DataStoreMergeCapabilities.None) && _tableLog.ReadRecentValueSupported)
		{
			// Avoid a known newer remote value (including a tombstone). This is not a distributed CAS: the
			// existing cross-pod ordering model still applies to changes arriving after this check.
			byte[]? recent = await ReadRecentValueAsync(key, cancellationToken);
			if (recent != null && !ByteArrayComparer.Default.Equals(payload, recent)
				&& !(pending?.AttemptedPayload != null && ByteArrayComparer.Default.Equals(recent, pending.AttemptedPayload)
					&& ByteArrayComparer.Default.Equals(payload, pending.SourcePayload)))
			{
				return true;
			}
		}

		if (pending?.AttemptedPayload != null && (unfinishedAttempt || ByteArrayComparer.Default.Equals(payload, pending.SourcePayload)))
		{
			payload = pending.AttemptedPayload;
		}
		else
		{
			byte[] sourcePayload = payload;
			if ((TObjectType.MergeCapabilities & DataStoreMergeCapabilities.Freshness) != 0)
			{
				value.AsObject(out TObjectType record);
				payload = TObjectType.Serialize(TObjectType.Refresh(record, DateTime.UtcNow, _settings.CurrentValue.RefMergeWritesEnabled));
			}
			if (pending != null)
			{
				pending.SourcePayload = sourcePayload;
				pending.AttemptedPayload = payload;
			}
		}
		using BlockPartitionStore.WriteReservation? admission = _store is BlockPartitionStore writeBlock ? await writeBlock.ReserveWriteAsync(key, payload, cancellationToken) : null;
		// Commit fresh retention evidence only after the dependencies have been refreshed successfully.
		if (_onObjectWritten != null)
		{
			TObjectType.Deserialize(payload, out TObjectType record);
			await _onObjectWritten(_keyspaceId, _prefix, record, cancellationToken);
		}
		if ((_backgroundRefreshEnabled || TObjectType.MergeCapabilities != DataStoreMergeCapabilities.None) && _tableLog.ReadRecentValueSupported)
		{
			// Dependencies may have waited on remote services while another pod updated or deleted the record.
			byte[]? recent = await ReadRecentValueAsync(key, cancellationToken);
			if (recent != null && !ByteArrayComparer.Default.Equals(value.GetFirstRow(), recent)
				&& !ByteArrayComparer.Default.Equals(payload, recent))
			{
				return true;
			}
		}
		cancellationToken.ThrowIfCancellationRequested();
		await InsertIntoLogAsync(key, payload, cancellationToken);
		UpsertRecord(key, new DataStorePartitionValue(payload, value.IsFinalized), admission: admission);
		_refreshFailures.TryRemove(new KeyValuePair<DataStorePartitionKey, int>(key, Volatile.Read(ref _refreshGeneration)));
		return true;
	}

	private async Task<byte[]?> ReadRecentValueAsync(DataStorePartitionKey key, CancellationToken cancellationToken)
	{
		try
		{
			return await _tableLog.ReadRecentValueAsync(key).WaitAsync(cancellationToken);
		}
		catch (Exception exception) when (exception is not (OperationCanceledException or RemoteServiceException))
		{
			throw new RemoteServiceException("Unable to read recent DataStore state for refresh.", exception);
		}
	}

	/// <summary>Times the log append independently of the required object-written callback.</summary>
	private async Task InsertIntoLogAsync(DataStorePartitionKey key, byte[] payload, CancellationToken cancellationToken)
	{
		DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.update_log")
			.SetAttribute("type", _type.ToString())
			.SetAttribute("keyspace", _keyspaceId.ToString())
			.SetAttribute("prefix", _prefix)
			.SetAttribute("payload_bytes", payload.Length);
		long startTimestamp = Stopwatch.GetTimestamp();
		string outcome = "error";
		try
		{
			await _tableLog.InsertAsync(key, payload, cancellationToken);
			outcome = "success";
		}
		catch (OperationCanceledException)
		{
			outcome = "canceled";
			throw;
		}
		finally
		{
			scope.SetAttribute("outcome", outcome);
			scope.Dispose();
			double elapsedMs = Stopwatch.GetElapsedTime(startTimestamp).TotalMilliseconds;
			// Sample 10% of appends taking at least one second. Prefixes/keys never become metric dimensions.
			if (elapsedMs >= 1000 && Random.Shared.Next(10) == 0)
			{
				_logger.LogInformation("Slow DataStore log insert for {TableType} {Keyspace}/{Prefix}: {ElapsedMs} ms, {PayloadBytes} bytes, {Outcome} (sample rate {SampleRate})",
					_type, _keyspaceId, _prefix, elapsedMs, payload.Length, outcome, 0.1);
			}
		}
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

	public async Task<bool> EnsureRefreshAsync(DataStorePartitionKey key, CancellationToken cancellationToken, bool onRequestPath = true)
	{
		using OperationScope op = BeginOperation();
		await EnsureHydrationAsync(cancellationToken, onRequestPath);

		cancellationToken.ThrowIfCancellationRequested();

		return await RefreshAsync(key, cancellationToken, onRequestPath: onRequestPath, throwOnIncompleteState: true);
	}

	/// <summary>
	/// Looks up a key. With <paramref name="throwOnIncompleteState"/> a miss against a degraded partition raises
	/// <see cref="PartitionStateIncompleteException"/> instead of reporting the record as absent - for the callers where a
	/// wrong "no" destroys data, not for ordinary reads which are happy to treat a degraded miss as a miss.
	/// </summary>
	public async Task<DataStorePartitionValue?> FindAsync(DataStorePartitionKey key, bool consistentRead, bool throwOnIncompleteState, CancellationToken cancellationToken)
		=> (await FindRecordAsync(key, consistentRead, throwOnIncompleteState, true, cancellationToken)).Value;

	private async Task<DataStorePartitionValue?> FindResidentAsync(DataStorePartitionKey key, bool consistentRead, bool throwOnIncompleteState, bool refreshLifetime, CancellationToken cancellationToken)
	{
		using OperationScope op = BeginOperation();
		bool shouldAttemptConsistentRead = consistentRead && _tableLog.ReadRecentValueSupported;
		Task<byte[]?> readTask = shouldAttemptConsistentRead ? _tableLog.ReadRecentValueAsync(key) : Task.FromResult<byte[]?>(null);
		await EnsureHydrationAsync(cancellationToken);

		cancellationToken.ThrowIfCancellationRequested();

		bool found = refreshLifetime && _backgroundRefreshEnabled
			? TryFindAndQueueRefresh(key, shouldAttemptConsistentRead ? readTask : null, out DataStorePartitionValue value)
			: TryReadRecord(key, out value);
		if (found)
		{
			byte[]? recentValue = shouldAttemptConsistentRead ? await readTask : null;
			try
			{
				// Background eligibility was checked while reserving the response value above.
				if (refreshLifetime && !_backgroundRefreshEnabled && (ShouldRefresh(value.LastLogWriteTimeUtc) || HasFailedRefresh(key)))
				{
					await RefreshAsync(key, cancellationToken, knownRecentValue: recentValue);
				}
			}
			catch (Exception exception) when (exception is not (PartitionCapacityException or PartitionAdmissionException or RemoteServiceException or PartitionStateIncompleteException or OperationCanceledException))
			{
				// invalid object, ignore it
				return null;
			}

			if (shouldAttemptConsistentRead)
			{
				// old value exists but consistent read was requested so we use the recent value if present as that should always be more up to date
				if (recentValue != null)
				{
					// Native values carry finalization; legacy values inherit the existing physical flag.
					return VisibleValue(DecodeStoredValue(recentValue, value.IsFinalized, DateTime.UtcNow), throwOnIncompleteState);
				}
				// if the partition hasn't been changed recently we return the value we have in our local lookup
			}

			if (!IsVisible(value))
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
				// A legacy Redis-only value has unknown finalization; native values carry their own flag.
				return VisibleValue(DecodeStoredValue(recentValue, false, DateTime.UtcNow), throwOnIncompleteState);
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
		if (throwOnIncompleteState && IsDegraded)
		{
			throw new PartitionStateIncompleteException(_type, _keyspaceId, _prefix);
		}
	}

	public async Task DeleteAsync(DataStorePartitionKey key, CancellationToken cancellationToken)
	{
		using OperationScope op = BeginOperation();
		using DataStoreOperation scope = _tracer.BeginDataStoreOperation("datastore.delete_record");
		await EnsureHydrationAsync(cancellationToken);

		using IDisposable? mutation = _serializeMutations ? await _mutations.AcquireAsync(key, cancellationToken) : null;

		using BlockPartitionStore.WriteReservation? admission = (_store as BlockPartitionStore)?.ReserveWrite(key, null);

		// insert the delete record into the log
		await _tableLog.InsertAsync(key, Array.Empty<byte>(), cancellationToken: cancellationToken);

		RemoveRecord(key, admission: admission);
	}

	public async IAsyncEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> EnumerateRecordsAsync([EnumeratorCancellation] CancellationToken cancellationToken)
	{
		using OperationScope op = BeginOperation();
		// this is a full scan, used by the ref GC to walk every record, so a hydration here is not a request stalling on a
		// cold partition - counting it would drown out the signal the wait counter exists for
		await EnsureHydrationAsync(cancellationToken, onRequestPath: false);

		if (_store is BlockPartitionStore block)
		{
			foreach (DataStorePartitionKey key in block.EnumerateKeys(() => (BlockPartitionStore)_store))
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (await ReadRecordAsync(key, cancellationToken) is DataStorePartitionValue value && IsVisible(value))
				{
					yield return (key, value);
				}
			}
		}
		else
		{
			foreach ((DataStorePartitionKey key, DataStorePartitionValue value) in _store.Enumerate())
			{
				cancellationToken.ThrowIfCancellationRequested();
				if (IsVisible(value))
				{
					yield return (key, value);
				}
			}
		}
	}

	/// <summary>Scans record keys without copying their payloads.</summary>
	public async IAsyncEnumerable<DataStorePartitionKey> EnumerateKeysAsync([EnumeratorCancellation] CancellationToken cancellationToken)
	{
		using OperationScope op = BeginOperation();
		await EnsureHydrationAsync(cancellationToken, onRequestPath: false);

		foreach (DataStorePartitionKey key in _store is BlockPartitionStore block
			? block.EnumerateKeys(() => (BlockPartitionStore)_store) : _store.EnumerateKeys())
		{
			cancellationToken.ThrowIfCancellationRequested();
			if (await IsVisibleKeyAsync(key, cancellationToken))
			{
				yield return key;
			}
		}
	}

	public async Task<long> DropPartitionAsync(CancellationToken cancellationToken)
	{
		using IDisposable? mutation = _serializeMutations ? await _mutations.AcquireExclusiveAsync(cancellationToken) : null;
		// Old queued jobs cannot touch a recreated partition; active appends have finished before deletion.
		Interlocked.Increment(ref _refreshGeneration);
		_refreshFailures.Clear();
		// Serialize generation invalidation with rebuild publication.
		lock (_swapLock)
		{
			Interlocked.Increment(ref _rebuildGeneration);
		}
		ClearPendingRebuild();
		lock (_swapLock)
		{
			_admissionRetrySegment = null;
			_isAdmissionIncomplete = false;
		}
		_blockMaintenance?.Forget(this);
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

	/// <summary>
	/// The rebuild this partition owes, or null if it owes none. The "owes none" case is decided here rather than by
	/// each caller so that the scheduled pass and the pending gauges cannot disagree about what counts as pending.
	/// </summary>
	public PendingRebuild? GetPendingRebuild()
	{
		lock (_pendingRebuildLock)
		{
			if (_pendingRebuildSegments == 0)
			{
				return null;
			}

			return new PendingRebuild(_type, _keyspaceId, _prefix, _pendingRebuildSegments, _oldestPendingRebuildUtc);
		}
	}

	/// <summary>
	/// Deletes expired segments and records how many went, without rebuilding. Deletion stays on the independent retention poll
	/// to keep disk and replay size bounded - while the replay it used to trigger is left to
	/// <see cref="RebuildIfPendingAsync"/>, unless <see cref="DataStoreSettings.DeferRebuildToSchedule"/> is off.
	/// </summary>
	public async Task RunGarbageCollectionAsync(CancellationToken cancellationToken)
	{
		int collectedSegments = await _tableLog.RunGarbageCollectionAsync(cancellationToken);

		if (collectedSegments <= 0)
		{
			return;
		}

		lock (_pendingRebuildLock)
		{
			if (_pendingRebuildSegments == 0)
			{
				_oldestPendingRebuildUtc = DateTime.UtcNow;
			}

			_pendingRebuildSegments += collectedSegments;
		}

		if (!_settings.CurrentValue.DeferRebuildToSchedule)
		{
			// the kill switch, and the only difference it makes: the same rebuild, run here rather than on the schedule
			await RebuildIfPendingAsync(cancellationToken);
		}
	}

	/// <summary>
	/// Rebuilds this partition if segments have been collected since it last did, dropping resident records whose
	/// backing segments are gone so that what is in memory matches what a fresh hydration would produce.
	///
	/// Deferring this is a staleness window, not a correctness break: a read of a record whose segments have aged out
	/// goes through ShouldRefresh and resurrects it durably, and blob GC only keeps blobs alive longer, which is the
	/// conservative direction.
	/// </summary>
	/// <returns>true if a rebuild published.</returns>
	public async Task<bool> RebuildIfPendingAsync(CancellationToken cancellationToken)
	{
		// One rebuild per partition at a time. RebuildPartitionAsync uses the single _dirtyKeys slot as both its dirty
		// key set and its "in flight" flag, so two overlapping rebuilds corrupt each other: the second overwrites the
		// first's tracking set, the first's finally then nulls the field, and the second dereferences it under the swap
		// lock. There are two drivers now - the scheduled pass, and the collection poll when DeferRebuildToSchedule is
		// off - so the overlap is reachable rather than theoretical.
		if (Interlocked.CompareExchange(ref _rebuildInFlight, 1, 0) != 0)
		{
			return false;
		}

		try
		{
			return await RebuildIfPendingInternalAsync(cancellationToken);
		}
		finally
		{
			Interlocked.Exchange(ref _rebuildInFlight, 0);
		}
	}

	/// <summary>Retention debt and resident-only work remain independent; observing either never hydrates.</summary>
	public PendingPartitionMaintenance? GetPendingMaintenance()
	{
		PartitionMaintenanceReason reasons = GetPendingRebuild().HasValue ? PartitionMaintenanceReason.Retention : PartitionMaintenanceReason.None;
		if (_isHydrated && _store is BlockPartitionStore block && block.HasReclamationWork)
		{
			reasons |= PartitionMaintenanceReason.BlockReclamation;
		}
		return reasons == PartitionMaintenanceReason.None ? null : new(_type, _keyspaceId, _prefix, reasons);
	}

	/// <summary>Retention wins over resident reclamation; neither path extends the pass to new retention debt.</summary>
	public async Task<PartitionMaintenanceOutcome> MaintainAsync(CancellationToken cancellationToken)
	{
		if (Interlocked.CompareExchange(ref _rebuildInFlight, 1, 0) != 0)
		{
			return PartitionMaintenanceOutcome.Deferred;
		}
		try
		{
			cancellationToken.ThrowIfCancellationRequested();
			// Prevent dehydration while doing resident maintenance without making this background work an idle touch.
			using OperationScope operation = BeginOperation(touchIdle: false);
			if (GetPendingRebuild().HasValue)
			{
				// A replacement already packs survivors. Never compact its detached predecessor as a second action.
				if (await RebuildIfPendingInternalAsync(cancellationToken))
				{
					return PartitionMaintenanceOutcome.Rebuilt;
				}
				return GetPendingRebuild().HasValue ? PartitionMaintenanceOutcome.Deferred : PartitionMaintenanceOutcome.Skipped;
			}
			int generation = Volatile.Read(ref _rebuildGeneration);
			if (!_isHydrated || _store is not BlockPartitionStore block || !block.HasReclamationWork)
			{
				return PartitionMaintenanceOutcome.Skipped;
			}
			// Packing, cohort waits and reservations run without the partition publication lock.
			bool completed = await block.ReclaimAsync(cancellationToken);
			lock (_swapLock)
			{
				if (generation != _rebuildGeneration || !ReferenceEquals(block, _store))
				{
					return PartitionMaintenanceOutcome.Skipped;
				}
			}
			return completed ? PartitionMaintenanceOutcome.Reclaimed : PartitionMaintenanceOutcome.Deferred;
		}
		finally
		{
			Interlocked.Exchange(ref _rebuildInFlight, 0);
		}
	}

	private async Task<bool> RebuildIfPendingInternalAsync(CancellationToken cancellationToken)
	{
		// Read after the guard above, not before it, so a rebuild that just published and retired its own count is not
		// double counted by whichever caller was waiting behind it.
		int pendingSegments;
		lock (_pendingRebuildLock)
		{
			pendingSegments = _pendingRebuildSegments;
		}

		if (pendingSegments == 0)
		{
			return false;
		}

		Lazy<Task> hydration = _hydration;
		if (!_isHydrated && !hydration.IsValueCreated)
		{
			// Nothing is resident and nobody is hydrating, so no in-memory state can still reference a collected
			// segment. Rebuilding would pull the entire partition into memory for no reason - and the count is
			// discharged rather than carried, because whenever this partition is next hydrated it reads only the
			// surviving segments, which is exactly what a rebuild would have produced.
			//
			// A partition collected while cold that then hydrates before this pass reaches it does still get one
			// unnecessary rebuild, because the test above no longer holds by then. That is bounded at one per
			// partition per pass and only for partitions that went cold to hot that day, so it is left alone rather
			// than discharged from the hydration path, which runs at startup and is not worth the extra bookkeeping.
			ClearPendingRebuild();
			return false;
		}

		if (!_isHydrated)
		{
			// A first hydration is in flight; let it finish rather than rebuilding on top of a half-built store. We
			// are on a background pass here, so waiting costs no request latency. The count is deliberately left
			// pending, so a hydration that faults does not lose the rebuild it owed.
			try
			{
				await hydration.Value;
			}
			catch (Exception e)
			{
				_logger.LogError(e, "Hydration faulted while waiting to rebuild {Type} {Keyspace} {Prefix}, leaving {PendingSegments} collected segments pending for the next pass", _type, _keyspaceId, _prefix, pendingSegments);
				return false;
			}
		}

		DateTime startedUtc = DateTime.UtcNow;
		try
		{
			if (!await RebuildPartitionAsync(cancellationToken))
			{
				// nothing published, so the count stays owed - otherwise a partition that can never rebuild would
				// quietly stop trying, which is the one failure mode this counter exists to prevent
				return false;
			}

			lock (_pendingRebuildLock)
			{
				// Subtracted rather than zeroed. A collection pass can land while the replay is running, and the
				// replay enumerated the log as it was when it started, so anything collected since is still owed.
				_pendingRebuildSegments -= pendingSegments;
				if (_pendingRebuildSegments <= 0)
				{
					_pendingRebuildSegments = 0;
				}
				else
				{
					// what is left arrived at or after the replay began, so this is the earliest it can have been
					_oldestPendingRebuildUtc = startedUtc;
				}
			}

			return true;
		}
		finally
		{
			// Drained even when the rebuild threw, so a deferred announcement is not left waiting for whenever the
			// next rebuild happens to come round. It swallows its own failures, so it cannot mask the rebuild's.
			await ReplayDeferredSegmentAsync(cancellationToken);
		}
	}

	/// <summary>
	/// Forgets any rebuild this partition owed, for the paths where the resident state it would have corrected is
	/// being discarded outright. Carrying the count across a dehydration would spend a full log replay re-deriving
	/// state that a cold hydration is about to build correctly from the surviving segments anyway.
	/// </summary>
	private void ClearPendingRebuild()
	{
		lock (_pendingRebuildLock)
		{
			_pendingRebuildSegments = 0;
		}
	}

	/// <summary>
	/// Hands an announced segment to an in-flight rebuild instead of replaying it now. A rebuild reads the entire
	/// log, so the replay is usually redundant work, and it is the overlap of the two that lets a background replay
	/// block live writes: while a rebuild is in flight every write to the partition goes through
	/// <see cref="_swapLock"/>, so the replay's fold is held against them.
	///
	/// Deferred, never dropped. A segment another pod flushed after this rebuild started reading is not in what the
	/// rebuild enumerates, so something still has to replay it.
	/// </summary>
	/// <returns>true when the segment was handed over and the caller must not replay it.</returns>
	private bool TryDeferDuringRebuild(DataStoreSegmentId newSegment)
	{
		lock (_swapLock)
		{
			if (_dirtyKeys == null)
			{
				// no rebuild in flight, or it published while we were on our way here - replay normally
				return false;
			}

			// Keep the OLDEST, so the single replay after the rebuild covers every announcement deferred into it.
			if (_deferredSegment == null || newSegment.CompareTo(_deferredSegment.Value) < 0)
			{
				_deferredSegment = newSegment;
			}
			return true;
		}
	}

	/// <summary>
	/// Replays a segment whose announcement arrived while a rebuild was in flight, now that the rebuild has
	/// published - so it takes no lock another writer needs and any fold it owes is paid uncontended.
	///
	/// The replay is deliberately not skipped when the rebuild looks like it already covered the segment. Segment ids
	/// carry only second granularity and come from other pods, so an announced segment can sort older than the resume
	/// point - which is exactly why <see cref="HydratePartitionAsync"/> clamps its start point back to it. When the
	/// rebuild did cover it the replay reads a segment or two, applies entries that are already resident and folds
	/// nothing, which is cheap: re-applying an entry is idempotent.
	/// </summary>
	private async Task ReplayDeferredSegmentAsync(CancellationToken cancellationToken)
	{
		DataStoreSegmentId? deferred;
		lock (_swapLock)
		{
			deferred = _deferredSegment;
			_deferredSegment = null;
		}

		if (deferred == null)
		{
			return;
		}

		try
		{
			await IncrementallyHydrateAsync(deferred.Value, cancellationToken);
			DataStoreRebuildTestHooks.DeferredSegmentReplayed?.Invoke(deferred.Value);
		}
		catch (Exception e)
		{
			// Contained to this partition, as the rebuild itself is - but the announcement must not die with the
			// attempt. Put it back (keeping whatever older one arrived meanwhile) so the next rebuild retries it,
			// otherwise a single failure here silently loses a segment: nothing else would replay it, and the
			// partition would serve an incomplete view without ever being marked degraded.
			lock (_swapLock)
			{
				if (_deferredSegment == null || deferred.Value.CompareTo(_deferredSegment.Value) < 0)
				{
					_deferredSegment = deferred;
				}
			}
			_logger.LogError(e, "Failed to replay the segment deferred during a rebuild of {Type} {Keyspace} {Prefix}, it will be retried after the next rebuild", _type, _keyspaceId, _prefix);
		}
	}

	public void Dispose()
	{
		_blockMaintenance?.Forget(this);
		_replays.Close(DisposeStore);
	}

	private void DisposeStore()
	{
		// The active replay may have scheduled a retry after Dispose first forgot this partition.
		_blockMaintenance?.Forget(this);
		IPartitionRecordStore previous;
		long previousTrackedBytes;
		lock (_swapLock)
		{
			Interlocked.Increment(ref _rebuildGeneration);
			previous = _store;
			previousTrackedBytes = Interlocked.Exchange(ref _trackedBytes, 0);
		}
		_mutations.Dispose();
		if (previous is BlockPartitionStore)
		{
			previous.Clear();
		}
		if (previousTrackedBytes != 0)
		{
			s_partitionSizeCounter!.Add(-previousTrackedBytes, _metricTags);
		}
	}

	public async Task IncrementallyHydrateAsync(DataStoreSegmentId newSegment, CancellationToken cancellationToken)
		=> await IncrementallyHydrateInternalAsync(newSegment, packOnAdmission: false, cancellationToken);

	private async Task<bool> IncrementallyHydrateInternalAsync(DataStoreSegmentId newSegment, bool packOnAdmission, CancellationToken cancellationToken)
	{
		using OperationScope operation = BeginOperation(touchIdle: false);
		return await _replays.RunAsync(newSegment, packOnAdmission, RunIncrementalReplayAsync, cancellationToken);
	}

	private async Task<bool> RunIncrementalReplayAsync(DataStoreReplayBatch batch, CancellationToken cancellationToken)
	{
		DataStoreReplayDiagnostics diagnostics = new(_type, _keyspaceId, batch);
		try
		{
			bool result = await ReplayIncrementalBatchAsync(batch.Segment, batch.PackOnAdmission, diagnostics, cancellationToken);
			if (diagnostics.Outcome == "error")
			{
				diagnostics.Outcome = result ? "success" : "deferred";
			}
			return result;
		}
		catch (OperationCanceledException) when (cancellationToken.IsCancellationRequested)
		{
			diagnostics.Outcome = "canceled";
			throw;
		}
		catch (PartitionAdmissionException)
		{
			diagnostics.Outcome = "admission";
			throw;
		}
		catch
		{
			diagnostics.Outcome = "error";
			throw;
		}
		finally
		{
			diagnostics.Report(_logger, _type, _keyspaceId, _prefix, batch);
		}
	}

	private async Task<bool> ReplayIncrementalBatchAsync(DataStoreSegmentId newSegment, bool packOnAdmission, DataStoreReplayDiagnostics diagnostics, CancellationToken cancellationToken)
	{
		using OperationScope op = BeginOperation(touchIdle: false);
		// driven by a cloud event announcing a new segment, so this is a background hydration and not a request stalling on one
		bool hydrationHappened = await EnsureHydrationAsync(cancellationToken, onRequestPath: false);
		if (hydrationHappened)
		{
			// we were not hydrated at all so this hydration will have included the latest segment
			diagnostics.Outcome = "cold_hydration";
			return true;
		}

		long retryVersion;
		lock (_swapLock)
		{
			retryVersion = _admissionRetryVersion;
			if (_admissionRetrySegment != null && _admissionRetrySegment.Value.CompareTo(newSegment) < 0)
			{
				newSegment = _admissionRetrySegment.Value;
			}
		}

		// Checked only once the partition is known to be hydrated. Deferring on a COLD partition would be a different
		// thing entirely - !_isHydrated also means "the first hydration is in flight" - and dropping an announcement
		// there leaves _lastHydratedSegment stale without setting _isDegraded, which is the silent partial hydration
		// that can let blob GC delete live blobs.
		if (TryDeferDuringRebuild(newSegment))
		{
			return false;
		}

		// Hydrate everything from where we last read onwards, which normally already covers the announced segment. It is
		// passed in only to pull that starting point back if it turns out to be older, never to narrow the replay down
		// to itself - any other segment written since we last hydrated has to come along too.
		try
		{
			await HydratePartitionAsync(incremental: true, announcedSegment: newSegment, cancellationToken: cancellationToken, packOnAdmission: packOnAdmission, diagnostics: diagnostics);
			lock (_swapLock)
			{
				// Ordinary announcements can complete recovery too. A newer failure must survive this replay.
				if (_admissionRetryVersion == retryVersion)
				{
					_admissionRetrySegment = null;
					_isAdmissionIncomplete = false;
				}
			}
			return true;
		}
		catch (PartitionAdmissionException exception)
		{
			lock (_swapLock)
			{
				_isAdmissionIncomplete = true;
				_admissionRetryVersion++;
				if (_admissionRetrySegment == null || newSegment.CompareTo(_admissionRetrySegment.Value) < 0)
				{
					_admissionRetrySegment = newSegment;
				}
			}
			exception.ReplayRetryScheduled = _blockMaintenance?.ScheduleReplay(this, RetryAdmissionReplayAsync, _type.ToString(), _keyspaceId.ToString(), _prefix) == true;
			throw;
		}
	}

	private async Task<BlockRetryOutcome> RetryAdmissionReplayAsync(CancellationToken token)
	{
		// Pin resident state before inspecting the retry cursor so dehydration cannot race this attempt.
		using OperationScope operation = BeginOperation(touchIdle: false);
		DataStoreSegmentId? segment;
		lock (_swapLock)
		{
			segment = _admissionRetrySegment;
		}
		if (segment == null)
		{
			return BlockRetryOutcome.Complete;
		}
		// Do not hold the single maintenance dispatcher behind a replay owned by an announcement.
		bool? replayed = await _replays.TryRunAsync(segment.Value, packOnAdmission: true, RunIncrementalReplayAsync, token);
		if (replayed == null)
		{
			return BlockRetryOutcome.StoreBusy;
		}
		if (!replayed.Value)
		{
			return BlockRetryOutcome.Deferred;
		}
		lock (_swapLock)
		{
			return _admissionRetrySegment == null ? BlockRetryOutcome.Complete : BlockRetryOutcome.More;
		}
	}
}

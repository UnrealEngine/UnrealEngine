// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Threading;

namespace Jupiter.DataStore;

/// <summary>
/// Storage backend for a single DataStore partition's in-memory records.
/// </summary>
internal interface IPartitionRecordStore
{
	bool TryGetValue(DataStorePartitionKey key, out DataStorePartitionValue value);

	/// <summary>Inserts or replaces a value. Returns the change in tracked byte size (newSize - previousSize).</summary>
	long Upsert(DataStorePartitionKey key, DataStorePartitionValue value);

	/// <summary>Removes a value if present. Returns the (negative) change in tracked byte size, or 0 if absent.</summary>
	long Remove(DataStorePartitionKey key);

	void Clear();

	IEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> Enumerate();

	bool IsEmpty { get; }

	int Count { get; }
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

	public bool TryGetValue(DataStorePartitionKey key, out DataStorePartitionValue value) => _values.TryGetValue(key, out value);

	public long Upsert(DataStorePartitionKey key, DataStorePartitionValue value)
	{
		long previousSize = 0;
		_values.AddOrUpdate(key, value, (_, existing) =>
		{
			previousSize = existing.Size;
			return value;
		});
		return value.Size - previousSize;
	}

	public long Remove(DataStorePartitionKey key)
	{
		if (_values.TryRemove(key, out DataStorePartitionValue removed))
		{
			return -removed.Size;
		}
		return 0;
	}

	public void Clear() => _values.Clear();

	public IEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> Enumerate()
	{
		foreach (KeyValuePair<DataStorePartitionKey, DataStorePartitionValue> pair in _values)
		{
			yield return (pair.Key, pair.Value);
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
	/// <summary>Floor for the adaptive merge cadence: the delta is folded after at least this many writes.</summary>
	private const int DefaultMinMergeThreshold = 4096;

	/// <summary>Upper bound on the cadence so a very large partition still bounds how big the (pointer-rich) live delta can grow.</summary>
	private const int MaxMergeThreshold = 32768;

	private readonly int _minMergeThreshold;

	private readonly ConcurrentDictionary<DataStorePartitionKey, DeltaEntry> _delta = new ConcurrentDictionary<DataStorePartitionKey, DeltaEntry>(Environment.ProcessorCount, capacity: 1024);

	private volatile Snapshot _snapshot = Snapshot.Empty;

	private readonly Lock _mergeLock = new Lock();

	private int _writesSinceMerge;
	private long _reportedBytes;

	public CompactPartitionStore(int minMergeThreshold = DefaultMinMergeThreshold)
	{
		if (minMergeThreshold <= 0)
		{
			throw new ArgumentOutOfRangeException(nameof(minMergeThreshold));
		}
		_minMergeThreshold = minMergeThreshold;
	}

	public bool IsEmpty => Count == 0;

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

	public long Upsert(DataStorePartitionKey key, DataStorePartitionValue value)
	{
		byte[] payload = value.GetFirstRow();
		long previousSize = EffectiveSize(key);

		// lock-free publish of the write; overwrites any prior delta entry or tombstone for this key
		_delta[key] = new DeltaEntry(payload, value.CreationTime.Ticks, value.IsFinalized);

		long opDelta = payload.Length - (previousSize < 0 ? 0 : previousSize);
		Interlocked.Add(ref _reportedBytes, opDelta);
		return opDelta + MaybeMerge();
	}

	public long Remove(DataStorePartitionKey key)
	{
		long previousSize = EffectiveSize(key);
		if (previousSize < 0)
		{
			// not present
			return 0;
		}

		// Always shadow with a tombstone (rather than dropping a delta-only entry): it overrides any delta upsert
		// and shadows a snapshot entry, and is resolved at the next merge. Deciding "drop vs tombstone" from the
		// snapshot would race a concurrent merge that moves the key from the delta into the snapshot.
		_delta[key] = DeltaEntry.Tombstone;

		long opDelta = -previousSize;
		Interlocked.Add(ref _reportedBytes, opDelta);
		return opDelta + MaybeMerge();
	}

	public void Clear()
	{
		lock (_mergeLock)
		{
			_delta.Clear();
			_snapshot = Snapshot.Empty;
			Interlocked.Exchange(ref _writesSinceMerge, 0);
			Interlocked.Exchange(ref _reportedBytes, 0);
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

	/// <summary>Adaptive cadence: fold after at least the snapshot's own size in writes (clamped), so merge cost amortizes to O(1) per write.</summary>
	private int MergeThreshold()
	{
		int n = _snapshot.Count;
		if (n < _minMergeThreshold)
		{
			return _minMergeThreshold;
		}
		return n > MaxMergeThreshold ? MaxMergeThreshold : n;
	}

	/// <summary>Counts the write and, when the cadence is reached, attempts a merge. Returns any byte-accounting correction to fold into the caller's reported delta.</summary>
	private long MaybeMerge()
	{
		if (Interlocked.Increment(ref _writesSinceMerge) < MergeThreshold())
		{
			return 0;
		}
		return TryMerge();
	}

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
			if (Volatile.Read(ref _writesSinceMerge) < MergeThreshold())
			{
				// a merge already drained the backlog between our threshold check and acquiring the lock
				return 0;
			}

			KeyValuePair<DataStorePartitionKey, DeltaEntry>[] folded = _delta.ToArray();
			Interlocked.Exchange(ref _writesSinceMerge, 0);
			if (folded.Length == 0)
			{
				return 0;
			}

			Dictionary<DataStorePartitionKey, DeltaEntry> foldedMap = new Dictionary<DataStorePartitionKey, DeltaEntry>(folded.Length);
			foreach (KeyValuePair<DataStorePartitionKey, DeltaEntry> pair in folded)
			{
				foldedMap[pair.Key] = pair.Value;
			}

			Snapshot merged = Snapshot.Build(_snapshot, foldedMap);
			_snapshot = merged; // publish BEFORE clearing folded keys so a concurrent reader never misses a key mid-swap

			foreach (KeyValuePair<DataStorePartitionKey, DeltaEntry> pair in folded)
			{
				// value-matched: leaves in place any key a writer overwrote during the merge (its newer value wins)
				_delta.TryRemove(pair);
			}

			// Resync the reported byte total to the exact value so per-op best-effort drift cannot accumulate.
			long exact = merged.TotalPayloadBytes + RemainingDeltaBytes();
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

	/// <summary>
	/// Immutable columnar snapshot of a partition. Keys are stored contiguously, sorted in ascending unsigned
	/// byte order. Payloads are concatenated into one buffer with a parallel offset index (entry i occupies
	/// <c>_payloads[_offsets[i] .. _offsets[i + 1]]</c>), which stores both fixed-stride and variable-length
	/// records. Creation ticks and the finalized bit live in further parallel columns indexed the same way.
	/// </summary>
	private sealed class Snapshot
	{
		private readonly int _count;
		private readonly int _keyLength;
		private readonly byte[] _keys;        // _count * _keyLength, sorted ascending (unsigned byte order)
		private readonly byte[] _payloads;    // all payloads concatenated
		private readonly int[] _offsets;      // _count + 1 entries; entry i is _payloads[_offsets[i].._offsets[i+1]]
		private readonly long[] _ticks;       // _count
		private readonly ulong[] _finalized;  // bitset, ceil(_count / 64) words

		private Snapshot(int count, int keyLength, byte[] keys, byte[] payloads, int[] offsets, long[] ticks, ulong[] finalized)
		{
			_count = count;
			_keyLength = keyLength;
			_keys = keys;
			_payloads = payloads;
			_offsets = offsets;
			_ticks = ticks;
			_finalized = finalized;
		}

		public static readonly Snapshot Empty = new Snapshot(0, 0, Array.Empty<byte>(), Array.Empty<byte>(), new int[] { 0 }, Array.Empty<long>(), Array.Empty<ulong>());

		public int Count => _count;

		public long TotalPayloadBytes => _offsets[_count];

		public DataStorePartitionKey GetKey(int index)
		{
			byte[] key = new byte[_keyLength];
			Array.Copy(_keys, index * _keyLength, key, 0, _keyLength);
			return new DataStorePartitionKey(key);
		}

		public int GetPayloadLength(int index) => _offsets[index + 1] - _offsets[index];

		public DataStorePartitionValue GetValue(int index)
		{
			int start = _offsets[index];
			int length = _offsets[index + 1] - start;
			byte[] payload = new byte[length];
			Array.Copy(_payloads, start, payload, 0, length);
			bool finalized = (_finalized[index >> 6] & (1UL << (index & 63))) != 0;
			return new DataStorePartitionValue(payload, finalized, new DateTime(_ticks[index], DateTimeKind.Utc));
		}

		/// <summary>Binary search over the sorted key buffer; returns the index of the key or -1 if absent.</summary>
		public int IndexOf(DataStorePartitionKey key)
		{
			ReadOnlySpan<byte> target = key.Bytes;
			if (_count == 0 || target.Length != _keyLength)
			{
				return -1;
			}

			ReadOnlySpan<byte> keys = _keys;
			int lo = 0;
			int hi = _count - 1;
			while (lo <= hi)
			{
				int mid = (int)(((uint)lo + (uint)hi) >> 1);
				int cmp = keys.Slice(mid * _keyLength, _keyLength).SequenceCompareTo(target);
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

		/// <summary>
		/// Folds a write-delta into a base snapshot, producing a new immutable snapshot. Base entries that the
		/// delta overrides or tombstones are dropped; surviving entries and delta upserts are sorted by unsigned
		/// byte order and packed into fresh columns.
		/// </summary>
		public static Snapshot Build(Snapshot baseSnapshot, Dictionary<DataStorePartitionKey, DeltaEntry> delta)
		{
			List<Entry> entries = new List<Entry>(baseSnapshot._count + delta.Count);

			for (int i = 0; i < baseSnapshot._count; i++)
			{
				DataStorePartitionKey key = baseSnapshot.GetKey(i);
				if (delta.ContainsKey(key))
				{
					continue; // the delta pass decides this key's fate (override or tombstone)
				}
				int start = baseSnapshot._offsets[i];
				int length = baseSnapshot._offsets[i + 1] - start;
				byte[] payload = new byte[length];
				Array.Copy(baseSnapshot._payloads, start, payload, 0, length);
				bool finalized = (baseSnapshot._finalized[i >> 6] & (1UL << (i & 63))) != 0;
				entries.Add(new Entry(key.Bytes, payload, baseSnapshot._ticks[i], finalized));
			}

			foreach (KeyValuePair<DataStorePartitionKey, DeltaEntry> pair in delta)
			{
				if (pair.Value.IsTombstone)
				{
					continue;
				}
				entries.Add(new Entry(pair.Key.Bytes, pair.Value.Payload!, pair.Value.Ticks, pair.Value.Finalized));
			}

			int count = entries.Count;
			if (count == 0)
			{
				return Empty;
			}

			entries.Sort(static (a, b) => a.Key.AsSpan().SequenceCompareTo(b.Key.AsSpan()));

			int keyLength = entries[0].Key.Length;
			long totalPayload = 0;
			for (int i = 0; i < count; i++)
			{
				totalPayload += entries[i].Payload.Length;
			}
			if (totalPayload > Array.MaxLength)
			{
				// a single resident partition larger than the max array size is pathological; surface it clearly
				throw new InvalidOperationException($"Compact partition payloads ({totalPayload} bytes) exceed the maximum single-buffer size.");
			}

			byte[] keys = new byte[count * keyLength];
			byte[] payloads = new byte[(int)totalPayload];
			int[] offsets = new int[count + 1];
			long[] ticks = new long[count];
			ulong[] finalizedBits = new ulong[(count + 63) >> 6];

			int offset = 0;
			for (int i = 0; i < count; i++)
			{
				Entry e = entries[i];
				if (e.Key.Length != keyLength)
				{
					throw new InvalidOperationException("Compact partition store requires every key to share a fixed length.");
				}
				Array.Copy(e.Key, 0, keys, i * keyLength, keyLength);
				Array.Copy(e.Payload, 0, payloads, offset, e.Payload.Length);
				offset += e.Payload.Length;
				offsets[i + 1] = offset;
				ticks[i] = e.Ticks;
				if (e.Finalized)
				{
					finalizedBits[i >> 6] |= 1UL << (i & 63);
				}
			}

			return new Snapshot(count, keyLength, keys, payloads, offsets, ticks, finalizedBits);
		}

		private readonly struct Entry
		{
			public readonly byte[] Key;
			public readonly byte[] Payload;
			public readonly long Ticks;
			public readonly bool Finalized;

			public Entry(byte[] key, byte[] payload, long ticks, bool finalized)
			{
				Key = key;
				Payload = payload;
				Ticks = ticks;
				Finalized = finalized;
			}
		}
	}
}

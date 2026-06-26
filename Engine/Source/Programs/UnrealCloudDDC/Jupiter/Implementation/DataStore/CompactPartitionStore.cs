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
/// The bulk of the data lives in an immutable <see cref="Snapshot"/> made of a handful of large primitive
/// arrays
///
/// The payload buffer is ragged (offset-indexed), so it stores both fixed-stride records (Blob, Cid) and the
/// variable-length Ref records with the same layout - a fixed-stride table is simply the case where every
/// offset is a multiple of the stride. Keys are still fixed length (a 20-byte hash for all current tables).
///
/// Recent writes accumulate in a small bounded write-delta and are folded into a freshly built snapshot once
/// the delta fills. Readers are lock-free: a single volatile read of the immutable <see cref="State"/> yields a
/// coherent (snapshot, delta) pair, so look-up order within it never races a merge. Writers serialize on a lock
/// and publish a new immutable State via a copy-on-write reference swap.
/// </summary>
internal sealed class CompactPartitionStore : IPartitionRecordStore
{
	/// <summary>Number of buffered writes tolerated before the delta is folded into a new snapshot.</summary>
	private const int DefaultDeltaMergeThreshold = 64;

	private readonly int _deltaMergeThreshold;
	private readonly Lock _writeLock = new Lock();

	private volatile State _state;

	public CompactPartitionStore(int deltaMergeThreshold = DefaultDeltaMergeThreshold)
	{
		if (deltaMergeThreshold <= 0)
		{
			throw new ArgumentOutOfRangeException(nameof(deltaMergeThreshold));
		}

		_deltaMergeThreshold = deltaMergeThreshold;
		_state = State.CreateEmpty();
	}

	public bool IsEmpty => _state.LogicalCount == 0;

	public int Count => _state.LogicalCount;

	public bool TryGetValue(DataStorePartitionKey key, out DataStorePartitionValue value)
	{
		// One volatile read yields a coherent (snapshot, delta) pair: the delta always shadows the snapshot, so
		// checking the delta first and the snapshot second can never miss a key that is present in either.
		State state = _state;
		if (state.Delta.TryGetValue(key, out DeltaEntry entry))
		{
			if (entry.IsTombstone)
			{
				value = default;
				return false;
			}
			value = entry.ToValue();
			return true;
		}

		Snapshot snapshot = state.Snapshot;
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
		DeltaEntry newEntry = new DeltaEntry(payload, value.CreationTime.Ticks, value.IsFinalized);

		lock (_writeLock)
		{
			State current = _state;
			bool existed = TryGetEffectiveSize(current, key, out long previousSize);

			Dictionary<DataStorePartitionKey, DeltaEntry> newDelta = new Dictionary<DataStorePartitionKey, DeltaEntry>(current.Delta);
			newDelta[key] = newEntry;

			int logicalCount = current.LogicalCount + (existed ? 0 : 1);
			PublishOrMerge(current.Snapshot, newDelta, logicalCount);

			return payload.Length - previousSize;
		}
	}

	public long Remove(DataStorePartitionKey key)
	{
		lock (_writeLock)
		{
			State current = _state;
			if (!TryGetEffectiveSize(current, key, out long previousSize))
			{
				// nothing present to remove
				return 0;
			}

			Dictionary<DataStorePartitionKey, DeltaEntry> newDelta = new Dictionary<DataStorePartitionKey, DeltaEntry>(current.Delta);
			if (current.Snapshot.IndexOf(key) >= 0)
			{
				// the snapshot still holds it - keep a tombstone so reads shadow the snapshot entry until the next merge
				newDelta[key] = DeltaEntry.Tombstone;
			}
			else
			{
				// only the delta held it - drop the entry outright
				newDelta.Remove(key);
			}

			PublishOrMerge(current.Snapshot, newDelta, current.LogicalCount - 1);
			return -previousSize;
		}
	}

	public void Clear()
	{
		lock (_writeLock)
		{
			_state = State.CreateEmpty();
		}
	}

	public IEnumerable<(DataStorePartitionKey, DataStorePartitionValue)> Enumerate()
	{
		State state = _state;
		Snapshot snapshot = state.Snapshot;
		for (int i = 0; i < snapshot.Count; i++)
		{
			DataStorePartitionKey key = snapshot.GetKey(i);
			if (state.Delta.ContainsKey(key))
			{
				// updated or tombstoned by the delta - emitted (or suppressed) by the delta pass below instead
				continue;
			}
			yield return (key, snapshot.GetValue(i));
		}

		foreach (KeyValuePair<DataStorePartitionKey, DeltaEntry> pair in state.Delta)
		{
			if (!pair.Value.IsTombstone)
			{
				yield return (pair.Key, pair.Value.ToValue());
			}
		}
	}

	/// <summary>Publishes the new state, folding the delta into a rebuilt snapshot first if it has grown too large. Caller must hold the write lock.</summary>
	private void PublishOrMerge(Snapshot snapshot, Dictionary<DataStorePartitionKey, DeltaEntry> delta, int logicalCount)
	{
		if (delta.Count >= _deltaMergeThreshold)
		{
			Snapshot merged = Snapshot.Build(snapshot, delta);
			_state = new State(merged, new Dictionary<DataStorePartitionKey, DeltaEntry>(), merged.Count);
		}
		else
		{
			_state = new State(snapshot, delta, logicalCount);
		}
	}

	/// <summary>
	/// Looks up the current byte size of the value stored under a key. Returns false (and size 0) when the key
	/// is absent or tombstoned. Presence is decided explicitly rather than by a zero size so that a legitimately
	/// empty payload is still counted as present, matching the dictionary store.
	/// </summary>
	private static bool TryGetEffectiveSize(State state, DataStorePartitionKey key, out long size)
	{
		if (state.Delta.TryGetValue(key, out DeltaEntry entry))
		{
			if (entry.IsTombstone)
			{
				size = 0;
				return false;
			}
			size = entry.Payload!.Length;
			return true;
		}

		int index = state.Snapshot.IndexOf(key);
		if (index >= 0)
		{
			size = state.Snapshot.GetPayloadLength(index);
			return true;
		}

		size = 0;
		return false;
	}

	/// <summary>
	/// An immutable snapshot of the partition together with the bounded write-delta layered on top of it.
	/// Published as a single volatile reference so readers always observe a coherent pair.
	/// </summary>
	private sealed class State
	{
		public readonly Snapshot Snapshot;
		public readonly Dictionary<DataStorePartitionKey, DeltaEntry> Delta; // never mutated after publish
		public readonly int LogicalCount;

		public State(Snapshot snapshot, Dictionary<DataStorePartitionKey, DeltaEntry> delta, int logicalCount)
		{
			Snapshot = snapshot;
			Delta = delta;
			LogicalCount = logicalCount;
		}

		public static State CreateEmpty() => new State(Snapshot.Empty, new Dictionary<DataStorePartitionKey, DeltaEntry>(), 0);
	}

	/// <summary>A pending write held in the delta. A null payload marks a tombstone shadowing a snapshot entry.</summary>
	private readonly struct DeltaEntry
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

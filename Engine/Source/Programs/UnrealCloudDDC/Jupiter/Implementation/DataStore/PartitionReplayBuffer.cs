// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Numerics;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Runtime.Intrinsics;

namespace Jupiter.DataStore;

/// <summary>
/// Private replay construction shared by compact and block stores. Enumeration order wins; equal-size
/// replacements reuse storage. Arena capacity follows replay history, not a total-memory admission limit.
/// Borrowed payloads are copied synchronously and never retained. Dispose releases all construction storage.
/// </summary>
internal sealed class PartitionReplayBuffer : IDisposable
{
	/// <summary>Resolves replay order without keeping one managed payload array alive per key.</summary>
	internal const int MaxReplayRecords = (1 << 30) - (1 << 27);
	private FlatReplayTable? _resolved;
	private readonly int _maxReplayRecords;
	private readonly PayloadBuffer _payloads;

	public PartitionReplayBuffer(int chunkShift) : this(chunkShift, MaxReplayRecords)
	{
	}

	internal PartitionReplayBuffer(int chunkShift, int maxReplayRecords)
	{
		if (chunkShift < 1 || chunkShift > 30)
		{
			throw new ArgumentOutOfRangeException(nameof(chunkShift));
		}
		if (maxReplayRecords < 1 || maxReplayRecords > MaxReplayRecords)
		{
			throw new ArgumentOutOfRangeException(nameof(maxReplayRecords));
		}
		_maxReplayRecords = maxReplayRecords;
		_resolved = new FlatReplayTable(maxReplayRecords);
		_payloads = new PayloadBuffer(chunkShift);
	}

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
					_resolved = new FlatReplayTable(_maxReplayRecords);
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

	public KeyValuePair<DataStorePartitionKey, PackedEntry>[] TakeEntries(int maxRecords = int.MaxValue)
	{
		if (_resolved!.Count > maxRecords)
		{
			throw new PartitionCapacityException($"Replay output exceeds the supported partition limit of {maxRecords} records.");
		}
		KeyValuePair<DataStorePartitionKey, PackedEntry>[] entries = new KeyValuePair<DataStorePartitionKey, PackedEntry>[_resolved!.Count];
		_resolved.CopyTo(entries, 0);
		_resolved = null;
		_payloads.DiscardFreeList();
		return entries;
	}

	public void CopyTo(long offset, int length, byte[][] destination, int chunkShift, long destinationOffset)
		=> _payloads.CopyTo(offset, length, destination, chunkShift, destinationOffset);

	public void CopyTo(long offset, Span<byte> destination) => _payloads.CopyTo(offset, destination);

	public void Dispose()
	{
		_resolved = null;
		_payloads.Reset();
	}
	internal readonly record struct PackedEntry(long Offset, long Ticks, int Length, bool Finalized);

	/// <summary>
	/// Replay-only flat table with sixteen control bytes per probe group. Occupied controls contain a seven-bit
	/// hash fingerprint; their high bit is clear, distinguishing them from empty slots and tombstones.
	/// Payloads remain in the builder's arena, so growth moves only keys and metadata.
	/// </summary>
	private sealed class FlatReplayTable(int maxRecords)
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
				throw new PartitionCapacityException("Too many simultaneous live keys for a flat replay table.");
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
			if (Count >= maxRecords)
			{
				throw new PartitionCapacityException($"Replay working set has reached its {maxRecords} live key limit.");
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
			long required = ((end - 1) >> _chunkShift) + 1;
			if (required > Array.MaxLength)
			{
				throw new InvalidOperationException("Too many replay payload chunks.");
			}
			int chunkCount = checked((int)required);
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

		public void CopyTo(long offset, Span<byte> destination)
		{
			while (!destination.IsEmpty)
			{
				int within = (int)(offset & ((1L << _chunkShift) - 1));
				byte[] chunk = _chunks[checked((int)(offset >> _chunkShift))];
				int take = Math.Min(destination.Length, chunk.Length - within);
				chunk.AsSpan(within, take).CopyTo(destination);
				offset = checked(offset + take);
				destination = destination[take..];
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
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Threading;

namespace Jupiter.DataStore;

/// <summary>
/// Private disk-replay resolver. Entry pages stay in place during hash-table growth, and deleted slots
/// are reused. Entry and bucket pages stay below the large-object threshold; page directories still
/// grow with the peak live set. The owner supplies exclusive access.
/// Cached headers add headerLength bytes per allocated slot; their 1024-slot pages stay below
/// the large-object threshold for header lengths up to 82 bytes.
/// </summary>
internal sealed class PartitionReplayIndex(int headerLength = 0)
{
	private const int EntryShift = 10;
	private const int EntryPageSize = 1 << EntryShift;
	private const int BucketShift = 14;
	private const int BucketPageSize = 1 << BucketShift;
	private readonly List<Entry[]> _entries = new();
	private readonly List<int[]> _buckets = new();
	private readonly List<byte[]> _headers = new();
	private uint _bucketCount;
	private int _used;
	private int _free;
	public int Count { get; private set; }

	private struct Entry
	{
		public DataStorePartitionKey Key;
		public PartitionSpoolEntry Value;
		public uint Hash;
		// Live links are one-based, with zero ending a chain. Free links are complemented.
		public int Next;
	}

	private ref Entry At(int index) => ref _entries[index >> EntryShift][index & (EntryPageSize - 1)];
	private ref int Bucket(uint hash)
	{
		uint index = hash & (_bucketCount - 1);
		return ref _buckets[(int)(index >> BucketShift)][(int)(index & (BucketPageSize - 1))];
	}

	public bool TryGetValue(DataStorePartitionKey key, Span<byte> header, out PartitionSpoolEntry value)
	{
		if (_bucketCount != 0)
		{
			uint hash = unchecked((uint)key.GetHashCode());
			for (int index = Bucket(hash) - 1; index >= 0; index = At(index).Next - 1)
			{
				ref Entry entry = ref At(index);
				if (entry.Hash == hash && entry.Key.Equals(key))
				{
					value = entry.Value;
					HeaderAt(index)[..Math.Min(headerLength, value.Length)].CopyTo(header);
					return true;
				}
			}
		}
		value = default;
		return false;
	}

	private Span<byte> HeaderAt(int index) => headerLength == 0 ? Span<byte>.Empty
		: _headers[index >> EntryShift].AsSpan((index & (EntryPageSize - 1)) * headerLength, headerLength);

	/// <summary>Stores the last replayed metadata and returns the previous value, or default for a new key.</summary>
	public PartitionSpoolEntry Set(DataStorePartitionKey key, PartitionSpoolEntry value, ReadOnlySpan<byte> header = default)
	{
		if (_bucketCount == 0)
		{
			Grow();
		}
		uint hash = unchecked((uint)key.GetHashCode());
		for (int index = Bucket(hash) - 1; index >= 0; index = At(index).Next - 1)
		{
			ref Entry entry = ref At(index);
			if (entry.Hash == hash && entry.Key.Equals(key))
			{
				PartitionSpoolEntry previous = entry.Value;
				entry.Value = value;
				header.CopyTo(HeaderAt(index));
				return previous;
			}
		}
		if (Count == int.MaxValue)
		{
			throw new PartitionCapacityException("Disk replay has reached its native live record limit.");
		}
		if ((uint)Count == _bucketCount)
		{
			Grow();
		}
		int slot;
		if (_free != 0)
		{
			slot = _free - 1;
			_free = ~At(slot).Next;
		}
		else
		{
			slot = _used;
			if ((slot & (EntryPageSize - 1)) == 0)
			{
				_entries.Add(new Entry[EntryPageSize]);
				if (headerLength != 0)
				{
					_headers.Add(new byte[EntryPageSize * headerLength]);
				}
			}
			_used++;
		}
		ref int bucket = ref Bucket(hash);
		At(slot) = new Entry { Key = key, Value = value, Hash = hash, Next = bucket };
		header.CopyTo(HeaderAt(slot));
		bucket = slot + 1;
		Count++;
		return default;
	}

	public bool Remove(DataStorePartitionKey key, out PartitionSpoolEntry value)
	{
		if (_bucketCount != 0)
		{
			uint hash = unchecked((uint)key.GetHashCode());
			ref int bucket = ref Bucket(hash);
			int previous = -1;
			for (int index = bucket - 1; index >= 0; index = At(index).Next - 1)
			{
				ref Entry entry = ref At(index);
				if (entry.Hash == hash && entry.Key.Equals(key))
				{
					if (previous < 0)
					{
						bucket = entry.Next;
					}
					else
					{
						At(previous).Next = entry.Next;
					}
					value = entry.Value;
					entry = new Entry { Next = ~_free };
					_free = index + 1;
					Count--;
					return true;
				}
				previous = index;
			}
		}
		value = default;
		return false;
	}

	private void Grow()
	{
		uint capacity = _bucketCount == 0 ? EntryPageSize : checked(_bucketCount * 2);
		if (capacity <= BucketPageSize)
		{
			int[] page = new int[capacity];
			_buckets.Clear();
			_buckets.Add(page);
		}
		else
		{
			int pages = (int)(capacity >> BucketShift);
			while (_buckets.Count < pages)
			{
				_buckets.Add(new int[BucketPageSize]);
			}
			foreach (int[] page in _buckets)
			{
				Array.Clear(page);
			}
		}
		_bucketCount = capacity;
		for (int index = 0; index < _used; index++)
		{
			ref Entry entry = ref At(index);
			if (entry.Next >= 0)
			{
				ref int bucket = ref Bucket(entry.Hash);
				entry.Next = bucket;
				bucket = index + 1;
			}
		}
	}

	/// <summary>Consumes the resolver, releasing its pages before the caller sorts and packs the survivors.</summary>
	public PartitionBuildArray<KeyValuePair<DataStorePartitionKey, PartitionSpoolEntry>> TakeEntries(CancellationToken token)
	{
		token.ThrowIfCancellationRequested();
		PartitionBuildArray<KeyValuePair<DataStorePartitionKey, PartitionSpoolEntry>> result = new(Count, token);
		int output = 0;
		for (int page = 0; page < _entries.Count; page++)
		{
			token.ThrowIfCancellationRequested();
			int count = Math.Min(EntryPageSize, _used - page * EntryPageSize);
			for (int slot = 0; slot < count; slot++)
			{
				ref Entry entry = ref _entries[page][slot];
				if (entry.Next >= 0)
				{
					result[output++] = new(entry.Key, entry.Value);
				}
			}
		}
		_headers.Clear();
		_headers.TrimExcess();
		_entries.Clear();
		_entries.TrimExcess();
		_buckets.Clear();
		_buckets.TrimExcess();
		_bucketCount = 0;
		_used = 0;
		_free = 0;
		Count = 0;
		return result;
	}
}

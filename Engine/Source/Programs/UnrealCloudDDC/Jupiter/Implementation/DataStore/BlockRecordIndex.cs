// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Threading;
using Location = Jupiter.DataStore.BlockPartitionStore.Location;

namespace Jupiter.DataStore;

/// <summary>
/// A mutable ordered directory with pointer-free leaf pages. Growth copies at most one 256-entry page per
/// level, never an array proportional to the partition. The owner supplies synchronization.
/// </summary>
internal sealed class BlockRecordIndex
{
	// One aligned 32-byte representation, including all key and location bits.
	internal readonly record struct Entry(ulong Prefix, ulong Middle, long BlockId, uint Suffix, int Row)
	{
		public Entry(DataStorePartitionKey key, Location value) : this(key.Prefix, key.Middle, value.BlockId, key.Suffix, value.Row)
		{
		}

		public DataStorePartitionKey Key => new(Prefix, Middle, Suffix);
		public Location Value => new(BlockId, Row);
	}

	internal const int PageSize = 256;
	private const int Fanout = 32;
	private Node _root;
	private readonly int _maxRecords;
	public int Count { get; private set; }
	public long Capacity { get; private set; } = PageSize;

	internal BlockRecordIndex() : this(int.MaxValue)
	{
	}

	internal BlockRecordIndex(int maxRecords)
	{
		ArgumentOutOfRangeException.ThrowIfNegative(maxRecords);
		_maxRecords = maxRecords;
		_root = new();
	}

	/// <summary>Constructs dense leaf pages and branch levels from strictly increasing, unique keys.</summary>
	internal static BlockRecordIndex FromSorted(ReadOnlySpan<Entry> entries, int maxRecords = int.MaxValue, CancellationToken token = default)
	{
		ArgumentOutOfRangeException.ThrowIfNegative(maxRecords);
		if (entries.Length > maxRecords)
		{
			throw new PartitionCapacityException($"Block index exceeds its {maxRecords} record limit.");
		}
		if (entries.IsEmpty)
		{
			return new(maxRecords);
		}
		int leafCount = ((entries.Length - 1) / PageSize) + 1;
		Node[] level = new Node[leafCount];
		for (int page = 0, offset = 0; page < leafCount; page++)
		{
			token.ThrowIfCancellationRequested();
			int count = Math.Min(PageSize, entries.Length - offset);
			for (int i = offset; i < offset + count; i++)
			{
				if (i > 0 && entries[i - 1].Key >= entries[i].Key)
				{
					throw new ArgumentException("Bulk index keys must be strictly increasing.", nameof(entries));
				}
			}
			Node leaf = new() { Count = count };
			entries.Slice(offset, count).CopyTo(leaf.Entries);
			level[page] = leaf;
			offset += count;
		}
		return CompleteSorted(level, entries.Length, maxRecords, token);
	}

	/// <summary>Writes directly into final leaf pages at known sorted positions, then transfers ownership on Build.</summary>
	internal sealed class SortedBuilder
	{
		private Node[]? _leaves;
		private readonly int _count;
		private readonly int _maxRecords;

		public SortedBuilder(int count, int maxRecords, CancellationToken token = default)
		{
			ArgumentOutOfRangeException.ThrowIfNegative(count);
			ArgumentOutOfRangeException.ThrowIfNegative(maxRecords);
			if (count > maxRecords)
			{
				throw new PartitionCapacityException($"Block index exceeds its {maxRecords} record limit.");
			}
			token.ThrowIfCancellationRequested();
			_count = count;
			_maxRecords = maxRecords;
			_leaves = new Node[count == 0 ? 0 : ((count - 1) / PageSize) + 1];
			for (int page = 0; page < _leaves.Length; page++)
			{
				token.ThrowIfCancellationRequested();
				_leaves[page] = new() { Count = Math.Min(PageSize, count - page * PageSize) };
			}
		}

		public void Set(int position, Entry entry)
		{
			if (_leaves == null)
			{
				throw new InvalidOperationException("The sorted builder has transferred its pages.");
			}
			if ((uint)position >= (uint)_count)
			{
				throw new ArgumentOutOfRangeException(nameof(position));
			}
			_leaves[position / PageSize].Entries[position % PageSize] = entry;
		}

		/// <summary>All positions must contain strictly increasing, unique keys before ownership is transferred.</summary>
		public BlockRecordIndex Build(CancellationToken token = default)
		{
			Node[] leaves = _leaves ?? throw new InvalidOperationException("The sorted builder has transferred its pages.");
			token.ThrowIfCancellationRequested();
			DataStorePartitionKey previous = default;
			bool first = true;
			foreach (Node leaf in leaves)
			{
				token.ThrowIfCancellationRequested();
				for (int i = 0; i < leaf.Count; i++)
				{
					DataStorePartitionKey key = leaf.Entries[i].Key;
					if (!first && previous >= key)
					{
						throw new ArgumentException("Bulk index keys must be strictly increasing.");
					}
					previous = key;
					first = false;
				}
			}
			BlockRecordIndex result = CompleteSorted(leaves, _count, _maxRecords, token);
			_leaves = null;
			return result;
		}
	}

	private static BlockRecordIndex CompleteSorted(Node[] level, int count, int maxRecords, CancellationToken token)
	{
		BlockRecordIndex index = new(maxRecords);
		if (count == 0)
		{
			return index;
		}
		int leafCount = level.Length;
		while (level.Length > 1)
		{
			token.ThrowIfCancellationRequested();
			Node[] parents = new Node[((level.Length - 1) / Fanout) + 1];
			for (int i = 0; i < parents.Length; i++)
			{
				int children = Math.Min(Fanout, level.Length - i * Fanout);
				Node parent = new(branch: true) { Count = children };
				Array.Copy(level, i * Fanout, parent.Children!, 0, children);
				parents[i] = parent;
			}
			level = parents;
		}
		index._root = level[0];
		index.Count = count;
		index.Capacity = (long)leafCount * PageSize;
		return index;
	}

	private sealed class Node
	{
		public readonly Entry[] Entries;
		public readonly Node?[]? Children;
		public int Count;
		public Node(bool branch = false)
		{
			if (branch)
			{
				Children = new Node?[Fanout];
				Entries = Array.Empty<Entry>();
			}
			else
			{
				Entries = new Entry[PageSize];
			}
		}
		public bool Full => Count == (Children == null ? PageSize : Fanout);
		public bool Empty => Count == 0 || (Children != null && Children[0]!.Empty);
		public DataStorePartitionKey First => Children == null ? Entries[0].Key : Children![0]!.First;
		public DataStorePartitionKey Last => Children == null ? Entries[Count - 1].Key : Children![Count - 1]!.Last;
	}

	private static int Find(Node leaf, DataStorePartitionKey key)
	{
		Entry[] entries = leaf.Entries;
		int count = leaf.Count;
		int low = 0, high = count - 1;
		while (low <= high)
		{
			int mid = low + ((high - low) >> 1);
			int comparison = entries[mid].Key.CompareTo(key);
			if (comparison == 0)
			{
				return mid;
			}
			if (comparison < 0)
			{
				low = mid + 1;
			}
			else
			{
				high = mid - 1;
			}
		}
		return ~low;
	}

	private static int Child(Node node, DataStorePartitionKey key)
	{
		int low = 1, high = node.Count - 1;
		while (low <= high)
		{
			int mid = low + ((high - low) >> 1);
			if (node.Children![mid]!.First <= key)
			{
				low = mid + 1;
			}
			else
			{
				high = mid - 1;
			}
		}
		return low - 1;
	}

	private Node Leaf(DataStorePartitionKey key)
	{
		Node node = _root;
		while (node.Children != null)
		{
			node = node.Children[Child(node, key)]!;
		}
		return node;
	}

	public bool TryGetValue(DataStorePartitionKey key, out Location value)
	{
		Node leaf = Leaf(key);
		int position = Find(leaf, key);
		value = position >= 0 ? leaf.Entries[position].Value : default;
		return position >= 0;
	}

	public void Set(DataStorePartitionKey key, Location value)
	{
		Node leaf = Leaf(key);
		int position = Find(leaf, key);
		if (position >= 0)
		{
			leaf.Entries[position] = new Entry(key, value);
			return;
		}
		// Check after the update lookup, but before any split or mutation (including Count overflow).
		if (Count >= _maxRecords)
		{
			throw new PartitionCapacityException($"Block index has reached its {_maxRecords} record limit.");
		}
		// Split before descending. Allocation failure can leave a different tree shape but cannot lose keys.
		if (_root.Full)
		{
			Node root = new(branch: true) { Count = 1 };
			root.Children![0] = _root;
			Split(root, 0);
			_root = root;
		}
		Node node = _root;
		while (node.Children != null)
		{
			int child = Child(node, key);
			if (node.Children[child]!.Full)
			{
				Split(node, child);
				if (key >= node.Children[child + 1]!.First)
				{
					child++;
				}
			}
			node = node.Children[child]!;
		}
		position = ~Find(node, key);
		Array.Copy(node.Entries, position, node.Entries, position + 1, node.Count - position);
		node.Entries[position] = new Entry(key, value);
		node.Count++;
		Count++;
	}

	private void Split(Node parent, int position)
	{
		Node left = parent.Children![position]!;
		Node right = new(branch: left.Children != null);
		int half = left.Count / 2;
		right.Count = left.Count - half;
		if (left.Children == null)
		{
			Array.Copy(left.Entries, half, right.Entries, 0, right.Count);
			Array.Clear(left.Entries, half, right.Count);
			Capacity += PageSize;
		}
		else
		{
			Array.Copy(left.Children!, half, right.Children!, 0, right.Count);
			Array.Clear(left.Children!, half, right.Count);
		}
		left.Count = half;
		Array.Copy(parent.Children, position + 1, parent.Children, position + 2, parent.Count - position - 1);
		parent.Children[position + 1] = right;
		parent.Count++;
	}

	public bool Remove(DataStorePartitionKey key)
	{
		if (!Remove(_root, key))
		{
			return false;
		}
		Count--;
		while (_root.Children != null && _root.Count == 1)
		{
			_root = _root.Children[0]!;
		}
		return true;
	}

	private bool Remove(Node node, DataStorePartitionKey key)
	{
		if (node.Children == null)
		{
			int position = Find(node, key);
			if (position < 0)
			{
				return false;
			}
			Array.Copy(node.Entries, position + 1, node.Entries, position, node.Count - position - 1);
			node.Entries[--node.Count] = default;
			return true;
		}
		int child = Child(node, key);
		if (!Remove(node.Children![child]!, key))
		{
			return false;
		}
		if (node.Children[child]!.Empty && node.Count > 1)
		{
			// An empty subtree contains one empty leaf (ancestors with one child collapse at the root).
			Capacity -= PageSize;
			Array.Copy(node.Children, child + 1, node.Children, child, node.Count - child - 1);
			node.Children[--node.Count] = null;
			return true;
		}
		// Coalesce siblings after deletion, so a long delete/reinsert history does not strand index pages.
		int leftIndex = Math.Max(0, child - 1);
		if (leftIndex + 1 < node.Count)
		{
			Node left = node.Children[leftIndex]!;
			Node right = node.Children[leftIndex + 1]!;
			if (left.Count + right.Count <= (left.Children == null ? PageSize : Fanout))
			{
				if (left.Children == null)
				{
					Array.Copy(right.Entries, 0, left.Entries, left.Count, right.Count);
					Capacity -= PageSize;
				}
				else
				{
					Array.Copy(right.Children!, 0, left.Children!, left.Count, right.Count);
				}
				left.Count += right.Count;
				Array.Copy(node.Children, leftIndex + 2, node.Children, leftIndex + 1, node.Count - leftIndex - 2);
				node.Children[--node.Count] = null;
			}
		}
		return true;
	}

	/// <summary>Copies a bounded, ordered batch strictly after the cursor; a concurrent caller never pins pages.</summary>
	public int CopyNext(DataStorePartitionKey? after, Span<Entry> destination) => CopyNext(_root, after, destination);

	private static int CopyNext(Node node, DataStorePartitionKey? after, Span<Entry> destination)
	{
		if (node.Count == 0 || destination.IsEmpty || (after.HasValue && node.Last <= after.Value))
		{
			return 0;
		}
		if (node.Children == null)
		{
			int start = 0;
			if (after.HasValue)
			{
				int position = Find(node, after.Value);
				start = position >= 0 ? position + 1 : ~position;
			}
			int count = Math.Min(destination.Length, node.Count - start);
			node.Entries.AsSpan(start, count).CopyTo(destination);
			return count;
		}
		int copied = 0;
		for (int i = after.HasValue ? Child(node, after.Value) : 0; i < node.Count && copied < destination.Length; i++)
		{
			copied += CopyNext(node.Children![i]!, after, destination[copied..]);
		}
		return copied;
	}
}

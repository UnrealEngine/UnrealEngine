// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections;
using System.Collections.Generic;
using System.Numerics;
using System.Runtime.CompilerServices;
using System.Threading;

namespace Jupiter.DataStore;

/// <summary>
/// Fixed-length, privately owned construction storage with at most 64 KiB of data per page.
/// Sorting works in place across pages; only the page-reference directory scales as one array.
/// </summary>
internal sealed class PartitionBuildArray<T> : IEnumerable<T> where T : unmanaged
{
	private static readonly int s_shift = BitOperations.Log2((uint)Math.Max(1, 65536 / Unsafe.SizeOf<T>()));
	private static readonly int s_pageSize = 1 << s_shift;
	private readonly T[][] _pages;
	public int Length { get; }

	public PartitionBuildArray(int length, CancellationToken token = default)
	{
		ArgumentOutOfRangeException.ThrowIfNegative(length);
		if (Unsafe.SizeOf<T>() > 65536)
		{
			throw new ArgumentException("Construction elements must fit within a 64 KiB page.");
		}
		token.ThrowIfCancellationRequested();
		Length = length;
		_pages = new T[length == 0 ? 0 : ((length - 1) >> s_shift) + 1][];
		for (int page = 0; page < _pages.Length; page++)
		{
			token.ThrowIfCancellationRequested();
			_pages[page] = new T[Math.Min(s_pageSize, length - (page << s_shift))];
		}
	}

	public ref T this[int index]
	{
		get
		{
			if ((uint)index >= (uint)Length)
			{
				throw new ArgumentOutOfRangeException(nameof(index));
			}
			return ref At(index);
		}
	}

	[MethodImpl(MethodImplOptions.AggressiveInlining)]
	private ref T At(int index) => ref _pages[index >> s_shift][index & (s_pageSize - 1)];

	/// <summary>Introspective sort with bounded recursion and a heap-sort fallback; cancellation may leave partial ordering.</summary>
	public void Sort(Comparison<T> comparison, CancellationToken token = default)
	{
		ArgumentNullException.ThrowIfNull(comparison);
		token.ThrowIfCancellationRequested();
		if (Length > 1)
		{
			SortRange(0, Length - 1, 2 * (BitOperations.Log2((uint)Length) + 1), comparison, token);
		}
	}

	private void SortRange(int low, int high, int depth, Comparison<T> comparison, CancellationToken token)
	{
		while (high > low)
		{
			token.ThrowIfCancellationRequested();
			int page = low >> s_shift;
			if (page == high >> s_shift)
			{
				// Once a range is contiguous, use the runtime sorter without repeated page lookups.
				_pages[page].AsSpan(low & (s_pageSize - 1), high - low + 1).Sort(comparison);
				token.ThrowIfCancellationRequested();
				return;
			}
			if (high - low < 16)
			{
				for (int i = low + 1; i <= high; i++)
				{
					T value = At(i);
					int j = i - 1;
					while (j >= low && comparison(value, At(j)) < 0)
					{
						At(j + 1) = At(j);
						j--;
					}
					At(j + 1) = value;
				}
				return;
			}
			if (depth-- == 0)
			{
				HeapSort(low, high, comparison, token);
				return;
			}
			int middle = low + ((high - low) >> 1);
			SwapIfGreater(low, middle, comparison);
			SwapIfGreater(low, high, comparison);
			SwapIfGreater(middle, high, comparison);
			T pivot = At(middle);
			Swap(middle, high - 1);
			int left = low, right = high - 1;
			while (true)
			{
				while (comparison(At(++left), pivot) < 0)
				{
					if ((left & 1023) == 0)
					{
						token.ThrowIfCancellationRequested();
					}
				}
				while (comparison(pivot, At(--right)) < 0)
				{
					if ((right & 1023) == 0)
					{
						token.ThrowIfCancellationRequested();
					}
				}
				if (left >= right)
				{
					break;
				}
				Swap(left, right);
				if ((left & 1023) == 0)
				{
					token.ThrowIfCancellationRequested();
				}
			}
			Swap(left, high - 1);
			SortRange(left + 1, high, depth, comparison, token);
			high = left - 1;
		}
	}

	private void SwapIfGreater(int left, int right, Comparison<T> comparison)
	{
		if (comparison(At(left), At(right)) > 0)
		{
			Swap(left, right);
		}
	}

	private void Swap(int left, int right)
	{
		T value = At(left);
		At(left) = At(right);
		At(right) = value;
	}

	private void HeapSort(int low, int high, Comparison<T> comparison, CancellationToken token)
	{
		int count = high - low + 1;
		for (int i = count / 2; i >= 1; i--)
		{
			if ((i & 1023) == 0)
			{
				token.ThrowIfCancellationRequested();
			}
			DownHeap(i, count, low, comparison);
		}
		for (int i = count; i > 1; i--)
		{
			if ((i & 1023) == 0)
			{
				token.ThrowIfCancellationRequested();
			}
			Swap(low, low + i - 1);
			DownHeap(1, i - 1, low, comparison);
		}
	}

	private void DownHeap(int index, int count, int low, Comparison<T> comparison)
	{
		T value = At(low + index - 1);
		while (index <= count / 2)
		{
			int child = 2 * index;
			if (child < count && comparison(At(low + child - 1), At(low + child)) < 0)
			{
				child++;
			}
			if (comparison(value, At(low + child - 1)) >= 0)
			{
				break;
			}
			At(low + index - 1) = At(low + child - 1);
			index = child;
		}
		At(low + index - 1) = value;
	}

	public IEnumerator<T> GetEnumerator()
	{
		foreach (T[] page in _pages)
		{
			foreach (T value in page)
			{
				yield return value;
			}
		}
	}
	IEnumerator IEnumerable.GetEnumerator() => GetEnumerator();
}

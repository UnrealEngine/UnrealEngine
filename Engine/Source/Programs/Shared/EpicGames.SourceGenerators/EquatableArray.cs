// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections;

namespace EpicGames.SourceGenerators;

/// <summary>
/// A <see cref="System.Collections.Immutable.ImmutableArray{T}"/>-like wrapper that implements value
/// equality, so models containing it stay cacheable in the incremental pipeline.
/// </summary>
internal readonly struct EquatableArray<T>(T[] items) : IEquatable<EquatableArray<T>>, IReadOnlyList<T>
	where T : IEquatable<T>
{
	public int Count => _items?.Length ?? 0;

	public T this[int index] => _items[index];

	public bool Equals(EquatableArray<T> other) => (_items ?? []).SequenceEqual(other._items ?? []);

	public override bool Equals(object? obj) => obj is EquatableArray<T> other && Equals(other);

	public override int GetHashCode()
	{
		// Order-sensitive hash, routed through EqualityComparer<T>.Default to stay consistent with Equals.
		unchecked
		{
			int hash = 17;
			for (int idx = 0; idx < Count; idx++)
			{
				hash = (hash * 31) + EqualityComparer<T>.Default.GetHashCode(_items[idx]);
			}
			return hash;
		}
	}

	public IEnumerator<T> GetEnumerator()
	{
		for (int idx = 0; idx < Count; idx++)
		{
			yield return _items[idx];
		}
	}

	IEnumerator IEnumerable.GetEnumerator() => GetEnumerator();

	private readonly T[] _items = items;
}

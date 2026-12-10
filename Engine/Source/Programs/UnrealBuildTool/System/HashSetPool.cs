// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core.Pools;
using Microsoft.Extensions.ObjectPool;

namespace UnrealBuildTool;

// Usage:
//
// using var rented = HashSetPool<string>.Rent(estimate);
// var hashSet = rented.Value;
//
// use hashSet...

internal static class HashSetPool<T>
{
	private static readonly ObjectPool<HashSet<T>> s_shared = new DefaultObjectPool<HashSet<T>>(new Policy(), maximumRetained: 256);

	private sealed class Policy : PooledObjectPolicy<HashSet<T>>
	{
		public override HashSet<T> Create() => new(capacity: 256); // <- set a good default

		public override bool Return(HashSet<T> obj)
		{
			obj.Clear();
			return true;
		}
	}

	public static ObjectPooled<HashSet<T>> Rent(int ensureCapacity = 0)
	{
		ObjectPooled<HashSet<T>> set = s_shared.UsingRented();
		if (ensureCapacity > 0)
		{
			set.Value.EnsureCapacity(ensureCapacity);
		}
		return set;
	}
}

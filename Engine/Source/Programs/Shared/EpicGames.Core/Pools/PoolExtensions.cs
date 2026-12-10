// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Buffers;
using Microsoft.Extensions.ObjectPool;

namespace EpicGames.Core.Pools;

/// <summary>
/// Convenience methods for different kinds of pools.
/// </summary>
public static class PoolExtensions
{
	/// <summary>
	/// Get a pooled array in a disposable wrapper.
	/// </summary>
	public static ArrayPooled<T> UsingRented<T>(this ArrayPool<T> self, int minimumLength)
		=> new(self, self.Rent(minimumLength));

	/// <summary>
	/// Get a pooled object in a disposable wrapper.
	/// </summary>
	public static ObjectPooled<T> UsingRented<T>(this ObjectPool<T> self) where T : class
		=> new(self, self.Get());
}

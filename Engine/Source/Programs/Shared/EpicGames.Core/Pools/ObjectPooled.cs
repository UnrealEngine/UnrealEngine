// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using Microsoft.Extensions.ObjectPool;

namespace EpicGames.Core.Pools;

/// <summary>
/// Disposable wrapper around an object pooled resource to allow it to be returned on dispose.
/// </summary>
public ref struct ObjectPooled<T>(ObjectPool<T> pool, T value) : IDisposable
	where T : class
{
	/// <summary>
	/// The pooled value.
	/// </summary>
	public T Value { get; } = value;

	/// <summary>
	/// Return the value to the pool.
	/// </summary>
	public readonly void Dispose() => pool?.Return(Value);

	/// <summary>
	/// Implicit conversion to the pooled type.
	/// </summary>
	public static implicit operator T(ObjectPooled<T> pooled) => pooled.Value;
}
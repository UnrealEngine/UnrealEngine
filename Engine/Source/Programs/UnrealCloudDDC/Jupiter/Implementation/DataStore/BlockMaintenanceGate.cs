// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Threading;

namespace Jupiter.DataStore;

/// <summary>Nonblocking maintenance exclusion that can be held across asynchronous file operations.</summary>
internal sealed class BlockMaintenanceGate
{
	private int _entered;
	internal bool TryEnter() => Interlocked.CompareExchange(ref _entered, 1, 0) == 0;
	internal void Exit() => Volatile.Write(ref _entered, 0);
}

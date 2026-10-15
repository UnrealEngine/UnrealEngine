// Copyright Epic Games, Inc. All Rights Reserved.

using System.Threading;

namespace Jupiter.DataStore;

/// <summary>Nonblocking maintenance exclusion that can be held across asynchronous file operations.</summary>
internal sealed class BlockMaintenanceGate
{
	private int _entered;
	internal bool TryEnter() => Interlocked.CompareExchange(ref _entered, 1, 0) == 0;
	internal void Exit() => Volatile.Write(ref _entered, 0);
}

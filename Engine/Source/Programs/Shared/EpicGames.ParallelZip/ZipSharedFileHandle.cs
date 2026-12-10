// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Threading;
using Microsoft.Win32.SafeHandles;

namespace EpicGames.ParallelZip;

/// <summary>
/// A file handle shared by every block of one entry. Blocks are compressed on whichever worker picks them up, so no one
/// worker can own the handle; the last one to finish with it closes it.
/// </summary>
/// <param name="handle">Handle to the entry's file</param>
/// <param name="chunkCount">Number of blocks that will read from it</param>
internal sealed class ZipSharedFileHandle(SafeFileHandle handle, int chunkCount)
{
	/// <summary>
	/// Handle to the entry's file.
	/// </summary>
	public SafeFileHandle Handle { get; } = handle;

	/// <summary>
	/// Drops one reference, closing the handle once every block has been accounted for.
	/// </summary>
	public void Release()
	{
		if (Interlocked.Decrement(ref _remaining) == 0)
		{
			Handle.Dispose();
		}
	}

	private int _remaining = chunkCount;
}

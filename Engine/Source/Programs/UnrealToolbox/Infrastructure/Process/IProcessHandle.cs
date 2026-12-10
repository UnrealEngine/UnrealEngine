// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox;

/// <summary>
/// Handle for a process awaited for an exit code. Disposing a contained launch kills its process tree.
/// </summary>
public interface IAwaitableProcessHandle : IAsyncDisposable
{
	/// <summary>
	/// Waits for the process to exit and returns its exit code. Before this completes, all output has been
	/// delivered to the attached output block (the runner's read/pump is joined first), so a caller that
	/// has observed the exit code has observed all output. A non-zero exit code is a result, not an
	/// exception. Honors <paramref name="ct"/>; disposing the handle while a wait is outstanding completes
	/// the wait as cancelled rather than throwing <see cref="ObjectDisposedException"/> or hanging.
	/// </summary>
	Task<int> WaitForExitAsync(CancellationToken ct);
}

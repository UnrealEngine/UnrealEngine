// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealToolbox;

/// <summary>
/// Runs external processes through launch blocks. The interface exposes no platform-specific concepts;
/// it is the cross-platform seam for process execution.
/// </summary>
public interface IProcessRunner
{
	/// <summary>
	/// Starts a fire-and-forget process from the given launch block.
	/// </summary>
	/// <remarks>
	/// <see cref="ProcessNotFoundException"/> applies when a <see cref="ContainedLaunch"/>'s OS start failure
	/// reports a missing executable. Every other block reports any start failure — including a missing executable
	/// and a shell-open whose target has no available OS handler — as <see cref="ProcessStartException"/>.
	/// </remarks>
	/// <exception cref="ProcessNotFoundException">The OS reports that a <see cref="ContainedLaunch"/>'s executable was not found.</exception>
	/// <exception cref="ProcessStartException">An OS-level failure prevented the process from starting (including a missing executable, or a shell-open with no available handler).</exception>
	void Start(ILaunchBlock launch);

	/// <summary>
	/// Starts a process from an awaitable launch block, returning an <see cref="IAwaitableProcessHandle"/>
	/// whose <see cref="IAwaitableProcessHandle.WaitForExitAsync"/> yields the exit code. Start failures
	/// throw the same exceptions as <see cref="Start(ILaunchBlock)"/>.
	/// </summary>
	/// <exception cref="OperationCanceledException">The user declined an <see cref="ElevatedLaunch"/> UAC prompt.</exception>
	IAwaitableProcessHandle Start(IAwaitableLaunchBlock launch);
}

/// <summary>Base type for process start failures.</summary>
public class ProcessStartException : Exception
{
	/// <summary>Creates a process-start exception.</summary>
	/// <param name="message">The error message.</param>
	public ProcessStartException(string message) : base(message) { }

	/// <summary>Creates a process-start exception with an inner exception.</summary>
	/// <param name="message">The error message.</param>
	/// <param name="inner">The underlying start failure.</param>
	public ProcessStartException(string message, Exception inner) : base(message, inner) { }
}

/// <summary>The executable does not exist at the specified path.</summary>
public sealed class ProcessNotFoundException : ProcessStartException
{
	/// <summary>The executable path that was not found.</summary>
	public string Executable { get; }

	/// <summary>Creates an exception for a missing executable.</summary>
	/// <param name="executable">The executable path that was not found.</param>
	public ProcessNotFoundException(string executable)
		: base($"Executable not found: {executable}") => Executable = executable;

	/// <summary>Creates an exception for a missing executable with the underlying OS failure.</summary>
	/// <param name="executable">The executable path that was not found.</param>
	/// <param name="inner">The underlying start failure.</param>
	public ProcessNotFoundException(string executable, Exception inner)
		: base($"Executable not found: {executable}", inner) => Executable = executable;
}

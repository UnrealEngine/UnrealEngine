// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace Gauntlet
{
	/// <summary>
	/// Reads the client process's own exit code from its app instance. Whether there is one depends on the device, not on the package:
	/// a local process has one, while a device app (or a remote process) reports only the state of the command that launched or
	/// watched it.
	/// </summary>
	internal interface IProcessExitCodeSource
	{
		/// <summary>
		/// The process's exit code, or null when the instance does not report a real one
		/// </summary>
		int? GetProcessExitCode(IAppInstance Instance);
	}

	/// <summary>
	/// The default exit code source: a process this machine started (<see cref="LocalAppProcess"/>) reports its own exit code; every other
	/// instance reports none. A remote Windows instance, for example, reports 0 whenever it connected
	/// (Gauntlet.TargetDeviceRemoteWin.cs, RemoteWinAppInstance.ExitCode), which says nothing about how the process ended.
	/// Known limit: some console A-D instances also derive from LocalAppProcess and wrap a launcher process, so their code would be the
	/// launcher's. No engine verifier exists for those platforms; a run that names a project verifier for one would read it.
	/// </summary>
	internal sealed class LocalProcessExitCodeSource : IProcessExitCodeSource
	{
		/// <inheritdoc/>
		public int? GetProcessExitCode(IAppInstance Instance)
		{
			return Instance is LocalAppProcess LocalProcess ? LocalProcess.ExitCode : null;
		}
	}
}

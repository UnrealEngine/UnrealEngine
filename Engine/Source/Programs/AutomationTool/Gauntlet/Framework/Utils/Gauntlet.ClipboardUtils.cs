// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Runtime.InteropServices;
using System.Threading;
using AutomationTool;

namespace Gauntlet
{
	/// <summary>
	/// Helpers for the system clipboard.
	/// </summary>
	public static class ClipboardUtils
	{
		[DllImport("user32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		private static extern bool OpenClipboard(IntPtr hWndNewOwner);

		[DllImport("user32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		private static extern bool EmptyClipboard();

		[DllImport("user32.dll", SetLastError = true)]
		[return: MarshalAs(UnmanagedType.Bool)]
		private static extern bool CloseClipboard();

		/// <summary>
		/// Number of times to attempt to take the clipboard lock. Another process holding it is common and transient.
		/// </summary>
		private const int MaxAttempts = 5;

		/// <summary>
		/// How long to wait between attempts to take the clipboard lock.
		/// </summary>
		private static readonly TimeSpan RetryDelay = TimeSpan.FromMilliseconds(100);

		/// <summary>
		/// Clears the system clipboard if we are running on a build machine.
		/// </summary>
		/// <param name="Reason">Short description of why we are clearing, for the log.</param>
		/// <returns>True if the clipboard was cleared, false if it was skipped or could not be cleared.</returns>
		public static bool ClearOnBuildMachine(string Reason)
		{
			if (!CommandUtils.IsBuildMachine)
			{
				return false;
			}

			if (!OperatingSystem.IsWindows())
			{
				// Only Windows agents are affected today. Other platforms have no clipboard outside of a desktop session.
				return false;
			}

			for (int Attempt = 1; Attempt <= MaxAttempts; ++Attempt)
			{
				if (OpenClipboard(IntPtr.Zero))
				{
					try
					{
						if (EmptyClipboard())
						{
							Log.Verbose("Cleared the system clipboard ({0}).", Reason);
							return true;
						}

						Log.Info("Failed to empty the system clipboard ({0}): error {1}. Continuing.", Reason, Marshal.GetLastWin32Error());
						return false;
					}
					finally
					{
						CloseClipboard();
					}
				}

				if (Attempt < MaxAttempts)
				{
					Thread.Sleep(RetryDelay);
				}
			}

			// Another process is holding the clipboard. Not fatal - the worst case is the behavior we had before.
			Log.Info("Could not open the system clipboard to clear it after {0} attempts ({1}): error {2}. Continuing.",
				MaxAttempts, Reason, Marshal.GetLastWin32Error());

			return false;
		}
	}
}

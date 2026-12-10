// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace UnrealGameSyncCmd.Exceptions
{
	/// <summary>
	/// Ends the command with a particular process exit code and no further output. Program.Main returns the code
	/// as-is, so commands that report a result through the exit code (eg. a badge check) can write whatever message
	/// they want first - to stderr when stdout is carrying machine-readable output - and then throw this.
	/// </summary>
	public sealed class CommandExitException : Exception
	{
		public int Code { get; }

		public CommandExitException(int code)
			: base($"Command exited with code {code}")
		{
			Code = code;
		}
	}
}

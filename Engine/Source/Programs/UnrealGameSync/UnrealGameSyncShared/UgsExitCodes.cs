// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

namespace UnrealGameSync
{
	/// <summary>
	/// Exit codes of the command line tool (ugs) that a front end running it can act on
	/// </summary>
	public static class UgsExitCodes
	{
		/// <summary>
		/// The command succeeded
		/// </summary>
		public const int Success = 0;

		/// <summary>
		/// The command failed (the output says why)
		/// </summary>
		public const int Error = 1;

		/// <summary>
		/// The command needs a valid Lore login ('ugs lore-login' signs in)
		/// </summary>
		public const int LoreLoginRequired = 3;

		/// <summary>
		/// The command was cancelled
		/// </summary>
		public const int Cancelled = 4;
	}
}

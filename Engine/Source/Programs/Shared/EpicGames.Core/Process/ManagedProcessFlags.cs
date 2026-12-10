// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;

namespace EpicGames.Core
{
	/// <summary>
	/// Flags for the managed process
	/// </summary>
	[Flags]
	public enum ManagedProcessFlags
	{
		/// <summary>
		/// No flags 
		/// </summary>
		None = 0,

		/// <summary>
		/// Merge stdout and stderr
		/// </summary>
		MergeOutputPipes = 1,
	}
}

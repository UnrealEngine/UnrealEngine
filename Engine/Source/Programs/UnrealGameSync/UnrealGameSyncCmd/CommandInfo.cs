// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;

namespace UnrealGameSyncCmd
{
	internal class CommandInfo
	{
		public string Name { get; }
		public Type Type { get; }
		public Type? OptionsType { get; }
		public string? Usage { get; }
		public string? Brief { get; }

		/// <summary>
		/// How many positional arguments the command takes (a change, a stream, a step id, ...)
		/// </summary>
		public int MaxPositionalArguments { get; }

		/// <summary>
		/// Options the command reads itself rather than through <see cref="OptionsType"/>: flags ("-Update") or prefixes ending in '=' ("-TargetDir=")
		/// </summary>
		public string[] ExtraOptions { get; }

		/// <summary>
		/// The command passes arguments it doesn't recognize on (run gives them to the editor), so they are not rejected before it runs
		/// </summary>
		public bool ForwardsUnknownArguments { get; }

		/// <summary>
		/// Picks the exit code for an argument error from the arguments, for commands that report results through it (badges -Check)
		/// </summary>
		public Func<IReadOnlyList<string>, int>? GetArgumentErrorExitCode { get; }

		public CommandInfo(string name, Type type, Type? optionsType, string? usage, string? brief, int maxPositionalArguments = 0, string[]? extraOptions = null, bool forwardsUnknownArguments = false, Func<IReadOnlyList<string>, int>? getArgumentErrorExitCode = null)
		{
			Name = name;
			Type = type;
			OptionsType = optionsType;
			Usage = usage;
			Brief = brief;
			MaxPositionalArguments = maxPositionalArguments;
			ExtraOptions = extraOptions ?? [];
			ForwardsUnknownArguments = forwardsUnknownArguments;
			GetArgumentErrorExitCode = getArgumentErrorExitCode;
		}
	}
}

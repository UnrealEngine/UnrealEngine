// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Linq;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;

namespace UnrealGameSync;

/// <summary>
/// Checks a command line against what a command accepts before the command runs. <see cref="CommandLineArguments.CheckAllArgumentsUsed()"/>
/// only warns about arguments nothing read, so a mistyped option let the command run anyway: "ugs sync --help" synced to the latest change.
/// </summary>
public static class CommandLineValidation
{
	static readonly string[] s_helpArguments = ["-help", "--help", "-h", "-?", "/?", "/help"];

	/// <summary>
	/// Whether any of the arguments asks for help. Arguments after "--" are positional, as in <see cref="CommandLineArguments"/>, so a
	/// command can pass them on (ugs run -- -help).
	/// </summary>
	/// <param name="arguments">Arguments to check</param>
	/// <returns>True if an argument before any "--" is one of the help options</returns>
	public static bool IsHelpRequest(IEnumerable<string> arguments)
	{
		return arguments.TakeWhile(x => !x.Equals("--", StringComparison.Ordinal)).Any(x => s_helpArguments.Contains(x, StringComparer.OrdinalIgnoreCase));
	}

	/// <summary>
	/// Finds the arguments a command would not use: anything that is not one of its options, one of the options it reads itself, or one of
	/// its positional arguments.
	/// </summary>
	/// <param name="arguments">The arguments, without the command name</param>
	/// <param name="optionsType">Type whose [CommandLine] properties are the command's options, or null if it has none</param>
	/// <param name="maxPositionalArguments">How many positional arguments the command takes</param>
	/// <param name="extraOptions">Options the command reads itself rather than through its options type: flags ("-Update") or prefixes ending in '=' ("-TargetDir=")</param>
	/// <returns>The unused arguments, in the order given</returns>
	/// <exception cref="CommandLineArgumentException">An option has a value its property can't hold</exception>
	public static List<string> GetUnexpectedArguments(IReadOnlyList<string> arguments, Type? optionsType, int maxPositionalArguments, IEnumerable<string> extraOptions)
	{
		CommandLineArguments parsed = new CommandLineArguments([.. arguments]);

		int numPositionalArguments = 0;
		while (numPositionalArguments < maxPositionalArguments && parsed.TryGetPositionalArgument(out _))
		{
			numPositionalArguments++;
		}

		if (optionsType != null)
		{
			try
			{
				parsed.ApplyTo(Activator.CreateInstance(optionsType)!, NullLogger.Instance);
			}
			catch (ArgumentException ex)
			{
				// A value its property can't hold, e.g. "many is not a valid value for Int32. (Parameter 'value')"
				string message = (ex.ParamName != null) ? ex.Message.Replace($" (Parameter '{ex.ParamName}')", "", StringComparison.Ordinal) : ex.Message;
				throw new CommandLineArgumentException(message, ex);
			}
		}

		foreach (string option in extraOptions)
		{
			if (option.EndsWith('='))
			{
				parsed.GetStringOrDefault(option, null);
			}
			else
			{
				parsed.HasOption(option);
			}
		}

		return [.. parsed.GetUnusedArguments()];
	}
}

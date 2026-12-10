// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.Collections.Generic;
using EpicGames.Core;

namespace AutomationTool;

/// <summary>
/// Reads environment overrides for child processes.
/// </summary>
public static class ProcessEnvironment
{
	/// <summary>
	/// Parses semicolon-separated name/value pairs, followed by newline-separated pairs from an optional file.
	/// File entries override inline entries. Empty values can be used to remove inherited environment variables.
	/// </summary>
	/// <param name="environment">Inline environment overrides, or null.</param>
	/// <param name="environmentFile">An already-resolved file containing overrides, or null.</param>
	/// <returns>A new dictionary containing the parsed overrides.</returns>
	public static Dictionary<string, string> Parse(string? environment, FileReference? environmentFile = null)
	{
		Dictionary<string, string> envVars = new();
		if (environment != null)
		{
			Parse(environment, ';', envVars);
		}
		if (environmentFile != null)
		{
			Parse(FileUtils.ReadAllText(environmentFile), '\n', envVars);
		}
		return envVars;
	}

	private static void Parse(string environment, char separator, Dictionary<string, string> envVars)
	{
		for (int baseIdx = 0; baseIdx < environment.Length;)
		{
			int endIdx = environment.IndexOf(separator, baseIdx);
			if (endIdx == -1)
			{
				endIdx = environment.Length;
			}

			string line = environment.Substring(baseIdx, endIdx - baseIdx);
			if (!String.IsNullOrWhiteSpace(line))
			{
				int equalsIdx = line.IndexOf('=', StringComparison.Ordinal);
				if (equalsIdx == -1)
				{
					throw new AutomationException("Missing value in environment variable string '{0}'", line);
				}

				string name = line.Substring(0, equalsIdx).Trim();
				string value = line.Substring(equalsIdx + 1).Trim();
				envVars[name] = value;
			}

			baseIdx = endIdx + 1;
		}
	}
}
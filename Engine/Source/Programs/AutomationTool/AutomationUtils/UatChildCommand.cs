// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace AutomationTool
{
	/// <summary>
	/// Runs a child AutomationTool command from the current AutomationTool process.
	/// </summary>
	public static class UatChildCommand
	{
		/// <summary>
		/// Runs a child AutomationTool command.
		/// </summary>
		/// <param name="Name">Name of the command to run.</param>
		/// <param name="Arguments">Arguments to pass to the command.</param>
		/// <param name="MergeTelemetryWithPrefix">Optional prefix for merging child telemetry.</param>
		public static void Run(string Name, string Arguments = null, string MergeTelemetryWithPrefix = null)
		{
			// If we're merging telemetry from the child process, get a temp filename for it
			FileReference TelemetryFile = null;
			if (MergeTelemetryWithPrefix != null)
			{
				TelemetryFile = FileReference.Combine(Unreal.RootDirectory, "Engine", "Intermediate", "UAT", "Telemetry.json");
				DirectoryReference.CreateDirectory(TelemetryFile.Directory);
			}

			// Run the command
			string CommandArguments = Arguments ?? String.Empty;
			StringBuilder CommandLine = new StringBuilder();
			if (CommandUtils.LoreEnabled)
			{
				if (!Contains(CommandArguments, "-lore"))
				{
					CommandLine.Append("-lore ");
				}
			}
			else if (Arguments == null || (!Contains(CommandArguments, "-p4") && !Contains(CommandArguments, "-nop4")))
			{
				CommandLine.AppendFormat("{0} ", CommandUtils.P4Enabled ? "-p4" : "-nop4");
			}
			if (Arguments == null || (!Contains(CommandArguments, "-submit") && !Contains(CommandArguments, "-nosubmit")))
			{
				if (GlobalCommandLine.Submit)
				{
					CommandLine.Append("-submit ");
				}
				if (GlobalCommandLine.NoSubmit)
				{
					CommandLine.Append("-nosubmit ");
				}
			}
			if (Arguments == null || !Contains(CommandArguments, "-uselocalbuildstorage"))
			{
				if (GlobalCommandLine.UseLocalBuildStorage)
				{
					CommandLine.Append("-uselocalbuildstorage ");
				}
			}

			CommandLine.Append("-NoCompile ");
			CommandLine.Append(Name);
			if (!String.IsNullOrEmpty(Arguments))
			{
				CommandLine.AppendFormat(" {0}", Arguments);
			}
			if (TelemetryFile != null)
			{
				CommandLine.AppendFormat(" -Telemetry={0}", CommandUtils.MakePathSafeToUseWithCommandLine(TelemetryFile.FullName));
			}
			CommandUtils.RunUAT(CommandUtils.CmdEnv, CommandLine.ToString(), Identifier: Name);

			// Merge in any new telemetry data that was produced
			if (TelemetryFile != null && FileReference.Exists(TelemetryFile))
			{
				Logger.LogDebug("Merging telemetry from {TelemetryFile}", TelemetryFile);

				TelemetryData NewTelemetry;
				if (TelemetryData.TryRead(TelemetryFile, out NewTelemetry))
				{
					CommandUtils.Telemetry.Merge(MergeTelemetryWithPrefix, NewTelemetry);
				}
				else
				{
					Logger.LogWarning("Unable to read UAT telemetry file from {TelemetryFile}", TelemetryFile);
				}
			}
		}

		private static bool Contains(string Text, string Value)
		{
			return System.Globalization.CultureInfo.InvariantCulture.CompareInfo.IndexOf(Text, Value, System.Globalization.CompareOptions.IgnoreCase) >= 0;
		}

		private static ILogger Logger => Log.Logger;
	}
}

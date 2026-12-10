// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Collections.Immutable;
using System.Linq;
using System.Runtime;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Extensions.Logging.Abstractions;
using UnrealBuildBase;

namespace DotnetDepends;

/// <summary>
/// Tells the scripts that build AutomationTool and UnrealBuildTool whether a build is needed, from build records of the
/// last one, so that they don't have to evaluate every project to find out.
/// </summary>
internal static class Program
{
	/// <summary>
	/// Checks, prepares or completes the build records of a project, as the first argument says.
	/// </summary>
	/// <param name="args">Command line arguments; see <see cref="PrintUsage"/></param>
	/// <returns>The exit code; see <see cref="ExitCode"/></returns>
	public static int Main(string[] args) => (int)Run(args);

	/// <summary>
	/// Memory prepare may allocate before garbage is collected, largest first: several times what evaluating
	/// AutomationTool's projects allocates, then just under the 256 MiB macOS allows, whose garbage collector keeps new
	/// objects in a segment of that size
	/// </summary>
	private static readonly ImmutableArray<long> s_prepareNoGCRegionSizes = [1L << 30, 240L << 20];

	/// <summary>
	/// Runs the command the first argument names.
	/// </summary>
	/// <param name="args">Command line arguments; see <see cref="PrintUsage"/></param>
	/// <returns>The exit code; see <see cref="ExitCode"/></returns>
	private static ExitCode Run(string[] args)
	{
		if (args.Length < 3)
		{
			PrintUsage();
			return ExitCode.Error;
		}

		try
		{
			// A path that can't be made full, such as an empty one, throws and is reported as any other error
			FileReference projectFile = new(args[1]);
			DirectoryReference buildRecordDirectory = new(args[2]);
			DirectoryReference pendingDirectory = GetPendingDirectory(buildRecordDirectory);
			switch (args[0])
			{
				case "check" when args.Length == 4:
				{
					DirectoryReference publishDirectory = new(args[3]);
					return Check(projectFile, buildRecordDirectory, publishDirectory);
				}
				case "check" when args.Length > 4 && args[4] == "--prepare":
				{
					// The global properties run up to --also, which the referenced project's own arguments follow
					DirectoryReference publishDirectory = new(args[3]);
					int also = Array.IndexOf(args, "--also", 5);
					if (ParseProperties(also < 0 ? args[5..] : args[5..also]) is not Dictionary<string, string> prepareProperties)
					{
						return ExitCode.Error;
					}
					if (also < 0)
					{
						return CheckAndPrepare(projectFile, buildRecordDirectory, publishDirectory, pendingDirectory, prepareProperties);
					}
					if (args.Length != also + 4)
					{
						PrintUsage();
						return ExitCode.Error;
					}
					FileReference referenceFile = new(args[also + 1]);
					DirectoryReference referenceBuildRecordDirectory = new(args[also + 2]);
					DirectoryReference referencePublishDirectory = new(args[also + 3]);

					// Each project's prepare and complete replace its pending records, so a shared directory would lose
					// the other's
					if (referenceBuildRecordDirectory == buildRecordDirectory)
					{
						Console.WriteLine("The project --also names needs a build record directory of its own");
						PrintUsage();
						return ExitCode.Error;
					}
					return CheckAndPrepareWithReference(
						projectFile,
						buildRecordDirectory,
						publishDirectory,
						pendingDirectory,
						prepareProperties,
						referenceFile,
						referenceBuildRecordDirectory,
						referencePublishDirectory);
				}
				case "prepare":
				{
					return ParseProperties(args[3..]) is Dictionary<string, string> globalProperties
						? Prepare(projectFile, pendingDirectory, globalProperties)
						: ExitCode.Error;
				}
				case "complete" when args.Length == 3:
				{
					return Complete(projectFile, pendingDirectory, buildRecordDirectory);
				}
				default:
				{
					PrintUsage();
					return ExitCode.Error;
				}
			}
		}
		catch (Exception ex)
		{
			PrintFailure(args[0], ex);
			return ExitCode.Error;
		}
	}

	/// <summary>
	/// Prints the command line arguments the tool takes.
	/// </summary>
	private static void PrintUsage()
	{
		Console.WriteLine("Usage: DotnetDepends check <project> <build record directory> <publish directory>");
		Console.WriteLine("           [--prepare [-p:<property>=<value>...] [--also <project> <build record directory> <publish directory>]]");
		Console.WriteLine("       DotnetDepends prepare <project> <build record directory> [-p:<property>=<value>...]");
		Console.WriteLine("       DotnetDepends complete <project> <build record directory>");
		Console.WriteLine();
		Console.WriteLine("check exits with 0 if the project and every project it references are built from what their records say, and");
		Console.WriteLine("the publish directory holds what was published.");
		Console.WriteLine("prepare records what a build of the project with the given global properties, such as -p:Configuration=Development,");
		Console.WriteLine("is about to read; complete finishes those records once the build has succeeded.");
		Console.WriteLine("With --prepare, check also prepares a project it doesn't find up to date, as prepare would, so that the build needs");
		Console.WriteLine("no run of its own to do it.");
		Console.WriteLine("With --also, check also checks a project the first references when the first isn't up to date, and prepares that");
		Console.WriteLine("one too from the same evaluation. It exits with 1 if only the first is out of date and 2 if both are.");
	}

	/// <summary>
	/// Checks whether a project is still built from what its build records say, and its publish directory still holds
	/// what was published, and prints why if not.
	/// </summary>
	/// <param name="projectFile">Project to check</param>
	/// <param name="buildRecordDirectory">Directory holding the build records</param>
	/// <param name="publishDirectory">Directory the project was published to</param>
	/// <returns>The exit code; see <see cref="ExitCode"/></returns>
	private static ExitCode Check(
		FileReference projectFile,
		DirectoryReference buildRecordDirectory,
		DirectoryReference publishDirectory)
	{
		string? reason = ProjectBuildRecords.FindOutOfDateReason(projectFile, buildRecordDirectory, publishDirectory, NullLogger.Instance);
		if (reason is null)
		{
			return ExitCode.Success;
		}
		Console.WriteLine($"{projectFile.GetFileNameWithoutExtension()} is out of date: {reason}");
		return ExitCode.Failure;
	}

	/// <summary>
	/// Checks a project as <see cref="Check"/> does and, unless it's up to date, writes its build records as
	/// <see cref="Prepare"/> does, saving the build a run of the tool.
	/// </summary>
	/// <param name="projectFile">Project to check, and to prepare for its build</param>
	/// <param name="buildRecordDirectory">Directory holding the build records</param>
	/// <param name="publishDirectory">Directory the project was published to</param>
	/// <param name="pendingDirectory">Directory to write the records to until the build succeeds</param>
	/// <param name="globalProperties">Global properties the project is built with</param>
	/// <returns>The exit code; see <see cref="ExitCode"/></returns>
	private static ExitCode CheckAndPrepare(
		FileReference projectFile,
		DirectoryReference buildRecordDirectory,
		DirectoryReference publishDirectory,
		DirectoryReference pendingDirectory,
		Dictionary<string, string> globalProperties)
	{
		ExitCode result;
		try
		{
			result = Check(projectFile, buildRecordDirectory, publishDirectory);
		}
		catch (Exception ex)
		{
			// The scripts build after a failed check too, and that build still needs its records
			PrintFailure("check", ex);
			result = ExitCode.Error;
		}
		if (result != ExitCode.Success)
		{
			ExitCode prepareResult;
			try
			{
				prepareResult = Prepare(projectFile, pendingDirectory, globalProperties);
			}
			catch (Exception ex)
			{
				PrintFailure("prepare", ex);
				prepareResult = ExitCode.Error;
			}
			result = MostSerious(result, prepareResult);
		}
		return result;
	}

	/// <summary>
	/// Checks and prepares a project as <see cref="CheckAndPrepare"/> does and, if it's out of date, checks a project
	/// it references, whose build comes first, and prepares that one too from the same evaluation.
	/// </summary>
	/// <param name="projectFile">Project to check, and to prepare for its build</param>
	/// <param name="buildRecordDirectory">Directory holding the build records</param>
	/// <param name="publishDirectory">Directory the project was published to</param>
	/// <param name="pendingDirectory">Directory to write the records to until the build succeeds</param>
	/// <param name="globalProperties">Global properties both projects are built with</param>
	/// <param name="referenceFile">Project it references, to check, and to prepare for its build</param>
	/// <param name="referenceBuildRecordDirectory">Directory holding the referenced project's build records</param>
	/// <param name="referencePublishDirectory">Directory the referenced project was published to</param>
	/// <returns>
	/// The exit code; see <see cref="ExitCode"/>. An error leaves the referenced project to be checked on its own.
	/// </returns>
	private static ExitCode CheckAndPrepareWithReference(
		FileReference projectFile,
		DirectoryReference buildRecordDirectory,
		DirectoryReference publishDirectory,
		DirectoryReference pendingDirectory,
		Dictionary<string, string> globalProperties,
		FileReference referenceFile,
		DirectoryReference referenceBuildRecordDirectory,
		DirectoryReference referencePublishDirectory)
	{
		ExitCode result = CheckAndPrepare(projectFile, buildRecordDirectory, publishDirectory, pendingDirectory, globalProperties);
		if (result != ExitCode.Failure)
		{
			return result;
		}

		ExitCode referenceResult;
		try
		{
			referenceResult = Check(referenceFile, referenceBuildRecordDirectory, referencePublishDirectory);
		}
		catch (Exception ex)
		{
			PrintFailure($"check of {referenceFile.GetFileName()} for --also", ex);
			return ExitCode.Error;
		}
		if (referenceResult == ExitCode.Success)
		{
			return ExitCode.Failure;
		}

		// The records just prepared cover every project the first references, and Prepare has set the logger to
		// warnings and errors. If they don't cover this one, as when the first doesn't reference it after all, it's
		// evaluated on its own.
		DirectoryReference referencePendingDirectory = GetPendingDirectory(referenceBuildRecordDirectory);
		ExitCode prepareResult;
		try
		{
			prepareResult = ProjectBuildRecords.CopyPendingBuildRecords(referenceFile, pendingDirectory, referencePendingDirectory, Log.Logger)
				? ExitCode.Success
				: Prepare(referenceFile, referencePendingDirectory, globalProperties);
		}
		catch (Exception ex)
		{
			PrintFailure($"prepare of {referenceFile.GetFileName()} for --also", ex);
			prepareResult = ExitCode.Error;
		}
		return MostSerious(ExitCode.BothOutOfDate, prepareResult);
	}

	/// <summary>
	/// Writes the build records of a project about to be built, describing what the build will read.
	/// </summary>
	/// <param name="projectFile">Project about to be built</param>
	/// <param name="pendingDirectory">Directory to write the records to until the build succeeds</param>
	/// <param name="globalProperties">Global properties the project is built with</param>
	/// <returns>The exit code; see <see cref="ExitCode"/></returns>
	private static ExitCode Prepare(
		FileReference projectFile,
		DirectoryReference pendingDirectory,
		Dictionary<string, string> globalProperties)
	{
		// The process exits straight after, so collecting the garbage evaluation leaves would only cost time. Not for
		// check and complete, which allocate too little for collecting to cost more than the fresh memory a region
		// takes. A region needs about twice its size in memory, holding as much back for large objects, and one that is
		// refused can keep memory a smaller one would then need, so only sizes that fit, such as under a container's
		// limit, are tried. One larger than the garbage collector allows throws, as on macOS, and the next is tried. A
		// second prepare in the same run, as check with --also can make, keeps the region the first started, since
		// starting another while it lasts throws.
		if (GCSettings.LatencyMode != GCLatencyMode.NoGCRegion)
		{
			long availableMemory = GC.GetGCMemoryInfo().TotalAvailableMemoryBytes;
			foreach (long size in s_prepareNoGCRegionSizes.Where(x => x * 21 / 10 < availableMemory))
			{
				try
				{
					GC.TryStartNoGCRegion(size);
					break;
				}
				catch (ArgumentOutOfRangeException)
				{
					// Tried smaller next
				}
			}
		}

		// The scripts show this output on every build, so only warnings and errors. Not set in Main, since setting up the
		// logger would cost check, which doesn't log, a few milliseconds.
		Log.OutputLevel = LogEventType.Warning;
		if (ProjectBuildRecords.WritePendingBuildRecords(projectFile, pendingDirectory, globalProperties, Log.Logger))
		{
			return ExitCode.Success;
		}
		Log.Logger.LogWarning("Not every build record of {Project} could be written, so the next check will find it out of date", projectFile.GetFileNameWithoutExtension());
		return ExitCode.Failure;
	}

	/// <summary>
	/// Finishes the build records of a project that has been built, and moves them to where they are checked.
	/// </summary>
	/// <param name="projectFile">Project that was built</param>
	/// <param name="pendingDirectory">Directory holding the records written before the build</param>
	/// <param name="buildRecordDirectory">Directory to write the finished records to</param>
	/// <returns>The exit code; see <see cref="ExitCode"/></returns>
	private static ExitCode Complete(
		FileReference projectFile,
		DirectoryReference pendingDirectory,
		DirectoryReference buildRecordDirectory)
	{
		// Only warnings and errors, as in Prepare
		Log.OutputLevel = LogEventType.Warning;
		if (ProjectBuildRecords.CompleteBuildRecords(projectFile, pendingDirectory, buildRecordDirectory, Log.Logger))
		{
			return ExitCode.Success;
		}
		Log.Logger.LogWarning("Not every build record of {Project} was prepared, so the next check will find it out of date", projectFile.GetFileNameWithoutExtension());
		return ExitCode.Failure;
	}

	/// <summary>
	/// Parses global properties given as -p:Name=Value, as dotnet build takes them.
	/// </summary>
	/// <param name="args">Arguments after the build record directory</param>
	/// <returns>The properties, or null if an argument isn't one, which has been reported</returns>
	private static Dictionary<string, string>? ParseProperties(IEnumerable<string> args)
	{
		Dictionary<string, string> globalProperties = new(StringComparer.OrdinalIgnoreCase);
		foreach (string arg in args)
		{
			int equals = arg.IndexOf('=', StringComparison.Ordinal);
			if (!arg.StartsWith("-p:", StringComparison.OrdinalIgnoreCase) || equals <= 3)
			{
				Console.WriteLine($"Expected -p:<property>=<value>, not {arg}");
				PrintUsage();
				return null;
			}
			globalProperties[arg[3..equals]] = arg[(equals + 1)..];
		}
		return globalProperties;
	}

	/// <summary>
	/// Gets the directory a project's build records are written to until its build succeeds.
	/// </summary>
	/// <param name="buildRecordDirectory">Directory holding the project's build records</param>
	/// <returns>The directory beside it, named after it</returns>
	private static DirectoryReference GetPendingDirectory(DirectoryReference buildRecordDirectory)
		=> new($"{buildRecordDirectory.FullName}.pending");

	/// <summary>
	/// Gets the more serious of two exit codes.
	/// </summary>
	/// <param name="first">One exit code</param>
	/// <param name="second">The other</param>
	/// <returns>The larger, since <see cref="ExitCode"/> orders them by how serious they are</returns>
	private static ExitCode MostSerious(ExitCode first, ExitCode second) => first > second ? first : second;

	/// <summary>
	/// Reports a command that threw. The scripts build after a failed check and carry on after a failed prepare or
	/// complete, so it's no more than a warning.
	/// </summary>
	/// <param name="command">Command that threw</param>
	/// <param name="ex">What it threw</param>
	private static void PrintFailure(string command, Exception ex)
		=> Console.WriteLine($"Warning: DotnetDepends {command} failed: {ex}");
}

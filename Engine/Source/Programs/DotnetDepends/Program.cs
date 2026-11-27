// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Collections.Immutable;
using System.Linq;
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
	/// <returns>
	/// For check, 0 if the project is up to date and 1 if it isn't; for prepare and complete, 0 if every record was
	/// written and 1 if not; 255 for invalid arguments or an error
	/// </returns>
	public static int Main(string[] args)
	{
		if (args.Length < 3)
		{
			PrintUsage();
			return Error;
		}

		try
		{
			// A path that can't be made full, such as an empty one, throws and is reported as any other error
			FileReference projectFile = new(args[1]);
			DirectoryReference buildRecordDirectory = new(args[2]);
			DirectoryReference pendingDirectory = new($"{buildRecordDirectory.FullName}.pending");
			switch (args[0])
			{
				case "check" when args.Length == 4:
					return Check(projectFile, buildRecordDirectory, new DirectoryReference(args[3]));
				case "check" when args.Length > 4 && args[4] == "--prepare":
					return ParseProperties(args[5..]) is Dictionary<string, string> prepareProperties
						? CheckAndPrepare(projectFile, buildRecordDirectory, new DirectoryReference(args[3]), pendingDirectory, prepareProperties)
						: Error;
				case "prepare":
					return ParseProperties(args[3..]) is Dictionary<string, string> globalProperties
						? Prepare(projectFile, pendingDirectory, globalProperties)
						: Error;
				case "complete" when args.Length == 3:
					return Complete(projectFile, pendingDirectory, buildRecordDirectory);
				default:
					PrintUsage();
					return Error;
			}
		}
		catch (Exception ex)
		{
			PrintFailure(args[0], ex);
			return Error;
		}
	}

	/// <summary>
	/// Exit code for a project that is up to date, or for records that were all written
	/// </summary>
	private const int Success = 0;

	/// <summary>
	/// Exit code for a project that is out of date, or for records that weren't all written
	/// </summary>
	private const int Failure = 1;

	/// <summary>
	/// Exit code for invalid arguments or an error. It's above every other code, so the most serious of several results is
	/// the largest, and it's 255 because macOS and Linux keep only the low 8 bits of an exit code.
	/// </summary>
	private const int Error = 255;

	/// <summary>
	/// Memory prepare may allocate before garbage is collected, largest first: several times what evaluating
	/// AutomationTool's projects allocates, then just under the 256 MiB macOS allows, whose garbage collector keeps new
	/// objects in a segment of that size
	/// </summary>
	private static readonly ImmutableArray<long> s_prepareNoGCRegionSizes = [1L << 30, 240L << 20];

	/// <summary>
	/// Prints the command line arguments the tool takes.
	/// </summary>
	private static void PrintUsage()
	{
		Console.WriteLine("Usage: DotnetDepends check <project> <build record directory> <publish directory> [--prepare [-p:<property>=<value>...]]");
		Console.WriteLine("       DotnetDepends prepare <project> <build record directory> [-p:<property>=<value>...]");
		Console.WriteLine("       DotnetDepends complete <project> <build record directory>");
		Console.WriteLine();
		Console.WriteLine("check exits with 0 if the project and every project it references are built from what their records say, and");
		Console.WriteLine("the publish directory holds what was published.");
		Console.WriteLine("prepare records what a build of the project with the given global properties, such as -p:Configuration=Development,");
		Console.WriteLine("is about to read; complete finishes those records once the build has succeeded.");
		Console.WriteLine("With --prepare, check also prepares a project it doesn't find up to date, as prepare would, so that the build needs");
		Console.WriteLine("no run of its own to do it.");
	}

	/// <summary>
	/// Checks whether a project is still built from what its build records say, and its publish directory still holds
	/// what was published, and prints why if not.
	/// </summary>
	/// <param name="projectFile">Project to check</param>
	/// <param name="buildRecordDirectory">Directory holding the build records</param>
	/// <param name="publishDirectory">Directory the project was published to</param>
	/// <returns>0 if the project is up to date, 1 if it isn't</returns>
	private static int Check(
		FileReference projectFile,
		DirectoryReference buildRecordDirectory,
		DirectoryReference publishDirectory)
	{
		string? reason = CompileScriptModule.FindOutOfDateReason(projectFile, buildRecordDirectory, publishDirectory, NullLogger.Instance);
		if (reason is null)
		{
			return Success;
		}
		Console.WriteLine($"{projectFile.GetFileNameWithoutExtension()} is out of date: {reason}");
		return Failure;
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
	/// <returns>0 if the project is up to date, 1 if it isn't, 255 if it couldn't be checked or prepared</returns>
	private static int CheckAndPrepare(
		FileReference projectFile,
		DirectoryReference buildRecordDirectory,
		DirectoryReference publishDirectory,
		DirectoryReference pendingDirectory,
		Dictionary<string, string> globalProperties)
	{
		int result;
		try
		{
			result = Check(projectFile, buildRecordDirectory, publishDirectory);
		}
		catch (Exception ex)
		{
			// The scripts build after a failed check too, and that build still needs its records
			PrintFailure("check", ex);
			result = Error;
		}
		if (result != Success)
		{
			int prepareResult;
			try
			{
				prepareResult = Prepare(projectFile, pendingDirectory, globalProperties);
			}
			catch (Exception ex)
			{
				PrintFailure("prepare", ex);
				prepareResult = Error;
			}
			result = Math.Max(result, prepareResult);
		}
		return result;
	}

	/// <summary>
	/// Writes the build records of a project about to be built, describing what the build will read.
	/// </summary>
	/// <param name="projectFile">Project about to be built</param>
	/// <param name="pendingDirectory">Directory to write the records to until the build succeeds</param>
	/// <param name="globalProperties">Global properties the project is built with</param>
	/// <returns>0 if every record was written, 1 if not</returns>
	private static int Prepare(
		FileReference projectFile,
		DirectoryReference pendingDirectory,
		Dictionary<string, string> globalProperties)
	{
		// The process exits straight after, so collecting the garbage evaluation leaves would only cost time. Not for
		// check and complete, which allocate too little for collecting to cost more than the fresh memory a region
		// takes. A region needs about twice its size in memory, holding as much back for large objects, and one that is
		// refused can keep memory a smaller one would then need, so only sizes that fit, such as under a container's
		// limit, are tried. One larger than the garbage collector allows throws, as on macOS, and the next is tried.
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

		// The scripts show this output on every build, so only warnings and errors. Not set in Main, since setting up the
		// logger would cost check, which doesn't log, a few milliseconds.
		Log.OutputLevel = LogEventType.Warning;
		if (CompileScriptModule.WritePendingBuildRecords(projectFile, pendingDirectory, globalProperties, Log.Logger))
		{
			return Success;
		}
		Log.Logger.LogWarning("Not every build record of {Project} could be written, so the next check will find it out of date", projectFile.GetFileNameWithoutExtension());
		return Failure;
	}

	/// <summary>
	/// Finishes the build records of a project that has been built, and moves them to where they are checked.
	/// </summary>
	/// <param name="projectFile">Project that was built</param>
	/// <param name="pendingDirectory">Directory holding the records written before the build</param>
	/// <param name="buildRecordDirectory">Directory to write the finished records to</param>
	/// <returns>0 if every record was written, 1 if not</returns>
	private static int Complete(
		FileReference projectFile,
		DirectoryReference pendingDirectory,
		DirectoryReference buildRecordDirectory)
	{
		// Only warnings and errors, as in Prepare
		Log.OutputLevel = LogEventType.Warning;
		if (CompileScriptModule.CompleteBuildRecords(projectFile, pendingDirectory, buildRecordDirectory, Log.Logger))
		{
			return Success;
		}
		Log.Logger.LogWarning("Not every build record of {Project} was prepared, so the next check will find it out of date", projectFile.GetFileNameWithoutExtension());
		return Failure;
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
	/// Reports a command that threw. The scripts build after a failed check and carry on after a failed prepare or
	/// complete, so it's no more than a warning.
	/// </summary>
	/// <param name="command">Command that threw</param>
	/// <param name="ex">What it threw</param>
	private static void PrintFailure(string command, Exception ex)
		=> Console.WriteLine($"Warning: DotnetDepends {command} failed: {ex}");
}

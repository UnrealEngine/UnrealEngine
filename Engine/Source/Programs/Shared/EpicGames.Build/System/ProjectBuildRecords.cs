// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using EpicGames.Core;
using EpicGames.MsBuild;
using Microsoft.Extensions.Logging;

namespace UnrealBuildBase;

/// <summary>
/// The build records of projects built outside a script module build: written before the build, finished once it
/// succeeds, and checked by the next run to tell whether the project needs building again.
/// </summary>
public static class ProjectBuildRecords
{
	/// <summary>
	/// Writes the build records of a project about to be built outside a script module build, and of every project
	/// it references, describing what the build will read, for <see cref="CompleteBuildRecords"/> to finish once
	/// the build succeeds.
	/// </summary>
	/// <param name="projectFile">Project about to be built</param>
	/// <param name="pendingDirectory">Directory to write the build records to until the build succeeds</param>
	/// <param name="globalProperties">Global properties the project is built with, such as Configuration</param>
	/// <param name="logger">Logger for output</param>
	/// <returns>
	/// True if a record was written for the project and every project it references, false if one couldn't be
	/// evaluated, which has been logged
	/// </returns>
	public static bool WritePendingBuildRecords(
		FileReference projectFile,
		DirectoryReference pendingDirectory,
		IReadOnlyDictionary<string, string> globalProperties,
		ILogger logger)
	{
		if (DirectoryReference.Exists(pendingDirectory))
		{
			DirectoryReference.Delete(pendingDirectory, true);
		}
		return CsProjBuilder.WritePendingBuildRecords([projectFile], pendingDirectory, globalProperties, new CompileScriptModule.Hook(logger, pendingDirectory), logger);
	}

	/// <summary>
	/// Writes the build records of a project about to be built outside a script module build, and of every project
	/// it references, from those <see cref="WritePendingBuildRecords"/> wrote for a project that references it, as
	/// <see cref="WritePendingBuildRecords"/> would with the same global properties, so that one evaluation
	/// prepares the builds of both.
	/// </summary>
	/// <param name="projectFile">Project about to be built</param>
	/// <param name="fromPendingDirectory">
	/// Directory holding the pending build records of a project that references it
	/// </param>
	/// <param name="pendingDirectory">Directory to write the build records to until the build succeeds</param>
	/// <param name="logger">Logger for output</param>
	/// <returns>
	/// True if there was a record for the project and every project it references, false if not, when none is
	/// written
	/// </returns>
	/// <exception cref="ArgumentException">The two directories are the same</exception>
	public static bool CopyPendingBuildRecords(
		FileReference projectFile,
		DirectoryReference fromPendingDirectory,
		DirectoryReference pendingDirectory,
		ILogger logger)
	{
		// The directory written to is emptied first, which would take the records to copy with it
		if (fromPendingDirectory == pendingDirectory)
		{
			throw new ArgumentException($"Pending build records can't be copied into the directory they're in, {pendingDirectory}", nameof(pendingDirectory));
		}
		if (DirectoryReference.Exists(pendingDirectory))
		{
			DirectoryReference.Delete(pendingDirectory, true);
		}
		Dictionary<FileReference, CsProjBuildRecordEntry> pendingRecords = [];
		CompileScriptModule.LoadBuildRecords(fromPendingDirectory, pendingRecords, logger);
		return CsProjBuilder.CopyPendingBuildRecords(pendingRecords, [projectFile], pendingDirectory, logger);
	}

	/// <summary>
	/// Finishes the build records <see cref="WritePendingBuildRecords"/> wrote once the project has been built
	/// successfully, and moves them to the directory
	/// <see cref="FindOutOfDateReason(FileReference, DirectoryReference, DirectoryReference, ILogger)"/> checks.
	/// </summary>
	/// <param name="projectFile">Project that was built</param>
	/// <param name="pendingDirectory">Directory holding the pending build records, which is deleted</param>
	/// <param name="buildRecordDirectory">Directory to write the finished build records to</param>
	/// <param name="logger">Logger for output</param>
	/// <returns>True if there is a record for the project and every project it references</returns>
	public static bool CompleteBuildRecords(
		FileReference projectFile,
		DirectoryReference pendingDirectory,
		DirectoryReference buildRecordDirectory,
		ILogger logger)
	{
		Dictionary<FileReference, CsProjBuildRecordEntry> pendingRecords = [];
		CompileScriptModule.LoadBuildRecords(pendingDirectory, pendingRecords, logger);
		bool complete = CsProjBuilder.CompleteBuildRecords(pendingRecords, [projectFile], buildRecordDirectory, new CompileScriptModule.Hook(logger, buildRecordDirectory), logger);
		if (DirectoryReference.Exists(pendingDirectory))
		{
			DirectoryReference.Delete(pendingDirectory, true);
		}
		return complete;
	}

	/// <summary>
	/// Checks whether a project built outside a script module build, and every project it references, are still
	/// built from what the records <see cref="CompleteBuildRecords"/> wrote say. The records don't keep the global
	/// properties the build had, so builds with different ones need separate directories.
	/// </summary>
	/// <param name="projectFile">Project to check</param>
	/// <param name="buildRecordDirectory">Directory holding the build records</param>
	/// <param name="logger">Logger for output</param>
	/// <returns>
	/// Why the project is out of date, or null if it isn't. In an installed engine, the records of projects under
	/// the engine directory are taken to be valid without being checked, as they are for script modules.
	/// </returns>
	public static string? FindOutOfDateReason(FileReference projectFile, DirectoryReference buildRecordDirectory, ILogger logger)
	{
		return FindOutOfDateReason(projectFile, buildRecordDirectory, publishDirectory: null, logger);
	}

	/// <summary>
	/// Checks whether a project built outside a script module build, and every project it references, are still
	/// built from what the records <see cref="CompleteBuildRecords"/> wrote say, and whether the directory the
	/// project was published to still holds what was published. The records don't keep the global properties the
	/// build had, so builds with different ones need separate directories.
	/// </summary>
	/// <param name="projectFile">Project to check</param>
	/// <param name="buildRecordDirectory">Directory holding the build records</param>
	/// <param name="publishDirectory">
	/// Directory the project was published to, or null to check only the records
	/// </param>
	/// <param name="logger">Logger for output</param>
	/// <returns>
	/// Why the project is out of date, or null if it isn't. In an installed engine, the records of projects under
	/// the engine directory are taken to be valid without being checked, as they are for script modules.
	/// </returns>
	public static string? FindOutOfDateReason(
		FileReference projectFile,
		DirectoryReference buildRecordDirectory,
		DirectoryReference? publishDirectory,
		ILogger logger)
	{
		Dictionary<FileReference, CsProjBuildRecordEntry> buildRecords = [];
		CompileScriptModule.LoadBuildRecords(buildRecordDirectory, buildRecords, logger);
		CompileScriptModule.Hook hook = new(logger, buildRecordDirectory);
		CompileScriptModule.CompareEvaluationInputs(CompileScriptModule.FindReachableUnvalidatedRecords(buildRecords, [projectFile]), hook);
		CompileScriptModule.ValidateBuildRecords(buildRecords, [projectFile], hook, null, logger);

		if (!buildRecords.TryGetValue(projectFile, out CsProjBuildRecordEntry? entry))
		{
			return $"{projectFile.GetFileName()} has no build record";
		}
		if (entry.Status == CsProjBuildRecordStatus.Valid)
		{
			return publishDirectory is null ? null : FindPublishProblem(entry, buildRecords, publishDirectory, hook);
		}

		// A record that fails its own checks is why those referencing it are out of date
		CsProjBuildRecordEntry cause = buildRecords.Values
			.Where(x => x.Status == CsProjBuildRecordStatus.Invalid)
			.OrderBy(x => x.ProjectFile.FullName, StringComparer.Ordinal)
			.FirstOrDefault() ?? entry;
		return $"{cause.ProjectFile.GetFileName()}: {cause.InvalidReason}";
	}

	/// <summary>
	/// Checks that the directory a project was published to holds the deps.json and runtimeconfig.json its build
	/// wrote, every file its deps.json lists, and the assembly of the project and of each project it references as
	/// their last build wrote it. Otherwise a publish that went wrong, as one can when another build of the same
	/// projects runs at once, would only be redone once a source file changed.
	/// </summary>
	/// <param name="entry">Build record of the project, which is valid</param>
	/// <param name="buildRecords">Build records of the project and of everything it references</param>
	/// <param name="publishDirectory">Directory the project was published to</param>
	/// <param name="hook">Hook object used to query file state</param>
	/// <returns>What is wrong with the published files, or null if nothing is</returns>
	private static string? FindPublishProblem(
		CsProjBuildRecordEntry entry,
		IReadOnlyDictionary<FileReference, CsProjBuildRecordEntry> buildRecords,
		DirectoryReference publishDirectory,
		ICsProjBuildHook hook)
	{
		string assemblyFileName = Path.GetFileName(entry.BuildRecord.TargetPath ?? entry.ProjectFile.FullName);
		string depsFileName = Path.ChangeExtension(assemblyFileName, ".deps.json");

		// The host reads these to start the program, and a deps.json from another build can leave out an assembly this
		// one needs. An installed engine may have no build output to compare with.
		if (entry.BuildRecord.TargetPath is not null)
		{
			DirectoryReference outputDirectory = FileReference.Combine(entry.ProjectFile.Directory, entry.BuildRecord.TargetPath).Directory;
			string? copyProblem = FindPublishedCopyProblem(depsFileName, outputDirectory, publishDirectory, hook)
				?? FindPublishedCopyProblem(Path.ChangeExtension(assemblyFileName, ".runtimeconfig.json"), outputDirectory, publishDirectory, hook);
			if (copyProblem is not null)
			{
				return copyProblem;
			}
		}

		byte[] depsFileData;
		try
		{
			depsFileData = FileReference.ReadAllBytes(FileReference.Combine(publishDirectory, depsFileName));
		}
		catch (Exception ex) when (ex is FileNotFoundException or DirectoryNotFoundException)
		{
			return $"{depsFileName} not found in {publishDirectory}";
		}

		// Runtime and native assets go beside the project's assembly, and those for one runtime under their own path.
		// Loops rather than LINQ, which takes longer to compile in a short-lived process than these checks take to run.
		using JsonDocument deps = JsonDocument.Parse(depsFileData);
		string runtimeTarget = deps.RootElement.GetProperty("runtimeTarget").GetProperty("name").GetString() ?? String.Empty;
		foreach (JsonProperty library in deps.RootElement.GetProperty("targets").GetProperty(runtimeTarget).EnumerateObject())
		{
			string? missingAsset = FindMissingAsset(library.Value, "runtime", true, publishDirectory)
				?? FindMissingAsset(library.Value, "native", true, publishDirectory)
				?? FindMissingAsset(library.Value, "runtimeTargets", false, publishDirectory);
			if (missingAsset is not null)
			{
				return $"{missingAsset} not found in {publishDirectory}";
			}
		}

		// A published copy keeps the write time of the file it copied, so another build's copy has another time
		List<CsProjBuildRecord> records = [entry.BuildRecord];
		foreach (CsProjBuildRecordRef reference in entry.BuildRecord.AllProjectReferences)
		{
			// An installed engine takes its projects' records to be valid without looking for those they reference
			FileReference referenceFile = FileReference.Combine(entry.ProjectFile.Directory, reference.ProjectPath);
			if (!buildRecords.TryGetValue(referenceFile, out CsProjBuildRecordEntry? referenceEntry))
			{
				return $"{referenceFile.GetFileName()} has no build record";
			}
			records.Add(referenceEntry.BuildRecord);
		}
		foreach (CsProjBuildRecord record in records)
		{
			string assemblyName = Path.GetFileName(record.TargetPath ?? String.Empty);
			if (assemblyName.Length > 0
				&& FileReference.Exists(FileReference.Combine(publishDirectory, assemblyName))
				&& hook.GetLastWriteTime(publishDirectory, assemblyName) != record.TargetBuildTime
				&& hook.GetFileHash(publishDirectory.FullName, assemblyName) != record.TargetHash)
			{
				return $"{assemblyName} in {publishDirectory} isn't the one its last build wrote";
			}
		}
		return null;
	}

	/// <summary>
	/// Checks that a file the build of a project wrote beside its assembly was published as the build wrote it. A
	/// publish can write the file again rather than copy it, so a different write time is checked by hash.
	/// </summary>
	/// <param name="fileName">Name of the file</param>
	/// <param name="outputDirectory">Directory the build wrote the project's assembly to</param>
	/// <param name="publishDirectory">Directory the project was published to</param>
	/// <param name="hook">Hook object used to query file state</param>
	/// <returns>What is wrong with the published file, or null if nothing is or the build wrote none</returns>
	private static string? FindPublishedCopyProblem(
		string fileName,
		DirectoryReference outputDirectory,
		DirectoryReference publishDirectory,
		ICsProjBuildHook hook)
	{
		if (!FileReference.Exists(FileReference.Combine(outputDirectory, fileName)))
		{
			return null;
		}
		if (!FileReference.Exists(FileReference.Combine(publishDirectory, fileName)))
		{
			return $"{fileName} not found in {publishDirectory}";
		}
		if (hook.GetLastWriteTime(publishDirectory, fileName) != hook.GetLastWriteTime(outputDirectory, fileName)
			&& hook.GetFileHash(publishDirectory.FullName, fileName) != hook.GetFileHash(outputDirectory.FullName, fileName))
		{
			return $"{fileName} in {publishDirectory} isn't the one the build wrote";
		}
		return null;
	}

	/// <summary>
	/// Finds an asset in one section of a library's deps.json entry that isn't in the directory the project was
	/// published to.
	/// </summary>
	/// <param name="library">The library's entry under the deps.json's runtime target</param>
	/// <param name="section">Section listing the assets, such as runtime</param>
	/// <param name="isBesideAssembly">
	/// Whether the assets go beside the project's assembly rather than under their own path
	/// </param>
	/// <param name="publishDirectory">Directory the project was published to</param>
	/// <returns>The asset's path relative to the publish directory, or null if none is missing</returns>
	private static string? FindMissingAsset(
		JsonElement library,
		string section,
		bool isBesideAssembly,
		DirectoryReference publishDirectory)
	{
		if (library.TryGetProperty(section, out JsonElement assets))
		{
			foreach (JsonProperty asset in assets.EnumerateObject())
			{
				string assetPath = isBesideAssembly ? Path.GetFileName(asset.Name) : asset.Name;
				if (!FileReference.Exists(FileReference.Combine(publishDirectory, assetPath)))
				{
					return assetPath;
				}
			}
		}
		return null;
	}
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using EpicGames.Core;
using Microsoft.Build.Evaluation;
using Microsoft.Extensions.Logging;

namespace EpicGames.MsBuild;

/// <summary>
/// Deletes the build output and intermediate files of .csproj files built by <see cref="CsProjBuilder"/>.
/// </summary>
public static class CsProjCleaner
{
	/// <summary>
	/// Deletes the output and intermediate directories of the given projects and of every project they reference,
	/// as MSBuild resolves them with the same properties <see cref="CsProjBuilder.Build"/> uses.
	/// </summary>
	/// <param name="projects">Projects to clean</param>
	/// <param name="hook">Interface to fetch data about the building environment</param>
	/// <param name="customGlobalProperties">
	/// Additional MSBuild global properties, as passed to <see cref="CsProjBuilder.Build"/>.
	/// </param>
	/// <param name="protectedDirectories">Directories that cannot be deleted</param>
	/// <param name="logger">Destination logger</param>
	/// <returns>True if every project was evaluated and every directory to be deleted was deleted</returns>
	public static bool Clean(
		IEnumerable<FileReference> projects,
		ICsProjBuildHook hook,
		IReadOnlyDictionary<string, IEnumerable<string>> customGlobalProperties,
		IEnumerable<DirectoryReference> protectedDirectories,
		ILogger logger)
	{
		// As in CsProjBuilder.Build, the MSBuild path has to be registered before any method that uses the
		// Microsoft.Build types is compiled.
		MsBuildSupport.RegisterMsBuildPath(hook);

		// Builds hold this mutex while they write the directories being deleted, and the files evaluation reads.
		string mutexName = CsProjBuilder.GetBuildMutexName(hook);
		if (!SingleInstanceMutex.TryAcquire(mutexName, out IDisposable? mutex))
		{
			logger.LogInformation("A build operation is already running. Waiting for it to terminate...");
			mutex = SingleInstanceMutex.Acquire(mutexName);
		}

		using (mutex)
		{
			return CleanInternal(projects, hook, customGlobalProperties, protectedDirectories, logger);
		}
	}

	/// <summary>
	/// Decides whether <see cref="Clean"/> may delete a given directory.
	/// </summary>
	/// <param name="directory">Directory the project evaluates to</param>
	/// <param name="protectedDirectories">Directories that cannot be deleted</param>
	/// <returns>True if the directory may be deleted</returns>
	/// <remarks>
	/// Whatever MSBuild resolves is trusted, except for a directory that would take something else with it: a
	/// protected directory or any directory containing one.
	/// </remarks>
	public static bool IsCleanableDirectory(
		DirectoryReference directory,
		IEnumerable<DirectoryReference> protectedDirectories)
	{
		return !protectedDirectories.Any(x => x.IsUnderDirectory(directory));
	}

	/// <summary>
	/// Deletes each of the given directories that exists, unless it holds a read-only file. A directory left alone, or
	/// that could not be deleted, is reported as an error.
	/// </summary>
	/// <param name="directories">Directories to delete</param>
	/// <param name="logger">Destination logger</param>
	/// <returns>True if every directory that existed was deleted</returns>
	internal static bool DeleteDirectories(IEnumerable<DirectoryReference> directories, ILogger logger)
	{
		// In path order a directory comes before any directory inside it, so one deleted along with its parent no
		// longer exists by the time it is reached, while one inside a directory that was left alone is still
		// considered on its own.
		bool success = true;
		foreach (DirectoryReference directory in directories.OrderBy(x => x.FullName, StringComparer.OrdinalIgnoreCase))
		{
			if (!DirectoryReference.Exists(directory))
			{
				continue;
			}

			try
			{
				// Build output is always writable. A read-only file is what a synced but unopened depot file usually
				// looks like, so a directory holding one is not purely build output, whatever its location.
				string? readOnlyFile = Directory.EnumerateFiles(directory.FullName, "*", SearchOption.AllDirectories)
					.FirstOrDefault(x => File.GetAttributes(x).HasFlag(FileAttributes.ReadOnly));
				if (readOnlyFile != null)
				{
					logger.LogError("Not cleaning {Directory}: it contains the read-only file {File}, which may be under source control", directory, readOnlyFile);
					success = false;
					continue;
				}

				DirectoryReference.Delete(directory, true);
				logger.LogInformation("Deleted {Directory}", directory);
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				logger.LogError(ex, "Unable to delete {Directory}: {Message}", directory, ex.Message);
				success = false;
			}
		}
		return success;
	}

	// The directories MSBuild resolves for a project's build: the root of its intermediate files, the root of its
	// output, and the directory its output actually goes to, which a project can set outside that root.
	private static readonly string[] s_directoryProperties = ["BaseIntermediateOutputPath", "BaseOutputPath", "OutDir"];

	[MethodImpl(MethodImplOptions.NoInlining)]
	private static bool CleanInternal(
		IEnumerable<FileReference> projects,
		ICsProjBuildHook hook,
		IReadOnlyDictionary<string, IEnumerable<string>> customGlobalProperties,
		IEnumerable<DirectoryReference> protectedDirectories,
		ILogger logger)
	{
		Dictionary<string, string> globalProperties = CsProjBuilder.CreateGlobalProperties(hook, customGlobalProperties);
		using ProjectCollection projectCollection = new(globalProperties);
		ProbeRoutingFileSystem fileSystem = new();

		// Evaluate the projects and everything they reference, the way the build walks them.
		bool success = true;
		HashSet<FileReference> found = [];
		Dictionary<FileReference, Project> evaluated = [];
		Queue<FileReference> toEvaluate = new(projects);
		while (toEvaluate.TryDequeue(out FileReference? projectFile))
		{
			if (!found.Add(projectFile))
			{
				continue;
			}

			Project? project = CsProjBuilder.LoadProject(projectFile.FullName, globalProperties, projectCollection, fileSystem, logger)?.Project;
			if (project == null)
			{
				logger.LogError("Not cleaning {Project}: it could not be evaluated", projectFile);
				success = false;
				continue;
			}
			evaluated.Add(projectFile, project);

			foreach (ProjectItem reference in project.GetItems("ProjectReference"))
			{
				toEvaluate.Enqueue(new FileReference(Path.GetFullPath(reference.EvaluatedInclude, projectFile.Directory.FullName)));
			}
		}

		// Protecting every project's directory keeps an output path set to any of them from deleting its source.
		List<DirectoryReference> protectedDirectoryList = [.. protectedDirectories, .. found.Select(x => x.Directory)];
		HashSet<DirectoryReference> toDelete = [];
		foreach ((FileReference projectFile, Project project) in evaluated)
		{
			foreach (string property in s_directoryProperties)
			{
				string value = project.GetPropertyValue(property);
				if (String.IsNullOrEmpty(value))
				{
					continue;
				}

				DirectoryReference directory = new(Path.GetFullPath(value, projectFile.Directory.FullName));
				if (IsCleanableDirectory(directory, protectedDirectoryList))
				{
					toDelete.Add(directory);
				}
				else
				{
					logger.LogError("Not cleaning {Directory}, the {Property} of {Project}: it is or contains a project's directory or a protected directory", directory, property, projectFile);
					success = false;
				}
			}
		}

		success &= DeleteDirectories(toDelete, logger);
		return success;
	}
}

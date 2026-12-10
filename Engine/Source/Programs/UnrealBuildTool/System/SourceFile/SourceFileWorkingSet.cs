// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics.CodeAnalysis;
using EpicGames.Core;
using EpicGames.Horde.Utilities;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Utility class for ISourceFileWorkingSet
	/// </summary>
	public static class SourceFileWorkingSet
	{
		enum ProviderType
		{
			None,
			Default,
			Writable,
			Perforce,
			Git,
			Lore
		};

#pragma warning disable IDE0044 // Make field readonly - these private static fields are set by XML configuration.
		/// <summary>
		/// Sets the provider to use for determining the working set.
		/// </summary>
		[XmlConfigFile(Name = "Provider")]
		static ProviderType s_provider = ProviderType.Default;
#pragma warning restore IDE0044

		/// <summary>
		/// Sets the path to use for the repository. Interpreted relative to the Unreal Engine root directory (the folder above the Engine folder) -- if relative.
		/// </summary>
		[XmlConfigFile(Name = "RepositoryPath")]
		internal static string? s_repositoryPath = null;

		/// <summary>
		/// Sets the path to use for the Git executable. Defaults to "git" (assuming it is in the PATH).
		/// </summary>
		[XmlConfigFile(Name = "GitPath")]
		internal static string s_gitPath = "git";

		/// <summary>
		/// Sets the path to use for the Lore executable. Defaults to "lore" (assuming it is in the PATH).
		/// </summary>
		[XmlConfigFile(Name = "LorePath")]
		internal static string s_lorePath = "lore";

		/// <summary>
		/// Create an ISourceFileWorkingSet instance suitable for the given project or root directory
		/// </summary>
		/// <param name="rootDir">The root directory</param>
		/// <param name="projectDirs">The project directories</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>Working set instance for the given directory</returns>
		public static ISourceFileWorkingSet Create(DirectoryReference rootDir, IEnumerable<DirectoryReference> projectDirs, ILogger logger)
		{
			if (s_provider == ProviderType.None || ProjectFileGenerator.GenerateProjectFiles)
			{
				return new EmptySourceFileWorkingSet();
			}
			else if (s_provider == ProviderType.Git)
			{
				ISourceFileWorkingSet? workingSet;
				if (!String.IsNullOrEmpty(s_repositoryPath))
				{
					workingSet = new GitSourceFileWorkingSet(s_gitPath, DirectoryReference.Combine(rootDir, s_repositoryPath), null, logger);
				}
				else if (!TryCreateGitWorkingSet(rootDir, projectDirs, logger, out workingSet))
				{
					workingSet = new GitSourceFileWorkingSet(s_gitPath, rootDir, null, logger);
				}
				return workingSet;
			}
			else if (s_provider == ProviderType.Lore)
			{
				ISourceFileWorkingSet? workingSet;
				if (!String.IsNullOrEmpty(s_repositoryPath))
				{
					workingSet = new LoreSourceFileWorkingSet(s_lorePath, DirectoryReference.Combine(rootDir, s_repositoryPath), null, logger);
				}
				else if (!TryCreateLoreWorkingSet(rootDir, projectDirs, logger, out workingSet))
				{
					workingSet = new LoreSourceFileWorkingSet(s_lorePath, rootDir, null, logger);
				}
				return workingSet;
			}
			else if (s_provider == ProviderType.Perforce)
			{
				return new PerforceSourceFileWorkingSet();
			}
			else if (s_provider == ProviderType.Writable)
			{
				return new WritableSourceFileWorkingSet();
			}
			else
			{
				ISourceFileWorkingSet? workingSet;
#pragma warning disable CA2000 // False positive, the TryCreate methods only return false with a null working set
				// A Lore preflight syncs the CR revision into a Lore workspace; never open a P4 connection from one
				if (Unreal.IsBuildMachine() && HordeEnvVars.IsPreflight && TryCreateLoreWorkingSet(rootDir, projectDirs, logger, out workingSet))
				{
					return workingSet;
				}
#pragma warning restore CA2000
				if (Unreal.IsBuildMachine() && HordeEnvVars.IsPreflight)
				{
					return new HordePreflightSourceFileWorkingSet();
				}
#pragma warning disable CA2000 // False positive, the TryCreate methods only return false with a null working set
				else if (TryCreateGitWorkingSet(rootDir, projectDirs, logger, out workingSet))
				{
					return workingSet;
				}
				else if (TryCreateLoreWorkingSet(rootDir, projectDirs, logger, out workingSet))
				{
					return workingSet;
				}
				else if (TryCreateWritableWorkingSet(rootDir, out workingSet))
				{
					return workingSet;
				}
#pragma warning restore CA2000
			}
			return new EmptySourceFileWorkingSet();
		}

		static bool TryCreateGitWorkingSet(DirectoryReference rootDir, IEnumerable<DirectoryReference> projectDirs, ILogger logger, [NotNullWhen(true)] out ISourceFileWorkingSet? outWorkingSet)
		{
			GitSourceFileWorkingSet? workingSet = null;

			// Create the working set for the engine directory
			if (IsGitRepository(rootDir))
			{
				workingSet = new GitSourceFileWorkingSet(s_gitPath, rootDir, workingSet, logger);
			}

			// Try to create a working set for the project directory
			foreach (DirectoryReference projectDir in projectDirs)
			{
				if (workingSet == null || !projectDir.IsUnderDirectory(rootDir))
				{
					if (IsGitRepository(projectDir))
					{
						workingSet = new GitSourceFileWorkingSet(s_gitPath, projectDir, workingSet, logger);
					}
					else if (IsGitRepository(projectDir.ParentDirectory!))
					{
						workingSet = new GitSourceFileWorkingSet(s_gitPath, projectDir.ParentDirectory!, workingSet, logger);
					}
				}
			}

			// Set the output value
			outWorkingSet = workingSet;
			return outWorkingSet != null;
		}

		// A Git repository is identified by a .git directory (or a .git file, as used by submodules and worktrees) in its root.
		static bool IsGitRepository(DirectoryReference dir) => FileSystemReference.Exists(FileReference.Combine(dir, ".git"));

		static bool TryCreateLoreWorkingSet(DirectoryReference rootDir, IEnumerable<DirectoryReference> projectDirs, ILogger logger, [NotNullWhen(true)] out ISourceFileWorkingSet? outWorkingSet)
		{
			LoreSourceFileWorkingSet? workingSet = null;

			// Create the working set for the engine directory
			if (IsLoreRepository(rootDir))
			{
				workingSet = new LoreSourceFileWorkingSet(s_lorePath, rootDir, workingSet, logger);
			}

			// Try to create a working set for the project directory
			foreach (DirectoryReference projectDir in projectDirs)
			{
				if (workingSet == null || !projectDir.IsUnderDirectory(rootDir))
				{
					if (IsLoreRepository(projectDir))
					{
						workingSet = new LoreSourceFileWorkingSet(s_lorePath, projectDir, workingSet, logger);
					}
					else if (IsLoreRepository(projectDir.ParentDirectory!))
					{
						workingSet = new LoreSourceFileWorkingSet(s_lorePath, projectDir.ParentDirectory!, workingSet, logger);
					}
				}
			}

			// Set the output value
			outWorkingSet = workingSet;
			return outWorkingSet != null;
		}

		// A Lore repository is identified by a .lore directory in its root.
		static bool IsLoreRepository(DirectoryReference dir) => DirectoryReference.Exists(DirectoryReference.Combine(dir, ".lore"));

		static bool TryCreateWritableWorkingSet(DirectoryReference rootDir, [NotNullWhen(true)] out ISourceFileWorkingSet? outWorkingSet)
		{
			// If an installed engine, or the root directory contains any read-only files assume this is a writable working set
			if (Unreal.IsEngineInstalled() || DirectoryReference.EnumerateFiles(rootDir).Any(x => x.ToFileInfo().Attributes.HasFlag(FileAttributes.ReadOnly)))
			{
				outWorkingSet = new WritableSourceFileWorkingSet();
				return true;
			}

			outWorkingSet = null;
			return false;
		}
	}
}

// Copyright Epic Games, Inc. All Rights Reserved.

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
		[XmlConfigFile]
		static ProviderType Provider = ProviderType.Default;
#pragma warning restore IDE0044

		/// <summary>
		/// Sets the path to use for the repository. Interpreted relative to the Unreal Engine root directory (the folder above the Engine folder) -- if relative.
		/// </summary>
		[XmlConfigFile]
		internal static string? RepositoryPath = null;

		/// <summary>
		/// Sets the path to use for the Git executable. Defaults to "git" (assuming it is in the PATH).
		/// </summary>
		[XmlConfigFile]
		internal static string GitPath = "git";

		/// <summary>
		/// Sets the path to use for the Lore executable. Defaults to "lore" (assuming it is in the PATH).
		/// </summary>
		[XmlConfigFile]
		internal static string LorePath = "lore";

		/// <summary>
		/// Create an ISourceFileWorkingSet instance suitable for the given project or root directory
		/// </summary>
		/// <param name="RootDir">The root directory</param>
		/// <param name="ProjectDirs">The project directories</param>
		/// <param name="Logger">Logger for output</param>
		/// <returns>Working set instance for the given directory</returns>
		public static ISourceFileWorkingSet Create(DirectoryReference RootDir, IEnumerable<DirectoryReference> ProjectDirs, ILogger Logger)
		{
			if (Provider == ProviderType.None || ProjectFileGenerator.bGenerateProjectFiles)
			{
				return new EmptySourceFileWorkingSet();
			}
			else if (Provider == ProviderType.Git)
			{
				ISourceFileWorkingSet? WorkingSet;
				if (!String.IsNullOrEmpty(RepositoryPath))
				{
					WorkingSet = new GitSourceFileWorkingSet(GitPath, DirectoryReference.Combine(RootDir, RepositoryPath), null, Logger);
				}
				else if (!TryCreateGitWorkingSet(RootDir, ProjectDirs, Logger, out WorkingSet))
				{
					WorkingSet = new GitSourceFileWorkingSet(GitPath, RootDir, null, Logger);
				}
				return WorkingSet;
			}
			else if (Provider == ProviderType.Lore)
			{
				ISourceFileWorkingSet? WorkingSet;
				if (!String.IsNullOrEmpty(RepositoryPath))
				{
					WorkingSet = new LoreSourceFileWorkingSet(LorePath, DirectoryReference.Combine(RootDir, RepositoryPath), null, Logger);
				}
				else if (!TryCreateLoreWorkingSet(RootDir, ProjectDirs, Logger, out WorkingSet))
				{
					WorkingSet = new LoreSourceFileWorkingSet(LorePath, RootDir, null, Logger);
				}
				return WorkingSet;
			}
			else if (Provider == ProviderType.Perforce)
			{
				return new PerforceSourceFileWorkingSet();
			}
			else if (Provider == ProviderType.Writable)
			{
				return new WritableSourceFileWorkingSet();
			}
			else
			{
				ISourceFileWorkingSet? WorkingSet;
				if (Unreal.IsBuildMachine() && HordeEnvVars.IsPreflight)
				{
					return new HordePreflightSourceFileWorkingSet();
				}
				else if (TryCreateGitWorkingSet(RootDir, ProjectDirs, Logger, out WorkingSet))
				{
					return WorkingSet;
				}
				else if (TryCreateLoreWorkingSet(RootDir, ProjectDirs, Logger, out WorkingSet))
				{
					return WorkingSet;
				}
				else if (TryCreateWritableWorkingSet(RootDir, out WorkingSet))
				{
					return WorkingSet;
				}
			}
			return new EmptySourceFileWorkingSet();
		}

		static bool TryCreateGitWorkingSet(DirectoryReference RootDir, IEnumerable<DirectoryReference> ProjectDirs, ILogger Logger, [NotNullWhen(true)] out ISourceFileWorkingSet? OutWorkingSet)
		{
			GitSourceFileWorkingSet? WorkingSet = null;

			// Create the working set for the engine directory
			if (IsGitRepository(RootDir))
			{
				WorkingSet = new GitSourceFileWorkingSet(GitPath, RootDir, WorkingSet, Logger);
			}

			// Try to create a working set for the project directory
			foreach (DirectoryReference ProjectDir in ProjectDirs)
			{
				if (WorkingSet == null || !ProjectDir.IsUnderDirectory(RootDir))
				{
					if (IsGitRepository(ProjectDir))
					{
						WorkingSet = new GitSourceFileWorkingSet(GitPath, ProjectDir, WorkingSet, Logger);
					}
					else if (IsGitRepository(ProjectDir.ParentDirectory!))
					{
						WorkingSet = new GitSourceFileWorkingSet(GitPath, ProjectDir.ParentDirectory!, WorkingSet, Logger);
					}
				}
			}

			// Set the output value
			OutWorkingSet = WorkingSet;
			return OutWorkingSet != null;
		}

		// A Git repository is identified by a .git directory (or a .git file, as used by submodules and worktrees) in its root.
		static bool IsGitRepository(DirectoryReference Dir) => FileSystemReference.Exists(FileReference.Combine(Dir, ".git"));

		static bool TryCreateLoreWorkingSet(DirectoryReference RootDir, IEnumerable<DirectoryReference> ProjectDirs, ILogger Logger, [NotNullWhen(true)] out ISourceFileWorkingSet? OutWorkingSet)
		{
			LoreSourceFileWorkingSet? WorkingSet = null;

			// Create the working set for the engine directory
			if (IsLoreRepository(RootDir))
			{
				WorkingSet = new LoreSourceFileWorkingSet(LorePath, RootDir, WorkingSet, Logger);
			}

			// Try to create a working set for the project directory
			foreach (DirectoryReference ProjectDir in ProjectDirs)
			{
				if (WorkingSet == null || !ProjectDir.IsUnderDirectory(RootDir))
				{
					if (IsLoreRepository(ProjectDir))
					{
						WorkingSet = new LoreSourceFileWorkingSet(LorePath, ProjectDir, WorkingSet, Logger);
					}
					else if (IsLoreRepository(ProjectDir.ParentDirectory!))
					{
						WorkingSet = new LoreSourceFileWorkingSet(LorePath, ProjectDir.ParentDirectory!, WorkingSet, Logger);
					}
				}
			}

			// Set the output value
			OutWorkingSet = WorkingSet;
			return OutWorkingSet != null;
		}

		// A Lore repository is identified by a .lore directory in its root.
		static bool IsLoreRepository(DirectoryReference Dir) => DirectoryReference.Exists(DirectoryReference.Combine(Dir, ".lore"));

		static bool TryCreateWritableWorkingSet(DirectoryReference RootDir, [NotNullWhen(true)] out ISourceFileWorkingSet? OutWorkingSet)
		{
			// If an installed engine, or the root directory contains any read-only files assume this is a writable working set
			if (Unreal.IsEngineInstalled() || DirectoryReference.EnumerateFiles(RootDir).Any(x => x.ToFileInfo().Attributes.HasFlag(FileAttributes.ReadOnly)))
			{
				OutWorkingSet = new WritableSourceFileWorkingSet();
				return true;
			}

			OutWorkingSet = null;
			return false;
		}
	}
}

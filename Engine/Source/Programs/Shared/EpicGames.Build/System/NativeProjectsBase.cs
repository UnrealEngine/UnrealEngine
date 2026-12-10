// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildBase
{
	/// <summary>
	/// Utility functions for querying native projects (ie. those found via a .uprojectdirs query).
	/// Not intended as a base-class, name is misleading.
	/// </summary>
	public static class NativeProjectsBase
	{
		/// <summary>
		/// Object used for synchronizing access to static fields
		/// </summary>
		private static readonly Lock s_lockObject = new();

		/// <summary>
		/// The native project base directories
		/// </summary>
		static HashSet<DirectoryReference>? s_cachedBaseDirectories;

		/// <summary>
		/// Cached list of project files within all the base directories
		/// </summary>
		static HashSet<FileReference>? s_cachedProjectFiles;

		/// <summary>
		/// Clear our cached properties. Generally only needed if your script has modified local files...
		/// </summary>
		public static void ClearCacheBase()
		{
			s_cachedBaseDirectories = null;
			s_cachedProjectFiles = null;
		}

		/// <summary>
		/// Retrieve the list of base directories for native projects
		/// </summary>
		public static IEnumerable<DirectoryReference> EnumerateBaseDirectories(ILogger logger)
		{
			if (s_cachedBaseDirectories == null)
			{
				lock (s_lockObject)
				{
#pragma warning disable CA1508 // Avoid dead conditional code - required to check for null again after locking
					if (s_cachedBaseDirectories == null)
#pragma warning restore CA1508
					{
						HashSet<DirectoryReference> baseDirs = [];
						foreach (FileReference rootFile in DirectoryLookupCache.EnumerateFiles(Unreal.RootDirectory))
						{
							if (rootFile.HasExtension(".uprojectdirs"))
							{
								foreach (string line in File.ReadAllLines(rootFile.FullName))
								{
									string trimLine = line.Trim();
									if (!trimLine.StartsWith(';'))
									{
										DirectoryReference baseProjectDir = DirectoryReference.Combine(Unreal.RootDirectory, trimLine);
										if (baseProjectDir.IsUnderDirectory(Unreal.RootDirectory))
										{
											baseDirs.Add(baseProjectDir);
										}
										else
										{
											logger.LogWarning("Project search path '{SearchPath}' referenced by '{ProjectDirFile}' is not under '{RootDir}', ignoring.", trimLine, rootFile, Unreal.RootDirectory);
										}
									}
								}
							}
						}
						s_cachedBaseDirectories = baseDirs;
					}
				}
			}
			return s_cachedBaseDirectories;
		}

		/// <summary>
		/// Returns a list of all the projects
		/// </summary>
		/// <returns>List of projects</returns>
		public static IEnumerable<FileReference> EnumerateProjectFiles(ILogger logger)
		{
			if (s_cachedProjectFiles == null)
			{
				lock (s_lockObject)
				{
#pragma warning disable CA1508 // Avoid dead conditional code - required to check for null again after locking
					if (s_cachedProjectFiles == null)
#pragma warning restore CA1508
					{
						HashSet<FileReference> projectFiles = [];
						foreach (DirectoryReference baseDirectory in EnumerateBaseDirectories(logger))
						{
							if (DirectoryLookupCache.DirectoryExists(baseDirectory))
							{
								foreach (DirectoryReference subDirectory in DirectoryLookupCache.EnumerateDirectories(baseDirectory))
								{
									// Ignore system directories (specifically for Mac, since temporary folders are created here)
									string directoryName = subDirectory.GetDirectoryName();
									if (directoryName.StartsWith('.'))
									{
										continue;
									}

									foreach (FileReference file in DirectoryLookupCache.EnumerateFiles(subDirectory))
									{
										if (file.HasExtension(".uproject"))
										{
											projectFiles.Add(file);
										}
									}
								}
							}
						}
						s_cachedProjectFiles = projectFiles;
					}
				}
			}
			return s_cachedProjectFiles;
		}

		/// <summary>
		/// Searches base directories for an existing relative pathed file
		/// </summary>
		/// <param name="file">File to search for</param>
		/// <param name="logger"></param>
		/// <returns>A FileReference for the existing file, otherwise null</returns>
		public static FileReference? FindRelativeFileReference(string file, ILogger logger)
		{
			return EnumerateBaseDirectories(logger)
					.Select(x => FileReference.Combine(x, file))
					.FirstOrDefault(x => FileReference.Exists(x));
		}

		/// <summary>
		/// Searches base directories for an existing relative pathed directory
		/// </summary>
		/// <param name="directory">Directory to search for</param>
		/// <param name="logger"></param>
		/// <returns>A DirectoryReference for the existing directory, otherwise null</returns>
		public static DirectoryReference? FindRelativeDirectoryReference(string directory, ILogger logger)
		{
			return EnumerateBaseDirectories(logger)
					.Select(x => DirectoryReference.Combine(x, directory))
					.FirstOrDefault(x => DirectoryReference.Exists(x));
		}

		/// <summary>
		/// Takes a project name (e.g "ShooterGame") or path and attempt to find the existing uproject file in the base directories
		/// </summary>
		/// <param name="project">Project to search, either a name or a .uproject path</param>
		/// <param name="logger"></param>
		/// <returns>A FileReference to an existing .uproject file, otherwise null</returns>
		public static FileReference? FindProjectFile(string project, ILogger logger)
		{
			// Handle absolute paths, or relative paths from the current working directory
			if (File.Exists(project))
			{
				return new FileReference(project);
			}

			if (Path.IsPathFullyQualified(project))
			{
				// Absolute path not found, return null instead of searching
				return null;
			}

			string projectName = Path.GetFileNameWithoutExtension(project);

			// Search known .uprojects by name, then as relative path, then relative path for Project/Project.uproject
			return EnumerateProjectFiles(logger).FirstOrDefault(x => String.Equals(x.GetFileNameWithoutExtension(), projectName, StringComparison.OrdinalIgnoreCase)) ??
				FindRelativeFileReference(project, logger) ??
				FindRelativeFileReference(Path.Combine(projectName, $"{projectName}.uproject"), logger);
		}

		/// <summary>
		/// Checks if a given project is a native project
		/// </summary>
		/// <param name="projectFile">The project file to check</param>
		/// <param name="logger"></param>
		/// <returns>True if the given project is a native project</returns>
		public static bool IsNativeProject(FileReference projectFile, ILogger logger)
		{
			EnumerateProjectFiles(logger);
			return s_cachedProjectFiles!.Contains(projectFile);
		}
	}
}

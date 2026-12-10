// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Linq;
using UnrealBuildBase.DirectoryScanning;

namespace UnrealBuildBase
{
	/// <summary>
	/// Shared-library plugin functionality. Not intended as a base-class, name is misleading.
	/// </summary>
	public static class PluginsBase
	{
		/// <summary>
		/// Cache of plugin filenames under each directory
		/// </summary>
		static ConcurrentDictionary<DirectoryReference, Lazy<List<FileReference>>> s_pluginFileCache = new();

		/// <summary>
		/// Cache of all UBT plugins that have been built.  When generating projects, there is a good chance that a UBT project
		/// might need to be rebuilt.
		/// </summary>
		static readonly Dictionary<FileReference, FileReference> s_ubtPluginFileCache = [];

		/// <summary>
		/// Runs the plugin search, saving its results between processes
		/// </summary>
		private static readonly Lazy<IDirectoryScanner> s_pluginScanner = new(() => DirectoryScanner.CreateDefault(Log.Logger));

		/// <summary>
		/// Invalidate cached plugin data so that we can pickup new things
		/// Warning: Will make subsequent plugin lookups and directory scans slow until the caches are repopulated
		/// </summary>
		[SuppressMessage("Naming", "CA1707:Identifiers should not contain underscores", Justification = "The _SLOW suffix warns callers about the cost")]
		public static void InvalidateCache_SLOW()
		{
			s_pluginFileCache = new();
			DirectoryItem.ResetAllCachedInfo_SLOW();
		}

		/// <summary>
		/// Enumerates all the plugin files available to the given project
		/// </summary>
		/// <param name="projectFile">Path to the project file</param>
		/// <returns>List of project files</returns>
		public static List<FileReference> EnumeratePlugins(FileReference? projectFile)
		{
			List<DirectoryReference> baseDirs = [.. Unreal.GetExtensionDirs(Unreal.EngineDirectory, "Plugins")];
			if (projectFile != null)
			{
				baseDirs.AddRange(Unreal.GetExtensionDirs(projectFile.Directory, "Plugins"));
				baseDirs.AddRange(Unreal.GetExtensionDirs(projectFile.Directory, "Mods"));
			}
			return [.. baseDirs.SelectMany(x => EnumeratePlugins(x))];
		}

		/// <summary>
		/// Find paths to all the plugins under a given parent directory (recursively). The result is saved under the engine's
		/// Intermediate directory, and later processes reuse it until a directory the search listed changes.
		/// </summary>
		/// <param name="parentDirectory">Parent directory to look in. Plugins will be found in any *subfolders* of this directory.</param>
		public static List<FileReference> EnumeratePlugins(DirectoryReference parentDirectory)
		{
			return s_pluginFileCache.GetOrAdd(parentDirectory, new Lazy<List<FileReference>>(() =>
			{
				DirectoryItem parentDirectoryItem = DirectoryItem.GetItemByDirectoryReference(parentDirectory);
				if (!parentDirectoryItem.Exists)
				{
					return [];
				}

				// The scanner sorts the plugins, so that their order is deterministic; otherwise response files would change with each build
				return [.. s_pluginScanner.Value.Scan("Plugins", parentDirectory, scan =>
				{
					scan.AddListedDirectory(parentDirectory);
					ParallelQueue queue = new();
					EnumeratePluginsInternal(parentDirectoryItem, queue, scan);
					queue.Drain();
				}).GetSortedFiles()];
			})).Value;
		}

		/// <summary>
		/// Find paths to all the plugins under a given parent directory (recursively)
		/// </summary>
		/// <param name="parentDirectory">Parent directory to look in. Plugins will be found in any *subfolders* of this directory.</param>
		/// <param name="queue">Queue for tasks to be executed</param>
		/// <param name="scan">Records the directories whose listings were read, and the .uplugin files found</param>
		static void EnumeratePluginsInternal(DirectoryItem parentDirectory, ParallelQueue queue, DirectoryScan scan)
		{
			foreach (DirectoryItem childDirectory in parentDirectory.EnumerateDirectories())
			{
				bool searchSubDirectories = true;
				scan.AddListedDirectory(childDirectory.Location);
				foreach (FileItem pluginFile in childDirectory.EnumerateFiles())
				{
					if (pluginFile.HasExtension(".uplugin"))
					{
						scan.AddFile(pluginFile.Location);
						searchSubDirectories = false;
					}
					else if (pluginFile.Name == ".ubtignore")
					{
						searchSubDirectories = false;
					}
				}

				if (searchSubDirectories)
				{
					queue.Enqueue(() => EnumeratePluginsInternal(childDirectory, queue, scan));
				}
			}
		}

		/// <summary>
		/// Enumerates all the UBT plugin files available to the given project
		/// </summary>
		/// <param name="projectFile">Path to the project file</param>
		/// <returns>The collection of UBT project files</returns>
		public static List<FileReference> EnumerateUbtPlugins(FileReference? projectFile)
		{
			List<DirectoryReference> pluginDirectories =
			[
				.. Unreal.GetExtensionDirs(Unreal.EngineDirectory, "Build"),
				.. Unreal.GetExtensionDirs(Unreal.EngineDirectory, "Source"),
				.. Unreal.GetExtensionDirs(Unreal.EngineDirectory, "Plugins"),
			];
			if (projectFile != null)
			{
				pluginDirectories.AddRange(Unreal.GetExtensionDirs(projectFile.Directory, "Build"));
				pluginDirectories.AddRange(Unreal.GetExtensionDirs(projectFile.Directory, "Source"));
				pluginDirectories.AddRange(Unreal.GetExtensionDirs(projectFile.Directory, "Plugins"));
				pluginDirectories.AddRange(Unreal.GetExtensionDirs(projectFile.Directory, "Mods"));
			}
			Rules.Populate(pluginDirectories);
			List<FileReference> plugins = Rules.Get(pluginDirectories, Rules.RulesFileType.UbtPlugin);
			return plugins;
		}

		/// <summary>
		/// Build the given collection of plugins
		/// </summary>
		/// <param name="projectFile">Path to the project file</param>
		/// <param name="foundPlugins">Collection of plugins to build</param>
		/// <param name="customGlobalProperties">Additional MSBuild global properties to set while building the plugins</param>
		/// <param name="logger">Logger for output</param>
		/// <param name="plugins">Collection of built plugins</param>
		/// <returns>True if the plugins compiled</returns>
		public static bool BuildUbtPlugins(FileReference? projectFile, IEnumerable<FileReference> foundPlugins,
			IReadOnlyDictionary<string, IEnumerable<string>>? customGlobalProperties, ILogger logger, out (FileReference ProjectFile, FileReference TargetAssembly)[]? plugins)
		{
			return BuildUbtPlugins(projectFile, foundPlugins, Unreal.EngineDirectory, Unreal.IsEngineInstalled(), customGlobalProperties, logger, out plugins);
		}

		/// <summary>
		/// Build the given collection of plugins
		/// </summary>
		/// <param name="projectFile">Path to the project file</param>
		/// <param name="foundPlugins">Collection of plugins to build</param>
		/// <param name="engineDirectory">Engine directory</param>
		/// <param name="isEngineInstalled">Whether the engine is installed, so its plugins are prebuilt</param>
		/// <param name="customGlobalProperties">Additional MSBuild global properties to set while building the plugins</param>
		/// <param name="logger">Logger for output</param>
		/// <param name="plugins">Collection of built plugins</param>
		/// <returns>True if the plugins compiled</returns>
		internal static bool BuildUbtPlugins(FileReference? projectFile, IEnumerable<FileReference> foundPlugins, DirectoryReference engineDirectory, bool isEngineInstalled,
			IReadOnlyDictionary<string, IEnumerable<string>>? customGlobalProperties, ILogger logger, out (FileReference ProjectFile, FileReference TargetAssembly)[]? plugins)
		{
			lock (s_ubtPluginFileCache)
			{

				bool buildSuccess = true;
				plugins = null;

				// Collect the list of plugins already build
				List<FileReference> built = [.. foundPlugins.Where(p => s_ubtPluginFileCache.ContainsKey(p))];

				// Collect the list of plugins not build
				List<FileReference> notBuilt = [.. foundPlugins.Where(p => !s_ubtPluginFileCache.ContainsKey(p))];

				// If we have anything left to build, then build it
				if (notBuilt.Count > 0)
				{
					// Other processes in this workspace check and write the same build records
					using IDisposable buildMutex = SingleInstanceMutex.Acquire(GlobalSingleInstanceMutex.GetUniqueMutexForPath("UnrealBuildTool_BuildUbtPlugins", Unreal.RootDirectory));

					if (isEngineInstalled)
					{
						buildSuccess = BuildUbtPluginsInternal(PluginSet.EngineOnly, projectFile, engineDirectory, built, notBuilt, customGlobalProperties, logger);
						buildSuccess &= BuildUbtPluginsInternal(PluginSet.ProjectOnly, projectFile, engineDirectory, built, notBuilt, customGlobalProperties, logger);
					}
					else
					{
						buildSuccess =
							BuildUbtPluginsInternal(PluginSet.Both, projectFile, engineDirectory, built, notBuilt, customGlobalProperties, logger);
					}
				}

				plugins = [.. built.Where(p => s_ubtPluginFileCache.ContainsKey(p)).Select(p => (p, s_ubtPluginFileCache[p])).OrderBy(x => x.p.FullName)];
				return buildSuccess;
			}
		}

		private enum PluginSet
		{
			EngineOnly,
			ProjectOnly,
			Both,
		}

		private static bool BuildUbtPluginsInternal(PluginSet pluginSet, FileReference? projectFile, DirectoryReference engineDirectory,
			List<FileReference> built, IEnumerable<FileReference> notBuilt, IReadOnlyDictionary<string, IEnumerable<string>>? customGlobalProperties, ILogger logger)
		{
			// Collect the work to be done
			IEnumerable<FileReference>? toBuild = null;
			List<DirectoryReference> baseDirectories = [];
			CompileScriptModule.BuildFlags buildFlags = CompileScriptModule.BuildFlags.UseBuildRecords;
			switch (pluginSet)
			{
				case PluginSet.EngineOnly:
					baseDirectories.Add(engineDirectory);
					buildFlags |= CompileScriptModule.BuildFlags.NoCompile | CompileScriptModule.BuildFlags.OnlyGivenProjects;
					toBuild = notBuilt.Where(p => p.IsUnderDirectory(engineDirectory));
					break;
				case PluginSet.ProjectOnly:
					if (projectFile != null)
					{
						baseDirectories.Add(projectFile.Directory);
						toBuild = notBuilt.Where(p => !p.IsUnderDirectory(engineDirectory));
					}
					break;
				case PluginSet.Both:
					baseDirectories.Add(engineDirectory);
					if (projectFile != null)
					{
						baseDirectories.Add(projectFile.Directory);
					}
					toBuild = notBuilt;
					break;
			}

			// Just return if there is nothing
			if (toBuild == null || !toBuild.Any() || baseDirectories.Count == 0)
			{
				return true;
			}

			// Build the things needing to be built
			HashSet<FileReference> pluginsToBuild = [.. toBuild];
			Dictionary<FileReference, CsProjBuildRecordEntry> builtPlugins =
				CompileScriptModule.Build(Rules.RulesFileType.UbtPlugin, pluginsToBuild,
				baseDirectories, customGlobalProperties, buildFlags, out bool buildSuccess, logger);

			// Without compiling, Build returns nothing for a plugin with no record or no built assembly, so build those
			if (buildFlags.HasFlag(CompileScriptModule.BuildFlags.NoCompile))
			{
				HashSet<FileReference> notPrebuiltPlugins = [.. pluginsToBuild.Where(x => !builtPlugins.ContainsKey(x))];
				if (notPrebuiltPlugins.Count > 0)
				{
					Dictionary<FileReference, CsProjBuildRecordEntry> compiledPlugins =
						CompileScriptModule.Build(Rules.RulesFileType.UbtPlugin, notPrebuiltPlugins,
						baseDirectories, customGlobalProperties, CompileScriptModule.BuildFlags.UseBuildRecords, out bool compileSuccess, logger);
					bool allTargetsExist = true;
					foreach (KeyValuePair<FileReference, CsProjBuildRecordEntry> compiledPlugin in compiledPlugins)
					{
						// An installed engine treats its own records as valid without checking them, so a record whose assembly is missing comes back here without a compile
						FileReference targetPath = CompileScriptModule.GetTargetPath(compiledPlugin);
						if (FileReference.Exists(targetPath))
						{
							builtPlugins.Add(compiledPlugin.Key, compiledPlugin.Value);
						}
						else
						{
							if (compileSuccess)
							{
								logger.LogError("UBT plugin {Plugin} has a build record but no assembly at {TargetPath}", compiledPlugin.Key, targetPath);
							}
							allTargetsExist = false;
						}
					}
					buildSuccess &= compileSuccess && allTargetsExist;
				}
			}

			// Add any built plugins back into the cache
			foreach (KeyValuePair<FileReference, CsProjBuildRecordEntry> builtPlugin in builtPlugins)
			{
				built.Add(builtPlugin.Key);
				s_ubtPluginFileCache.Add(builtPlugin.Key, CompileScriptModule.GetTargetPath(builtPlugin));
			}
			return buildSuccess;
		}
	}
}

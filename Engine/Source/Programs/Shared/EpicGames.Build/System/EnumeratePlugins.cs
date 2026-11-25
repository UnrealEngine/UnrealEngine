// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Linq;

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
		/// Find paths to all the plugins under a given parent directory (recursively)
		/// </summary>
		/// <param name="parentDirectory">Parent directory to look in. Plugins will be found in any *subfolders* of this directory.</param>
		public static List<FileReference> EnumeratePlugins(DirectoryReference parentDirectory)
		{
			return s_pluginFileCache.GetOrAdd(parentDirectory, new Lazy<List<FileReference>>(() =>
			{
				List<FileReference> fileNames = [];

				DirectoryItem parentDirectoryItem = DirectoryItem.GetItemByDirectoryReference(parentDirectory);
				if (parentDirectoryItem.Exists)
				{
					ParallelQueue queue = new();
					EnumeratePluginsInternal(parentDirectoryItem, fileNames, queue);
					queue.Drain();
				}

				// Sort the filenames to ensure that the plugin order is deterministic; otherwise response files will change with each build.
				fileNames.Sort();
				return fileNames;
			})).Value;
		}

		/// <summary>
		/// Find paths to all the plugins under a given parent directory (recursively)
		/// </summary>
		/// <param name="parentDirectory">Parent directory to look in. Plugins will be found in any *subfolders* of this directory.</param>
		/// <param name="fileNames">List of filenames. Will have all the discovered .uplugin files appended to it.</param>
		/// <param name="queue">Queue for tasks to be executed</param>
		static void EnumeratePluginsInternal(DirectoryItem parentDirectory, List<FileReference> fileNames, ParallelQueue queue)
		{
			foreach (DirectoryItem childDirectory in parentDirectory.EnumerateDirectories())
			{
				bool searchSubDirectories = true;
				foreach (FileItem pluginFile in childDirectory.EnumerateFiles())
				{
					if (pluginFile.HasExtension(".uplugin"))
					{
						lock (fileNames)
						{
							fileNames.Add(pluginFile.Location);
						}
						searchSubDirectories = false;
					}
					else if (pluginFile.Name == ".ubtignore")
					{
						searchSubDirectories = false;
					}
				}

				if (searchSubDirectories)
				{
					queue.Enqueue(() => EnumeratePluginsInternal(childDirectory, fileNames, queue));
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

					if (Unreal.IsEngineInstalled())
					{
						buildSuccess = BuildUbtPluginsInternal(PluginSet.EngineOnly, projectFile, built, notBuilt, customGlobalProperties, logger);
						buildSuccess |= BuildUbtPluginsInternal(PluginSet.ProjectOnly, projectFile, built, notBuilt, customGlobalProperties, logger);
					}
					else
					{
						buildSuccess =
							BuildUbtPluginsInternal(PluginSet.Both, projectFile, built, notBuilt, customGlobalProperties, logger);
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

		private static bool BuildUbtPluginsInternal(PluginSet pluginSet, FileReference? projectFile,
			List<FileReference> built, IEnumerable<FileReference> notBuilt, IReadOnlyDictionary<string, IEnumerable<string>>? customGlobalProperties, ILogger logger)
		{
			// Collect the work to be done
			IEnumerable<FileReference>? toBuild = null;
			List<DirectoryReference> baseDirectories = [];
			CompileScriptModule.BuildFlags buildFlags = CompileScriptModule.BuildFlags.UseBuildRecords;
			switch (pluginSet)
			{
				case PluginSet.EngineOnly:
					baseDirectories.Add(Unreal.EngineDirectory);
					buildFlags |= CompileScriptModule.BuildFlags.NoCompile | CompileScriptModule.BuildFlags.ErrorOnMissingTarget;
					toBuild = notBuilt.Where(p => p.IsUnderDirectory(Unreal.EngineDirectory));
					break;
				case PluginSet.ProjectOnly:
					if (projectFile != null)
					{
						baseDirectories.Add(projectFile.Directory);
						toBuild = notBuilt.Where(p => !p.IsUnderDirectory(Unreal.EngineDirectory));
					}
					break;
				case PluginSet.Both:
					baseDirectories.Add(Unreal.EngineDirectory);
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
			bool buildSuccess = true;
			Dictionary<FileReference, CsProjBuildRecordEntry>? builtPlugins =
				CompileScriptModule.Build(Rules.RulesFileType.UbtPlugin, [.. notBuilt],
				baseDirectories, customGlobalProperties, CompileScriptModule.BuildFlags.UseBuildRecords, out buildSuccess, logger);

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

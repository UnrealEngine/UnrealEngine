// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;
using UnrealBuildBase.DirectoryScanning;

namespace UnrealBuildBase
{
	public static class Rules
	{
		/// <summary>
		/// Enum for types of rules files. Should match extensions in RulesFileExtensions.
		/// </summary>
		public enum RulesFileType
		{
			/// <summary>
			/// .build.cs files
			/// </summary>
			Module,

			/// <summary>
			/// .target.cs files
			/// </summary>
			Target,

			/// <summary>
			/// .automation.csproj files
			/// </summary>
			AutomationModule,

			/// <summary>
			/// .ubtplugin.csproj files
			/// </summary>
			UbtPlugin,
		}

		/// <summary>
		/// Whether <see cref="Populate(IEnumerable{DirectoryReference})"/> saves its searches between processes. Off unless a
		/// program turns it on as it starts, since checking a saved search costs more than searching directories that the
		/// process has already listed, as UnrealBuildTool lists the engine's and the project's in the background as it starts.
		/// </summary>
		public static bool SaveSearches { get; set; }

		/// <summary>
		/// Finds every rules file of a given type. Directory scans are cached across calls until
		/// <see cref="InvalidateRulesFileCache"/> is called for the directory, and when <see cref="SaveSearches"/> is on, the
		/// scans of the engine's and the games' Source and Source/Programs folders are saved between processes, as
		/// <see cref="Populate(IEnumerable{DirectoryReference})"/> does.
		/// </summary>
		/// <param name="rulesFileType">The type of rules file to find</param>
		/// <param name="gameFolders">Project directories to search, or null for none</param>
		/// <param name="foreignPlugins">Descriptors of plugins outside the engine and the projects, or null for none</param>
		/// <param name="additionalSearchPaths">
		/// Further directories to search as given, skipping any that don't exist, or null for none
		/// </param>
		/// <param name="includeEngine">Whether to search under the Engine directory</param>
		/// <param name="includeTempTargets">
		/// Whether to search each project's Intermediate/Source, where UAT generates targets for content-only projects
		/// that need compiling to include plugins. Ignored for script modules
		/// </param>
		/// <returns>The rules files found, sorted and without duplicates</returns>
		public static List<FileReference> FindAllRulesSourceFiles(
			RulesFileType rulesFileType,
			List<DirectoryReference>? gameFolders,
			List<FileReference>? foreignPlugins,
			List<DirectoryReference>? additionalSearchPaths,
			bool includeEngine = true,
			bool includeTempTargets = true)
		{
			(List<DirectoryReference> rootDirectories, List<DirectoryReference> otherDirectories) = rulesFileType switch
			{
				RulesFileType.AutomationModule => GetScriptModuleDirectories(gameFolders, foreignPlugins, includeEngine),
				_ => GetRulesDirectories(gameFolders, foreignPlugins, includeEngine, includeTempTargets),
			};

			if (additionalSearchPaths != null)
			{
				otherDirectories.AddRange(additionalSearchPaths.Where(x => x != null && DirectoryReference.Exists(x)));
			}

			Populate(rootDirectories);
			PopulateWithoutSaving(otherDirectories);
			List<FileReference> files = Get([.. rootDirectories, .. otherDirectories], rulesFileType);
			DistinctSortedList(files); // Seems like same path is added multiple times and Get is not removing dups, just sorting
			return files;
		}

		/// <summary>
		/// Module, target and UBT plugin rules are looked for anywhere under a Source folder, and in plugins' Tests folders.
		/// The engine's and the games' Source folders are returned apart from the rest, which are many small folders.
		/// </summary>
		private static (List<DirectoryReference> RootDirectories, List<DirectoryReference> OtherDirectories) GetRulesDirectories(
			List<DirectoryReference>? gameDirectories,
			List<FileReference>? foreignPlugins,
			bool includeEngine,
			bool includeTempTargets)
		{
			List<DirectoryReference> rootDirectories = [];
			List<DirectoryReference> directories = [];

			// Engine/Source and Engine/{Platforms,Restricted}/.../Source
			if (includeEngine)
			{
				rootDirectories.AddRange(Unreal.GetExtensionDirs(Unreal.EngineDirectory, "Source"));
			}

			// {Engine,<Game>}/.../Plugins/.../<Plugin>/{Source,Tests}
			foreach (DirectoryReference pluginDirectory in FindPluginDirectories(gameDirectories, includeEngine))
			{
				directories.Add(DirectoryReference.Combine(pluginDirectory, "Source"));
				directories.Add(DirectoryReference.Combine(pluginDirectory, "Tests"));
			}

			// <Foreign plugin>/Source
			if (foreignPlugins != null)
			{
				foreach (FileReference foreignPlugin in foreignPlugins)
				{
					directories.Add(DirectoryReference.Combine(foreignPlugin.Directory, "Source"));
				}
			}

			// <Game>/Source and <Game>/{Platforms,Restricted}/.../Source
			if (gameDirectories != null)
			{
				foreach (DirectoryReference gameDirectory in gameDirectories)
				{
					rootDirectories.AddRange(Unreal.GetExtensionDirs(gameDirectory, "Source"));

					// <Game>/Intermediate/Source, for the targets UAT generates
					if (includeTempTargets)
					{
						DirectoryReference gameIntermediateSourceDirectory = DirectoryReference.Combine(gameDirectory, "Intermediate", "Source");
						directories.Add(gameIntermediateSourceDirectory);
					}
				}
			}

			return (rootDirectories, directories);
		}

		/// <summary>
		/// Script modules are only looked for in Source/Programs folders and plugins' Build folders, so that finding them
		/// doesn't walk every module's source. The Source/Programs folders are returned apart from the plugins' folders,
		/// which are many and small.
		/// </summary>
		private static (List<DirectoryReference> RootDirectories, List<DirectoryReference> OtherDirectories) GetScriptModuleDirectories(
			List<DirectoryReference>? gameDirectories,
			List<FileReference>? foreignPlugins,
			bool includeEngine)
		{
			List<DirectoryReference> sourceDirectories = [];
			// Engine/Source and Engine/{Platforms,Restricted}/.../Source
			if (includeEngine)
			{
				sourceDirectories.AddRange(Unreal.GetExtensionDirs(Unreal.EngineDirectory, "Source"));
			}
			// <Game>/Source and <Game>/{Platforms,Restricted}/.../Source
			if (gameDirectories != null)
			{
				sourceDirectories.AddRange(gameDirectories.SelectMany(x => Unreal.GetExtensionDirs(x, "Source")));
			}

			// {Engine,<Game>}/Source/Programs and {Engine,<Game>}/{Platforms,Restricted}/.../Source/Programs
			List<DirectoryReference> rootDirectories = [.. sourceDirectories.Select(x => DirectoryReference.Combine(x, "Programs"))];

			// {Engine,<Game>}/.../Plugins/.../<Plugin>/Build
			List<DirectoryReference> directories = [.. FindPluginDirectories(gameDirectories, includeEngine).Select(x => DirectoryReference.Combine(x, "Build"))];

			// <Foreign plugin>/Build
			if (foreignPlugins != null)
			{
				directories.AddRange(foreignPlugins.Select(x => DirectoryReference.Combine(x.Directory, "Build")));
			}
			return (rootDirectories, directories);
		}

		/// <summary>
		/// The directory of every plugin in the Plugins folders of the engine, the games and their extensions
		/// </summary>
		private static List<DirectoryReference> FindPluginDirectories(List<DirectoryReference>? gameDirectories, bool includeEngine)
		{
			List<DirectoryReference> rootDirectories = [];
			if (includeEngine)
			{
				rootDirectories.AddRange(Unreal.GetExtensionDirs(Unreal.EngineDirectory));
			}
			if (gameDirectories != null)
			{
				rootDirectories.AddRange(gameDirectories.SelectMany(x => Unreal.GetExtensionDirs(x)));
			}

			// {Engine,<Game>}/.../Plugins/.../<Plugin>
			List<DirectoryReference> pluginDirectories = [];
			Parallel2.ForEach(rootDirectories, (rootFolder) =>
			{
				DirectoryReference pluginsFolder = DirectoryReference.Combine(rootFolder, "Plugins");
				foreach (FileReference pluginFile in PluginsBase.EnumeratePlugins(pluginsFolder))
				{
					lock (pluginDirectories)
					{
						pluginDirectories.Add(pluginFile.Directory);
					}
				}
			});
			return pluginDirectories;
		}

		/// <summary>
		/// Invalidate the cache for the givcen directory
		/// </summary>
		/// <param name="directoryPath">Directory to invalidate</param>
		public static void InvalidateRulesFileCache(string directoryPath)
		{
			DirectoryReference dirRef = new(directoryPath);
			s_rootLock.EnterWriteLock();
			try
			{
				Directory? dir = FindDirectory(dirRef, false);
				if (dir != null)
				{
					dir._isScanned = false;
					dir._files = null;
					dir._subDirectories = null;
				}
			}
			finally
			{
				s_rootLock.ExitWriteLock();
			}
			DirectoryLookupCache.InvalidateCachedDirectory(dirRef);
		}

		class Files
		{
			public List<FileReference> ModuleRules = [];
			public List<FileReference> TargetRules = [];
			public List<FileReference> AutomationModules = [];
			public List<FileReference> UbtPlugins = [];
		}

		class Directory
		{
			internal Files? _files;
			internal Dictionary<string, Directory>? _subDirectories;
			internal bool _isScanned;
		}
		static readonly Directory s_root = new();
		static readonly ReaderWriterLockSlim s_rootLock = new();

		static Directory? FindDirectory(DirectoryReference dirRef, bool createIfNotFound)
		{
			string[] parts = dirRef.FullName.Split(Path.DirectorySeparatorChar);

			Directory parentDir = s_root;
			for (int i = 0; i != parts.Length; ++i)
			{
				parentDir._subDirectories ??= new(FileSystemReference.Comparer);
				if (!parentDir._subDirectories.TryGetValue(parts[i], out Directory? dir))
				{
					if (!createIfNotFound)
					{
						return null;
					}
					dir = new Directory();
					parentDir._subDirectories[parts[i]] = dir;
				}
				parentDir = dir;
			}

			return parentDir;
		}

		/// <summary>
		/// Populate rule files from provided directories. When <see cref="SaveSearches"/> is on, the search of each directory
		/// is saved under the engine's Intermediate directory, and later processes reuse it until a directory the search
		/// listed changes.
		/// </summary>
		/// <param name="dirs">Directories to traverse</param>
		/// <remarks>
		/// Each directory's search is saved in its own file, so use <see cref="PopulateWithoutSaving"/> for many small
		/// directories, such as each plugin's Source folder.
		/// </remarks>
		public static void Populate(IEnumerable<DirectoryReference> dirs) => Populate(dirs, SaveSearches ? s_scanner.Value : s_uncachedScanner);

		/// <summary>
		/// Populate rule files from provided directories, searching each one with the given scanner.
		/// </summary>
		/// <param name="dirs">Directories to traverse</param>
		/// <param name="scanner">Scanner for the search of each directory</param>
		internal static void Populate(IEnumerable<DirectoryReference> dirs, IDirectoryScanner scanner)
		{
			s_rootLock.EnterWriteLock();
			try
			{
				List<(DirectoryReference Directory, Directory Node)> candidates = [];
				foreach (DirectoryReference dirRef in dirs.Distinct())
				{
					Directory dir = FindDirectory(dirRef, true)!;
					if (dir._isScanned)
					{
						continue;
					}

					if (!DirectoryItem.GetItemByDirectoryReference(dirRef).Exists)
					{
						dir._isScanned = true;
					}
					else
					{
						candidates.Add((dirRef, dir));
					}
				}

				// Read together, since reading a saved search checks the write time of every directory it listed
				DirectoryScan?[] savedScans = new DirectoryScan?[candidates.Count];
				Parallel2.For(0, candidates.Count, idx =>
				{
					if (scanner.TryGetSavedScan("Rules", candidates[idx].Directory, out DirectoryScan? savedScan))
					{
						savedScans[idx] = savedScan;
					}
				});

				List<(DirectoryReference Directory, DirectoryScan Scan)> searches = [];
				for (int idx = 0; idx < candidates.Count; idx++)
				{
					// A saved search added to the tree for an earlier directory can cover this one
					if (candidates[idx].Node._isScanned)
					{
						continue;
					}

					if (savedScans[idx] is DirectoryScan savedScan)
					{
						AddToTree(savedScan, [candidates[idx].Directory]);
					}
					else
					{
						searches.Add((candidates[idx].Directory, new DirectoryScan()));
					}
				}

				// Searched together rather than one after another, since most are small, and saved together too, since each
				// save reads the write time of every directory its search listed
				Search(searches);
				Parallel2.ForEach(searches, x => scanner.SaveScan("Rules", x.Directory, x.Scan));
				foreach ((DirectoryReference dirRef, DirectoryScan scan) in searches)
				{
					AddToTree(scan, [dirRef]);
				}
			}
			finally
			{
				s_rootLock.ExitWriteLock();
			}
		}

		/// <summary>
		/// Populate rule files from provided directories, searching them together without saving the result.
		/// </summary>
		/// <param name="dirs">Directories to traverse</param>
		public static void PopulateWithoutSaving(IEnumerable<DirectoryReference> dirs)
		{
			s_rootLock.EnterWriteLock();
			try
			{
				List<DirectoryReference> unscannedDirs = [.. dirs.Distinct().Where(x => !FindDirectory(x, true)!._isScanned)];
				if (unscannedDirs.Count > 0)
				{
					DirectoryScan scan = new();
					Search([.. unscannedDirs.Select(x => (x, scan))]);
					AddToTree(scan, unscannedDirs);
				}
			}
			finally
			{
				s_rootLock.ExitWriteLock();
			}
		}

		/// <summary>
		/// Get all rule files of type. Requires populate to have been run for this to work
		/// </summary>
		/// <param name="dirs">Directories to traverse</param>
		/// <param name="type">Type to return</param>
		/// <returns></returns>
		public static List<FileReference> Get(IEnumerable<DirectoryReference> dirs, RulesFileType type)
		{
			s_rootLock.EnterReadLock();
			try
			{
				List<FileReference> files = [];
				foreach (DirectoryReference dirRef in dirs)
				{
					Directory? dir = FindDirectory(dirRef, false);
					if (dir != null)
					{
						GetRecursively(files, dir, type);
					}
				}
				files.Sort(static (a, b) => a.CompareTo(b));
				return files;
			}
			catch (Exception)
			{
				throw;
			}
			finally
			{
				s_rootLock.ExitReadLock();
			}
		}

		private static void DistinctSortedList(List<FileReference> files)
		{
			if (files.Count <= 1)
			{
				return;
			}

			int write = 1;
			FileReference prev = files[0];

			for (int i = 1; i < files.Count; i++)
			{
				FileReference x = files[i];
				if (x != prev)
				{
					files[write++] = x;
					prev = x;
				}
			}

			if (write < files.Count)
			{
				files.RemoveRange(write, files.Count - write);
			}
		}

		private static void GetRecursively(List<FileReference> outFiles, Directory dir, RulesFileType type)
		{
			if (dir._files != null)
			{
				if (type == RulesFileType.Module)
				{
					outFiles.AddRange(dir._files.ModuleRules);
				}
				else if (type == RulesFileType.Target)
				{
					outFiles.AddRange(dir._files.TargetRules);
				}
				else if (type == RulesFileType.AutomationModule)
				{
					outFiles.AddRange(dir._files.AutomationModules);
				}
				else if (type == RulesFileType.UbtPlugin)
				{
					outFiles.AddRange(dir._files.UbtPlugins);
				}
				else
				{
					throw new Exception($"Unhandled rules type: {type}");
				}
			}
			if (dir._subDirectories != null)
			{
				foreach (KeyValuePair<string, Directory> kv in dir._subDirectories)
				{
					GetRecursively(outFiles, kv.Value, type);
				}
			}
		}

		/// <summary>
		/// Scanner for the searches that <see cref="Populate(IEnumerable{DirectoryReference})"/> saves
		/// </summary>
		private static readonly Lazy<IDirectoryScanner> s_scanner = new(() => DirectoryScanner.CreateDefault(Log.Logger));

		/// <summary>
		/// Scanner for <see cref="Populate(IEnumerable{DirectoryReference})"/> when <see cref="SaveSearches"/> is off
		/// </summary>
		private static readonly UncachedDirectoryScanner s_uncachedScanner = new();

		/// <summary>
		/// Adds what a search found to the tree. A directory that an earlier search covered keeps the files it found, and
		/// is the same for every search that covers it.
		/// </summary>
		/// <param name="scan">The directories the search listed and the rules files it found</param>
		/// <param name="dirs">Directories the search started from</param>
		private static void AddToTree(DirectoryScan scan, IEnumerable<DirectoryReference> dirs)
		{
			Dictionary<DirectoryReference, Directory> nodes = [];
			foreach (DirectoryReference dirRef in dirs)
			{
				nodes[dirRef] = FindDirectory(dirRef, true)!;
			}

			HashSet<DirectoryReference> coveredDirectories = [];
			foreach (DirectoryReference listedDirectory in scan.GetListedDirectories())
			{
				Directory dir = GetTreeDirectory(listedDirectory, nodes);
				if (dir._isScanned)
				{
					coveredDirectories.Add(listedDirectory);
				}
				dir._isScanned = true;
			}

			// Directories that overlap appear in the search more than once
			FileReference? previousFile = null;
			foreach (FileReference file in scan.GetSortedFiles())
			{
				if (file != previousFile && !coveredDirectories.Contains(file.Directory))
				{
					Directory dir = GetTreeDirectory(file.Directory, nodes);
					dir._files ??= new();
					if (file.HasExtension(".build.cs"))
					{
						dir._files.ModuleRules.Add(file);
					}
					else if (file.HasExtension(".target.cs"))
					{
						dir._files.TargetRules.Add(file);
					}
					else if (file.HasExtension(".automation.csproj"))
					{
						dir._files.AutomationModules.Add(file);
					}
					else if (file.HasExtension(".ubtplugin.csproj"))
					{
						dir._files.UbtPlugins.Add(file);
					}
				}
				previousFile = file;
			}
		}

		/// <summary>
		/// Finds a directory in the tree, creating it if it isn't there.
		/// </summary>
		/// <param name="dirRef">The directory</param>
		/// <param name="nodes">Directories already found, which must include one that holds this directory</param>
		/// <returns>The directory in the tree</returns>
		private static Directory GetTreeDirectory(DirectoryReference dirRef, Dictionary<DirectoryReference, Directory> nodes)
		{
			if (!nodes.TryGetValue(dirRef, out Directory? dir))
			{
				DirectoryReference? parentDirRef = dirRef.ParentDirectory;
				if (parentDirRef is null)
				{
					dir = FindDirectory(dirRef, true)!;
				}
				else
				{
					Directory parentDir = GetTreeDirectory(parentDirRef, nodes);
					parentDir._subDirectories ??= new(FileSystemReference.Comparer);
					string name = dirRef.GetDirectoryName();
					if (!parentDir._subDirectories.TryGetValue(name, out dir))
					{
						dir = new Directory();
						parentDir._subDirectories.Add(name, dir);
					}
				}
				nodes.Add(dirRef, dir);
			}
			return dir;
		}

		/// <summary>
		/// Searches directories for rules files, all in parallel.
		/// </summary>
		/// <param name="searches">
		/// Each directory to search, and what records the directories whose listings its search reads and the rules files it
		/// finds
		/// </param>
		private static void Search(IReadOnlyList<(DirectoryReference, DirectoryScan)> searches)
		{
			if (searches.Count > 0)
			{
				using ParallelQueue queue = new();
				foreach ((DirectoryReference dirRef, DirectoryScan scan) in searches)
				{
					queue.Enqueue(() => SearchRecursively(DirectoryItem.GetItemByDirectoryReference(dirRef), scan, queue));
				}
				queue.Drain();
			}
		}

		/// <summary>
		/// Searches a directory for rules files, and queues searches of the subdirectories that can hold more.
		/// </summary>
		/// <param name="dirItem">Directory to search</param>
		/// <param name="scan">Records the directories whose listings the search reads and the rules files it finds</param>
		/// <param name="queue">Queue for the searches of subdirectories</param>
		private static void SearchRecursively(DirectoryItem dirItem, DirectoryScan scan, ParallelQueue queue)
		{
			bool searchSubFolders = true;
			bool isPlugin = false;
			bool isCsProj = false;

			scan.AddListedDirectory(dirItem.Location);
			foreach (FileItem file in dirItem.EnumerateFiles())
			{
				if (file.HasExtension(".build.cs"))
				{
					scan.AddFile(file.Location);
					searchSubFolders = false;
				}
				else if (file.HasExtension(".target.cs"))
				{
					scan.AddFile(file.Location);
				}
				// UnrealEngine.CSharp.targets recognises plugin projects by these two suffixes as well, in IsUnrealPluginProject
				// and IsUnrealUbtPluginProject; keep them in sync
				else if (file.HasExtension(".automation.csproj"))
				{
					scan.AddFile(file.Location);
					searchSubFolders = false;
				}
				else if (file.HasExtension(".ubtplugin.csproj"))
				{
					scan.AddFile(file.Location);
					searchSubFolders = false;
				}
				else if (file.HasExtension(".uplugin"))
				{
					isPlugin = true;
					searchSubFolders = false;
				}
				else if (file.HasExtension(".csproj"))
				{
					isCsProj = true;
				}
				else if (file.Name == ".ubtignore")
				{
					searchSubFolders = false;
				}
			}

			void QueueSubDir(DirectoryItem subDirItem)
			{
				queue.Enqueue(() => SearchRecursively(subDirItem, scan, queue));
			}

			if (isPlugin)
			{
				if (dirItem.TryGetDirectory("Source", out DirectoryItem? sourceDirItem))
				{
					QueueSubDir(sourceDirItem);
				}
				if (dirItem.TryGetDirectory("Build", out DirectoryItem? buildDirItem))
				{
					QueueSubDir(buildDirItem);
				}
			}

			// If we didn't find anything to stop the search, search all the subdirectories too
			if (!searchSubFolders)
			{
				return;
			}

			foreach (DirectoryItem subDirectory in dirItem.EnumerateDirectories())
			{
				if (isCsProj)
				{
					if (subDirectory.Name == "bin" || subDirectory.Name == "obj") // Intermediate files.. we don't want to enter here
					{
						continue;
					}
				}
				else if (subDirectory.Name.StartsWith("__External", StringComparison.Ordinal)) // This is a bit annoying but version control likes to leave around these huuuge hierarchies of empty directories
				{
					//Console.WriteLine("Most likely leftovers: " + Directory.Location);
					continue;
				}
				//else if (subDirectory.Name == "Intermediate")
				//{
				//	Console.WriteLine("Most likely leftovers: " + Directory.Location);
				//}

				QueueSubDir(subDirectory);
			}
		}
	}
}

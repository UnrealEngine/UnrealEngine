// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading;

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
		/// Finds every rules file of a given type. Directory scans are cached across calls until
		/// <see cref="InvalidateRulesFileCache"/> is called for the directory.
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
			List<DirectoryReference> directories = rulesFileType switch
			{
				RulesFileType.AutomationModule => GetScriptModuleDirectories(gameFolders, foreignPlugins, includeEngine),
				_ => GetRulesDirectories(gameFolders, foreignPlugins, includeEngine, includeTempTargets),
			};

			if (additionalSearchPaths != null)
			{
				directories.AddRange(additionalSearchPaths.Where(x => x != null && DirectoryReference.Exists(x)));
			}

			Populate(directories);
			List<FileReference> files = Get(directories, rulesFileType);
			DistinctSortedList(files); // Seems like same path is added multiple times and Get is not removing dups, just sorting
			return files;
		}

		/// <summary>
		/// Module, target and UBT plugin rules are looked for anywhere under a Source folder, and in plugins' Tests folders
		/// </summary>
		private static List<DirectoryReference> GetRulesDirectories(
			List<DirectoryReference>? gameDirectories,
			List<FileReference>? foreignPlugins,
			bool includeEngine,
			bool includeTempTargets)
		{
			List<DirectoryReference> directories = [];

			// Engine/Source and Engine/{Platforms,Restricted}/.../Source
			if (includeEngine)
			{
				directories.AddRange(Unreal.GetExtensionDirs(Unreal.EngineDirectory, "Source"));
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
					directories.AddRange(Unreal.GetExtensionDirs(gameDirectory, "Source"));

					// <Game>/Intermediate/Source, for the targets UAT generates
					if (includeTempTargets)
					{
						DirectoryReference gameIntermediateSourceDirectory = DirectoryReference.Combine(gameDirectory, "Intermediate", "Source");
						directories.Add(gameIntermediateSourceDirectory);
					}
				}
			}

			return directories;
		}

		/// <summary>
		/// Script modules are only looked for in Source/Programs folders and plugins' Build folders, so that finding them
		/// doesn't walk every module's source
		/// </summary>
		private static List<DirectoryReference> GetScriptModuleDirectories(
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
			List<DirectoryReference> directories = [.. sourceDirectories.Select(x => DirectoryReference.Combine(x, "Programs"))];

			// {Engine,<Game>}/.../Plugins/.../<Plugin>/Build
			directories.AddRange(FindPluginDirectories(gameDirectories, includeEngine).Select(x => DirectoryReference.Combine(x, "Build")));

			// <Foreign plugin>/Build
			if (foreignPlugins != null)
			{
				directories.AddRange(foreignPlugins.Select(x => DirectoryReference.Combine(x.Directory, "Build")));
			}
			return directories;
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
		/// Populate rule files from provided directories
		/// </summary>
		/// <param name="dirs">Directories to traverse</param>
		public static void Populate(IEnumerable<DirectoryReference> dirs)
		{
			s_rootLock.EnterWriteLock();
			ParallelQueue? queue = null;
			try
			{
				foreach (DirectoryReference dirRef in dirs)
				{
					Directory dir = FindDirectory(dirRef, true)!;

					if (dir._isScanned)
					{
						continue;
					}

					dir._isScanned = true;
					queue ??= new();

					queue.Enqueue(() =>
					{
						DirectoryItem dirItem = DirectoryItem.GetItemByDirectoryReference(dirRef);
						PopulateRecursively(dirItem, dir, queue);
					});
				}
				queue?.Drain();
			}
			catch (Exception)
			{
				throw;
			}
			finally
			{
				queue?.Dispose();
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

		private static void PopulateRecursively(DirectoryItem dirItem, Directory dir, ParallelQueue queue)
		{
			bool searchSubFolders = true;
			bool isPlugin = false;
			bool isCsProj = false;

			foreach (FileItem file in dirItem.EnumerateFiles())
			{
				if (file.HasExtension(".build.cs"))
				{
					dir._files ??= new();
					dir._files.ModuleRules.Add(file.Location);
					searchSubFolders = false;
				}
				else if (file.HasExtension(".target.cs"))
				{
					dir._files ??= new();
					dir._files.TargetRules.Add(file.Location);
				}
				// UnrealEngine.CSharp.targets recognises plugin projects by these two suffixes as well, in IsUnrealPluginProject
				// and IsUnrealUbtPluginProject; keep them in sync
				else if (file.HasExtension(".automation.csproj"))
				{
					dir._files ??= new();
					dir._files.AutomationModules.Add(file.Location);
					searchSubFolders = false;
				}
				else if (file.HasExtension(".ubtplugin.csproj"))
				{
					dir._files ??= new();
					dir._files.UbtPlugins.Add(file.Location);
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

			bool checkExisting = dir._subDirectories != null;

			void QueueSubDir(DirectoryItem subDirItem)
			{
				if (checkExisting && dir._subDirectories!.TryGetValue(subDirItem.Name, out Directory? subDir))
				{
					if (subDir._isScanned)
					{
						return;
					}
				}
				else
				{
					subDir = new();
					dir._subDirectories ??= new(FileSystemReference.Comparer);
					dir._subDirectories.Add(subDirItem.Name, subDir);
				}
				subDir._isScanned = true;

				queue.Enqueue(() => PopulateRecursively(subDirItem, subDir, queue));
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

// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	static class SourceFileSearch
	{
		// Certain file types should never be added to project files. These extensions must all be lowercase.
		static readonly string[] s_defaultExcludedFileSuffixes =
		[
			".vcxproj",				// Visual Studio project files
			".vcxproj.filters",		// Visual Studio filter file
			".vcxproj.user",		// Visual Studio project user file
			".vcxproj.vspscc",		// Visual Studio source control state
			".sln",					// Visual Studio solution file
			".sdf",					// Visual Studio embedded symbol database file
			".suo",					// Visual Studio solution option files
			".sln.docstates.suo",	// Visual Studio temp file
			".tmp",					// Temp files used by P4 diffing (e.g. t6884t87698.tmp)
			".csproj",				// Visual Studio C# project files
			".userprefs",			// MonoDevelop project settings
			".ds_store",			// Mac Desktop Services Store hidden files
			".bin",					// Binary files
			Path.DirectorySeparatorChar + "do_not_delete.txt",		// Perforce placeholder file
		];

		// Default directory names to exclude. Must be lowercase.
		static readonly string[] s_defaultExcludedDirectorySuffixes =
		[
			Path.DirectorySeparatorChar + "intermediate",
			Path.DirectorySeparatorChar + "source" + Path.DirectorySeparatorChar + "thirdparty",
			Path.DirectorySeparatorChar + "third_party",
		];

		/// Finds mouse source files
		public static List<FileReference> FindModuleSourceFiles(FileReference moduleRulesFile, bool searchSubdirectories = true, HashSet<DirectoryReference>? searchedDirectories = null)
		{
			// The module's "base directory" is simply the directory where its xxx.Build.cs file is stored.  We'll always
			// harvest source files for this module in this base directory directory and all of its sub-directories.
			return SourceFileSearch.FindFiles(moduleRulesFile.Directory, subdirectoryNamesToExclude: null, searchSubdirectories: searchSubdirectories, searchedDirectories: searchedDirectories);
		}

		/// <summary>
		/// Fills in a project file with source files discovered in the specified list of paths
		/// </summary>
		/// <param name="directoryToSearch">Directory to search</param>
		/// <param name="subdirectoryNamesToExclude">Directory base names to ignore when searching subdirectories.  Can be null.</param>
		/// <param name="searchSubdirectories">True to include subdirectories, otherwise we only search the list of base directories</param>
		/// <param name="searchedDirectories">If non-null, is updated with a list of the directories searched</param>
		public static List<FileReference> FindFiles(DirectoryReference directoryToSearch, List<string>? subdirectoryNamesToExclude = null, bool searchSubdirectories = true, HashSet<DirectoryReference>? searchedDirectories = null)
		{
			return FindFiles(DirectoryItem.GetItemByDirectoryReference(directoryToSearch), subdirectoryNamesToExclude, searchSubdirectories, searchedDirectories);
		}
		public static List<FileReference> FindFiles2(IEnumerable<DirectoryReference> directoriesToSearch, List<string>? subdirectoryNamesToExclude = null, bool searchSubdirectories = true, HashSet<DirectoryReference>? searchedDirectories = null)
		{
			// Build a list of directory names that we don't want to search under. We always ignore intermediate directories.
			string[] excludedDirectorySuffixes;
			if (subdirectoryNamesToExclude == null)
			{
				excludedDirectorySuffixes = s_defaultExcludedDirectorySuffixes;
			}
			else
			{
				excludedDirectorySuffixes = [.. subdirectoryNamesToExclude.Select(x => $"{Path.DirectorySeparatorChar}{x}").Union(s_defaultExcludedDirectorySuffixes)];
			}

			// Find all the files
			List<FileReference> foundFiles = [];

			ParallelQueue queue = new();
			foreach (DirectoryReference dir in directoriesToSearch)
			{
				queue.Enqueue(() =>
				{
					DirectoryItem dirItem = DirectoryItem.GetItemByDirectoryReference(dir);
					if (searchSubdirectories)
					{
						FindFilesInternalRecursive(dirItem, excludedDirectorySuffixes, foundFiles, searchedDirectories, queue);
					}
					else
					{
						FindFilesInternal(dirItem, foundFiles, searchedDirectories, queue);
					}
				});
			}
			return foundFiles;
		}

		public static List<FileReference> FindFiles(DirectoryItem directoryToSearch, List<string>? subdirectoryNamesToExclude = null, bool searchSubdirectories = true, HashSet<DirectoryReference>? searchedDirectories = null)
		{
			// Build a list of directory names that we don't want to search under. We always ignore intermediate directories.
			string[] excludedDirectorySuffixes;
			if (subdirectoryNamesToExclude == null)
			{
				excludedDirectorySuffixes = s_defaultExcludedDirectorySuffixes;
			}
			else
			{
				excludedDirectorySuffixes = [.. subdirectoryNamesToExclude.Select(x => $"{Path.DirectorySeparatorChar}{x}").Union(s_defaultExcludedDirectorySuffixes)];
			}

			// Find all the files
			List<FileReference> foundFiles = [];
			if (searchSubdirectories)
			{
				FindFilesInternalRecursive(directoryToSearch, excludedDirectorySuffixes, foundFiles, searchedDirectories, null);
			}
			else
			{
				FindFilesInternal(directoryToSearch, foundFiles, searchedDirectories, null);
			}
			return foundFiles;
		}

		static bool FindFilesInternal(DirectoryItem directory, List<FileReference> foundFiles, HashSet<DirectoryReference>? searchedDirectories, ParallelQueue? queue)
		{
			if (queue != null && searchedDirectories != null)
			{
				lock (searchedDirectories)
				{
					searchedDirectories.Add(directory.Location);
				}
			}
			else
			{
				searchedDirectories?.Add(directory.Location);
			}

			List<FileReference> originalFoundFiles = foundFiles;
			if (queue != null)
			{
				foundFiles = [];
			}

			foreach (FileItem file in directory.EnumerateFiles())
			{
				// Ignore Mac resource fork files on non-HFS partitions
				if (file.Name.StartsWith("._", StringComparison.Ordinal))
				{
					continue;
				}

				if (IsExcluded(s_defaultExcludedFileSuffixes, file.Name))
				{
					continue;
				}

				if (file.Name == ".ubtignore")
				{
					return false;
				}

				foundFiles.Add(file.Location);
			}

			if (queue != null)
			{
				lock (originalFoundFiles)
				{
					originalFoundFiles.AddRange(foundFiles);
				}
			}

			return true;
		}

		static void FindFilesInternalRecursive(DirectoryItem directory, string[] excludedDirectorySuffixes, List<FileReference> foundFiles, HashSet<DirectoryReference>? searchedDirectories, ParallelQueue? queue)
		{
			if (!FindFilesInternal(directory, foundFiles, searchedDirectories, queue))
			{
				return;
			}

			foreach (DirectoryItem subDirectory in directory.EnumerateDirectories())
			{
				if (IsExcluded(excludedDirectorySuffixes, subDirectory.Location.FullName))
				{
					continue;
				}

				if (subDirectory.Name.StartsWith("__External", StringComparison.Ordinal))
				{
					continue;
				}

				if (queue != null)
				{
					queue.Enqueue(() => FindFilesInternalRecursive(subDirectory, excludedDirectorySuffixes, foundFiles, searchedDirectories, queue));
				}
				else
				{
					FindFilesInternalRecursive(subDirectory, excludedDirectorySuffixes, foundFiles, searchedDirectories, queue);
				}
			}
		}

		static bool IsExcluded(string[] excludeSuffixes, string testString)
		{
			foreach (string excludeSuffix in excludeSuffixes)
			{
				if (testString.EndsWith(excludeSuffix, FileSystemReference.Comparison))
				{
					return true;
				}
			}
			return false;
		}
	}
}

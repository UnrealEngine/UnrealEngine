// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
			"-verse.code-workspace",	// VProject Verse workspaces (<ProjectName>-Verse.code-workspace, All-Verse.code-workspace)
			".automation.csproj.props",	// Engine directory props file written next to automation projects
			".ubtplugin.csproj.props",	// Engine directory props file written next to UBT plugin projects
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
				FindFilesInternalRecursive(directoryToSearch, excludedDirectorySuffixes, foundFiles, searchedDirectories);
			}
			else
			{
				FindFilesInternal(directoryToSearch, foundFiles, searchedDirectories);
			}
			return foundFiles;
		}

		/// <summary>
		/// Gets the names of the files that project generators write into the folder of a primary project. Hand-written files can share their extensions, so the names are exact.
		/// </summary>
		/// <param name="primaryProjectNames">Names the primary project can have in this folder</param>
		/// <param name="directoryName">Name of the folder</param>
		/// <returns>Set of file names, compared case-insensitively</returns>
		public static HashSet<string> GetGeneratedPrimaryProjectFileNames(IEnumerable<string> primaryProjectNames, string directoryName)
		{
			HashSet<string> fileNames = new(FileSystemReference.Comparer)
			{
				".vsconfig",				// Visual Studio and Visual Studio workspace component list
				".ignore",					// Visual Studio Code ignore file
				"CMakeLists.txt",			// CMake
				"Makefile",					// Make
				$"{directoryName}.kdev4",	// KDevelop
			};
			foreach (string name in primaryProjectNames)
			{
				fileNames.Add($"{name}.slnx");						// Visual Studio solution
				fileNames.Add($"Automation_{name}.slnx");			// Visual Studio automation solution
				fileNames.Add($"DotNet_{name}.slnx");				// Visual Studio C# solution (-SplitDotNetSolution)
				fileNames.Add($"{name}.code-workspace");			// Visual Studio Code workspace
				fileNames.Add($"{name}.pro");						// QMake
				fileNames.Add($"{name}.workspace");					// CodeLite workspace
				fileNames.Add($"{name}CodeCompletionFolders.txt");	// CodeLite
				fileNames.Add($"{name}CodeLitePreProcessor.txt");	// CodeLite
				fileNames.Add($"{name}.wkst");						// Eddie
			}
			return fileNames;
		}

		/// <summary>
		/// Removes the files that project generators write into the folder of a primary project.
		/// </summary>
		/// <param name="files">Files found in the folder</param>
		/// <param name="directory">The folder, which holds the .uproject file</param>
		/// <param name="primaryProjectName">Name of the primary project that the current generation writes into this folder, or null if it writes it elsewhere</param>
		/// <returns>The files that are not generated</returns>
		public static List<FileReference> ExcludeGeneratedPrimaryProjectFiles(List<FileReference> files, DirectoryReference directory, string? primaryProjectName)
		{
			List<string> primaryProjectNames = [.. files.Where(x => x.Directory == directory && x.HasExtension(".uproject")).Select(x => x.GetFileNameWithoutExtension())];
			if (primaryProjectName != null)
			{
				primaryProjectNames.Add(primaryProjectName);
			}

			HashSet<string> generatedFileNames = GetGeneratedPrimaryProjectFileNames(primaryProjectNames, directory.GetDirectoryName());
			return [.. files.Where(x => x.Directory != directory || !generatedFileNames.Contains(x.GetFileName()))];
		}

		static bool FindFilesInternal(DirectoryItem directory, List<FileReference> foundFiles, HashSet<DirectoryReference>? searchedDirectories)
		{
			searchedDirectories?.Add(directory.Location);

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

			return true;
		}

		static void FindFilesInternalRecursive(DirectoryItem directory, string[] excludedDirectorySuffixes, List<FileReference> foundFiles, HashSet<DirectoryReference>? searchedDirectories)
		{
			if (!FindFilesInternal(directory, foundFiles, searchedDirectories))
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

				FindFilesInternalRecursive(subDirectory, excludedDirectorySuffixes, foundFiles, searchedDirectories);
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

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Text.RegularExpressions;
using EpicGames.Core;
using UnrealBuildBase;

namespace UnrealBuildTool.ProjectFiles.Xcode
{
	/// <summary>
	/// Generates an Xcode project that acts as a native wrapper for an Unreal Project built as a framework.
	/// </summary>
	class XcodeFrameworkWrapperProject
	{
		private const string PROJECT_FILE_SEARCH_EXPRESSION = "*.pbxproj";
		private const string TEMPLATE_NAME = "FrameworkWrapper";
		private static readonly string s_frameworkWrapperTemplateDirectory = Path.Combine(Unreal.EngineDirectory.ToNormalizedPath(), "Build", "IOS", "Resources", TEMPLATE_NAME);
		private const string TEMPLATE_PROJECT_NAME = "PROJECT_NAME";
		private const string COMMANDLINE_FILENAME = "uecommandline.txt";

		/// <summary>
		/// Recursively copies all of the files and directories that are inside <paramref name="sourceDirectory"/> into <paramref name="destinationDirectory"/>.
		/// </summary>
		/// <param name="sourceDirectory">The directory whose contents should be copied.</param>
		/// <param name="destinationDirectory">The directory into which the files should be copied.</param>
		private static void CopyAll(string sourceDirectory, string destinationDirectory)
		{

			IEnumerable<string> directories = Directory.EnumerateDirectories(sourceDirectory, "*", System.IO.SearchOption.AllDirectories);

			// Create all the directories
			foreach (string dirSrc in directories)
			{
				string dirDst = dirSrc.Replace(sourceDirectory, destinationDirectory, StringComparison.Ordinal);
				Directory.CreateDirectory(dirDst);
			}

			IEnumerable<string> files = Directory.EnumerateFiles(sourceDirectory, "*", System.IO.SearchOption.AllDirectories);

			// Copy all the files
			foreach (string fileSrc in files)
			{
				string fileDst = fileSrc.Replace(sourceDirectory, destinationDirectory, StringComparison.Ordinal);
				if (!File.Exists(fileDst))
				{
					File.Copy(fileSrc, fileDst);
				}
			}
		}

		/// <summary>
		/// An enumeration specifying the type of a filesystem entry, either directory, file, or something else.
		/// </summary>
		private enum EntryType { None, Directory, File }

		/// <summary>
		/// Gets the type of filesystem entry pointed to by <paramref name="path"/>.
		/// </summary>
		/// <returns>The type of filesystem entry pointed to by <paramref name="path"/>.</returns>
		/// <param name="path">The path to a filesystem entry.</param>
		private static EntryType GetEntryType(string path)
		{
			if (Directory.Exists(path))
			{
				return EntryType.Directory;
			}
			else if (File.Exists(path))
			{
				return EntryType.File;
			}
			else
			{
				return EntryType.None;
			}
		}

		/// <summary>
		/// Recursively renames all files and directories that contain <paramref name="oldValue"/> in their name by replacing
		/// <paramref name="oldValue"/> with <paramref name="newValue"/>.
		/// </summary>
		/// <param name="rootDirectory">Root directory.</param>
		/// <param name="oldValue">Old value.</param>
		/// <param name="newValue">New value.</param>
		private static void RenameFilesAndDirectories(string rootDirectory, string oldValue, string newValue)
		{
			IEnumerable<string> entries = Directory.EnumerateFileSystemEntries(rootDirectory, "*", SearchOption.TopDirectoryOnly);
			foreach (string entry in entries)
			{
				string newEntryName = Path.GetFileName(entry).Replace(oldValue, newValue, StringComparison.Ordinal);
				string parentDirectory = Path.GetDirectoryName(entry)!;

				string entryDestination = Path.Combine(parentDirectory, newEntryName);

				switch (GetEntryType(entry))
				{
					case EntryType.Directory:
						if (entry != entryDestination)
						{
							Directory.Move(entry, entryDestination);
						}
						RenameFilesAndDirectories(entryDestination, oldValue, newValue);
						break;
					case EntryType.File:
						if (entry != entryDestination)
						{
							File.Move(entry, entryDestination);
						}
						break;
					default:
						break;
				}
			}
		}

		/// <summary>
		/// Opens each file in <paramref name="rootDirectory"/> and replaces all occurrences of <paramref name="oldValue"/>
		/// with <paramref name="newValue"/>.
		/// </summary>
		/// <param name="rootDirectory">The directory in which all files should be subject to replacements.</param>
		/// <param name="searchPattern">Only replace text in files that match this pattern. Default is all files.</param>
		/// <param name="oldValue">The value that should be replaced in all files.</param>
		/// <param name="newValue">The replacement value.</param>
		private static void ReplaceTextInFiles(string rootDirectory, string oldValue, string newValue, string searchPattern = "*")
		{
			IEnumerable<string> files = Directory.EnumerateFiles(rootDirectory, searchPattern, SearchOption.AllDirectories);
			foreach (string srcFile in files)
			{
				string fileContents = File.ReadAllText(srcFile);
				fileContents = fileContents.Replace(oldValue, newValue, StringComparison.Ordinal);
				File.WriteAllText(srcFile, fileContents);
			}
		}

		/// <summary>
		/// Modifies the Xcode project file to change a few build settings.
		/// </summary>
		/// <param name="rootDirectory">The root directory of the template project that was created.</param>
		/// <param name="frameworkName">The name of the framework that this project is wrapping.</param>
		/// <param name="bundleId">The Bundle ID to give to the wrapper project.</param>
		/// <param name="srcFrameworkPath">The path to the directory containing the framework to be wrapped.</param>
		/// <param name="enginePath">The path to the root Unreal Engine directory.</param>
		/// <param name="cookedDataPath">The path to the 'cookeddata' folder that accompanies the framework.</param>
		/// <param name="provisionName"></param>
		/// <param name="teamUUID"></param>
		private static void SetProjectFileSettings(string rootDirectory, string frameworkName, string bundleId, string srcFrameworkPath, string enginePath, string cookedDataPath, string? provisionName, string? teamUUID)
		{
			List<string> projectFiles = [.. Directory.EnumerateFiles(rootDirectory, PROJECT_FILE_SEARCH_EXPRESSION, SearchOption.AllDirectories)];

			if (projectFiles.Count != 1)
			{
				throw new BuildException(String.Format("Should only find 1 Xcode project file in the resources, but {0} were found.", projectFiles.Count));
			}
			else
			{
				string projectContents = File.ReadAllText(projectFiles[0]);

				Dictionary<string, string?> settings = new()
				{
					["FRAMEWORK_NAME"] = frameworkName,
					["SRC_FRAMEWORK_PATH"] = srcFrameworkPath,
					["ENGINE_PATH"] = enginePath,
					["SRC_COOKEDDATA"] = cookedDataPath,
					["PRODUCT_BUNDLE_IDENTIFIER"] = bundleId,
					["PROVISIONING_PROFILE_SPECIFIER"] = provisionName,
					["DEVELOPMENT_TEAM"] = teamUUID,
				};

				foreach (KeyValuePair<string, string?> setting in settings)
				{
					projectContents = ChangeProjectSetting(projectContents, setting.Key, setting.Value);
				}

				File.WriteAllText(projectFiles[0], projectContents);
			}
		}

		/// <summary>
		/// Removes the readonly attribute from all files in a directory file while retaining all other attributes, thus making them writeable.
		/// </summary>
		/// <param name="rootDirectory">The path to the directory that will be make writeable.</param>
		private static void MakeAllFilesWriteable(string rootDirectory)
		{
			IEnumerable<string> fileNames = Directory.EnumerateFiles(rootDirectory, "*", SearchOption.AllDirectories);
			foreach (string fileName in fileNames)
			{
				File.SetAttributes(fileName, File.GetAttributes(fileName) & ~FileAttributes.ReadOnly);
			}
		}

		/// <summary>
		/// Changes the value of a setting in a project file. 
		/// </summary>
		/// <returns>The project file contents with the setting replaced.</returns>
		/// <param name="projectContents">The contents of a settings file.</param>
		/// <param name="settingName">The name of the setting to change.</param>
		/// <param name="settingValue">The new value for the setting.</param>
		private static string ChangeProjectSetting(string projectContents, string settingName, string? settingValue)
		{
			string settingNameRegexString = String.Format("(\\s+{0}\\s=\\s)\"?(.+)\"?;", settingName);

			string settingValueReplaceString = String.Format("$1\"{0}\";", settingValue);

			Regex settingNameRegex = new(settingNameRegexString);
			return settingNameRegex.Replace(projectContents, settingValueReplaceString);
		}

		/// <summary>
		/// There are some autogenerated directories that could have accidentally made it into the template.
		/// This method tries to delete those directories as an extra precaution.
		/// </summary>
		/// <param name="rootDirectory">The directory which should be recursively searched for unwanted directories.</param>
		private static void DeleteUnwantedDirectories(string rootDirectory)
		{
			HashSet<string> unwantedDirectories = ["Build", "xcuserdata"];

			IEnumerable<string> directories = Directory.EnumerateDirectories(rootDirectory, "*", SearchOption.AllDirectories);
			foreach (string dir in directories)
			{
				string directoryName = Path.GetFileName(dir);
				if (unwantedDirectories.Contains(directoryName) && Directory.Exists(dir))
				{
					Directory.Delete(dir, true);
				}
			}
		}

		/// <summary>
		/// Generates an Xcode project that acts as a native wrapper around an Unreal Project built as a framework.
		///
		/// Wrapper projects are generated by copying a template xcode project from the Build Resources directory,
		/// deleting any user-specific or build files, renaming files and folders to match the framework, setting specific
		/// settings in the project to accommodate the framework, and replacing text in all the files to match the framework.
		/// </summary>
		/// <param name="outputDirectory">The directory in which to place the framework. The framework will be placed in 'outputDirectory/frameworkName/'.</param>
		/// <param name="projectName">The name of the project. If blueprint-only, use the actual name of the project, not just UnrealGame.</param>
		/// <param name="frameworkName">The name of the framework that this project is wrapping.</param>
		/// <param name="bundleId">The Bundle ID to give to the wrapper project.</param>
		/// <param name="srcFrameworkPath">The path to the directory containing the framework to be wrapped.</param>
		/// <param name="enginePath">The path to the root Unreal Engine directory.</param>
		/// <param name="cookedDataPath">The path to the 'cookeddata' folder that accompanies the framework.</param>
		/// <param name="provisionName"></param>
		/// <param name="teamUUID"></param>
		public static void GenerateXcodeFrameworkWrapper(string outputDirectory, string projectName, string frameworkName, string bundleId, string srcFrameworkPath, string enginePath, string cookedDataPath, string? provisionName, string? teamUUID)
		{
			string outputDir = Path.Combine(outputDirectory, frameworkName);

			CopyAll(s_frameworkWrapperTemplateDirectory, outputDir);

			DeleteUnwantedDirectories(outputDir);

			MakeAllFilesWriteable(outputDir);

			RenameFilesAndDirectories(outputDir, TEMPLATE_NAME, frameworkName);

			SetProjectFileSettings(outputDir, frameworkName, bundleId, srcFrameworkPath, enginePath, cookedDataPath, provisionName, teamUUID);

			ReplaceTextInFiles(outputDir, TEMPLATE_NAME, frameworkName);

			ReplaceTextInFiles(outputDir, TEMPLATE_PROJECT_NAME, projectName, COMMANDLINE_FILENAME);

		}
	}

	class XcodeFrameworkWrapperUtils
	{
		private static ConfigHierarchy GetIni(DirectoryReference projectDirectory)
		{
			return ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, projectDirectory, UnrealTargetPlatform.IOS);
			//return ConfigCache.ReadHierarchy(ConfigHierarchyType.Engine, DirectoryReference.FromFile(ProjectFile), UnrealTargetPlatform.IOS);
		}

		public static string GetBundleID(DirectoryReference projectDirectory, FileReference? projectFile)
		{
			ConfigHierarchy ini = GetIni(projectDirectory);
			string bundleId;
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "BundleIdentifier", out bundleId);

			string projectName = (projectFile != null) ? projectFile.GetFileNameWithoutAnyExtensions() : "UnrealGame";
			bundleId = bundleId.Replace("[PROJECT_NAME]", projectName, StringComparison.Ordinal).Replace("_", "", StringComparison.Ordinal);
			return bundleId;
		}

		public static string GetBundleName(DirectoryReference projectDirectory, FileReference? projectFile)
		{
			ConfigHierarchy ini = GetIni(projectDirectory);
			string bundleName;
			ini.GetString("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "BundleName", out bundleName);

			string projectName = (projectFile != null) ? projectFile.GetFileNameWithoutAnyExtensions() : "UnrealGame";
			bundleName = bundleName.Replace("[PROJECT_NAME]", projectName, StringComparison.Ordinal).Replace("_", "", StringComparison.Ordinal);
			return bundleName;
		}

		public static bool GetBuildAsFramework(DirectoryReference projectDirectory)
		{
			ConfigHierarchy ini = GetIni(projectDirectory);
			bool buildAsFramework;
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bBuildAsFramework", out buildAsFramework);
			return buildAsFramework;
		}

		public static bool GetGenerateFrameworkWrapperProject(DirectoryReference projectDirectory)
		{
			ConfigHierarchy ini = GetIni(projectDirectory);
			bool generateFrameworkWrapperProject;
			ini.GetBool("/Script/IOSRuntimeSettings.IOSRuntimeSettings", "bGenerateFrameworkWrapperProject", out generateFrameworkWrapperProject);
			return generateFrameworkWrapperProject;
		}
	}
}
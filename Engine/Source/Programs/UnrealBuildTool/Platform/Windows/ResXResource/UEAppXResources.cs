// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Diagnostics;
using System.Diagnostics.CodeAnalysis;
using System.Text;
using System.Xml;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// AppX Package Resource Index generator
	/// </summary>
	public class UEAppXResources
	{
		const string BuildResourceSubPath = "Resources";
		const string DefaultResources = "";

		class Resources
		{
			public Resources() { }

			public Dictionary<string, string> SourceStrings = [];    // raw source strings, as registered by AddCultureString etc.
			public Dictionary<string, string> StringResources = [];  // string resources that will be used, as defined by AddResourceString
		};

		readonly Dictionary<string, Resources> _perCultureResources = [];
		readonly Dictionary<FileReference, string> _filesToCopy = []; // source file -> target file fragment (relative to OutputDir)

		readonly ILogger _logger;
		readonly FileReference _makePriExe; // path to makepri.exe

		/// <summary>
		/// Folders where binary resource files are located, in decreasing priority order
		/// </summary>
		public List<DirectoryReference> ProjectBinaryResourceDirectories { get; }

		/// <summary>
		/// Folders where fallback binary resource files are located, in decreasing priority order
		/// </summary>
		public List<DirectoryReference> EngineFallbackBinaryResourceDirectories { get; }

		/// <summary>
		/// Target OS version
		/// </summary>
		public string TargetOSVersion { get; set; }

		/// <summary>
		/// If true, a culture missing a per-culture string override falls back to the default culture string
		/// If false, it will be omitted
		/// </summary>
		public bool FallBackMissingCultureStringsToDefault { get; set; }

		/// <summary>
		/// Create a new instance
		/// </summary>
		public UEAppXResources(ILogger inLogger, FileReference inMakePriExe)
		{
			_logger = inLogger;
			_makePriExe = inMakePriExe;
			ProjectBinaryResourceDirectories = [];
			EngineFallbackBinaryResourceDirectories = [];
			TargetOSVersion = "10.0.0";
			FallBackMissingCultureStringsToDefault = true;

			if (FileReference.Exists(_makePriExe) == false)
			{
				throw new BuildException($"Couldn't find the makepri executable: {_makePriExe}");
			}

			AddCulture(DefaultResources);
		}

		/// <summary>
		/// Adds a reference to the given culture
		/// </summary>
		public void AddCulture(string appXCultureId)
		{
			if (!_perCultureResources.TryGetValue(appXCultureId, out Resources? result) || result == null)
			{
				_perCultureResources.Add(appXCultureId, new());
			}
		}

		/// <summary>
		/// Adds a reference to all of the given cultures
		/// </summary>
		/// <param name="appXCultureIds"></param>
		public void AddCultures(IEnumerable<string> appXCultureIds)
		{
			foreach (string appXCultureId in appXCultureIds)
			{
				AddCulture(appXCultureId);
			}
		}

		/// <summary>
		/// Returns a collection of all registered cultures
		/// </summary>
		/// <returns></returns>
		public IEnumerable<string> GetAllCultureIds()
		{
			return _perCultureResources.Keys.Where(x => !String.IsNullOrEmpty(x));
		}

		/// <summary>
		/// Add the given string to the default culture
		/// </summary>
		public void AddDefaultString(string configKey, string value)
		{
			AddCultureString(DefaultResources, configKey, value);
		}

		/// <summary>
		/// Adds all of the given strings to the default culture
		/// </summary>
		public void AddDefaultStrings(Dictionary<string, string> strings)
		{
			AddCultureStrings(DefaultResources, strings);
		}

		/// <summary>
		/// Add the given string to the given culture
		/// </summary>
		public void AddCultureString(string appXCultureId, string configKey, string value)
		{
			GetCultureResources(appXCultureId).SourceStrings[configKey] = value;
		}

		/// <summary>
		/// Adds all of the given strings to the given culture
		/// </summary>
		public void AddCultureStrings(string appXCultureId, Dictionary<string, string> strings)
		{
			Resources thisCultureResources = GetCultureResources(appXCultureId);
			foreach (KeyValuePair<string, string> entry in strings)
			{
				thisCultureResources.SourceStrings[entry.Key] = entry.Value;
			}
		}

		/// <summary>
		/// Returns whether the given string is known
		/// </summary>
		public bool HasString(string key)
		{
			return GetDefaultResources().SourceStrings.ContainsKey(key);
		}

		/// <summary>
		/// Clear all stored strings for all cultures
		/// </summary>
		public void ClearStrings()
		{
			foreach (KeyValuePair<string, Resources> itr in _perCultureResources)
			{
				itr.Value.SourceStrings.Clear();
			}
		}

		Resources GetCultureResources(string appXCultureId)
		{
			if (_perCultureResources.TryGetValue(appXCultureId, out Resources? result) && result != null)
			{
				return result;
			}
			else
			{
				throw new Exception($"Culture {appXCultureId} is not known. Missing call to AddCulture?");
			}
		}

		Resources GetDefaultResources()
		{
			return GetCultureResources(DefaultResources);
		}

		bool RunMakePri(string commandLine)
		{
			StringBuilder processOutput = new();
			void LocalProcessOutput(DataReceivedEventArgs args)
			{
				if (args != null && args.Data != null)
				{
					processOutput.AppendLine(args.Data.TrimEnd());
				}
			}

			ProcessStartInfo startInfo = new(_makePriExe.FullName, commandLine);
			startInfo.UseShellExecute = false;
			startInfo.CreateNoWindow = true;
			startInfo.StandardOutputEncoding = Encoding.Unicode;
			startInfo.StandardErrorEncoding = Encoding.Unicode;

			Process localProcess = new();
			localProcess.StartInfo = startInfo;
			localProcess.OutputDataReceived += (sender, args) => { LocalProcessOutput(args); };
			localProcess.ErrorDataReceived += (sender, args) => { LocalProcessOutput(args); };
			int exitCode = Utils.RunLocalProcess(localProcess);

			if (exitCode == 0)
			{
				_logger.LogDebug("{Output}", processOutput.ToString());
				return true;
			}
			else
			{
				_logger.LogInformation("{Output}", processOutput.ToString());
				_logger.LogError("{File} returned an error.", _makePriExe.GetFileName());
				_logger.LogError("Exit code: {Code}", exitCode);
				return false;
			}
		}

		private bool RemoveStaleResourceFiles(IEnumerable<string> requiredFileFragments, DirectoryReference outputDirectory)
		{
			DirectoryReference resourceDirectory = DirectoryReference.Combine(outputDirectory, BuildResourceSubPath);
			if (!DirectoryReference.Exists(resourceDirectory))
			{
				return false;
			}

			// remove all files in the Resources/ subfolder that should not be included
			IEnumerable<FileReference> existingFiles = DirectoryReference.EnumerateFiles(resourceDirectory, "*.*", SearchOption.AllDirectories);
			IEnumerable<FileReference> requiredFiles = requiredFileFragments
				.Select(x => FileReference.Combine(outputDirectory, x))
				.Where(x => x.IsUnderDirectory(resourceDirectory))
				;
			IEnumerable<FileReference> staleResourceFiles = existingFiles.Except(requiredFiles);
			if (!staleResourceFiles.Any())
			{
				return false;
			}

			_logger.LogDebug("Removing stale manifest resource files...");
			foreach (FileReference staleResourceFile in staleResourceFiles)
			{
				// try to delete the file & the directory that contains it
				try
				{
					_logger.LogDebug("    removing {Path}", staleResourceFile.MakeRelativeTo(outputDirectory));
					FileUtils.ForceDeleteFile(staleResourceFile);
					if (!Directory.EnumerateFileSystemEntries(staleResourceFile.Directory.FullName).Any())
					{
						DirectoryReference.Delete(staleResourceFile.Directory, false);
					}
				}
				catch (Exception e)
				{
					_logger.LogError("    Could not remove {StaleResourceFile} - {Message}.", staleResourceFile, e.Message);
				}
			}

			return true;
		}

		/// <summary>
		/// Attempts to locate the given resource binary file in the previously-specified resource folders
		/// </summary>
		bool FindResourceBinaryFile([NotNullWhen(true)] out FileReference? sourceFilePath, string resourceFileName, string cultureId = "", bool allowEngineFallback = true)
		{
			// look in project binary resource directories
			foreach (DirectoryReference binaryResourceDirectory in ProjectBinaryResourceDirectories)
			{
				FileReference binaryResourceFile = FileReference.Combine(binaryResourceDirectory, cultureId, resourceFileName);
				if (FileReference.Exists(binaryResourceFile))
				{
					sourceFilePath = binaryResourceFile;
					return true;
				}
			}

			// look in Engine, if allowed
			if (allowEngineFallback)
			{
				foreach (DirectoryReference binaryResourceDirectory in EngineFallbackBinaryResourceDirectories)
				{
					FileReference binaryResourceFile = FileReference.Combine(binaryResourceDirectory, cultureId, resourceFileName);
					if (FileReference.Exists(binaryResourceFile))
					{
						sourceFilePath = binaryResourceFile;
						return true;
					}
				}
			}

			// not found
			sourceFilePath = null;
			return false;
		}

		/// <summary>
		/// Determines whether the given resource binary file can be found in one of the known folder locations for the given culture
		/// </summary>
		public bool DoesCultureResourceBinaryFileExist(string resourceFileName, string cultureId, bool allowEngineFallback = true)
		{
			return FindResourceBinaryFile(out FileReference? _, resourceFileName, cultureId, allowEngineFallback);
		}

		/// <summary>
		/// Determines whether the given default resource binary file can be found in one of the known folder locations
		/// </summary>
		public bool DoesDefaultResourceBinaryFileExist(string resourceFileName, bool allowEngineFallback = true)
		{
			return DoesCultureResourceBinaryFileExist(resourceFileName, DefaultResources, allowEngineFallback);
		}

		/// <summary>
		/// Adds the given resource binary file(s) to the manifest files
		/// </summary>
		public bool AddResourceBinaryFileReference(string resourceFileName, bool allowEngineFallback = true)
		{
			// At least the default culture entry for any resource binary must always exist
			if (!FindResourceBinaryFile(out FileReference? sourceFilePath, resourceFileName, DefaultResources, allowEngineFallback))
			{
				return false;
			}
			AddFileReference(sourceFilePath, Path.Combine(BuildResourceSubPath, resourceFileName));

			// Copy all per-culture resource files
			foreach (string cultureId in GetAllCultureIds())
			{
				if (FindResourceBinaryFile(out sourceFilePath, resourceFileName, cultureId, allowEngineFallback))
				{
					AddFileReference(sourceFilePath, Path.Combine(BuildResourceSubPath, cultureId, resourceFileName));
				}
			}

			return true;
		}

		/// <summary>
		/// Adds the given file to the manifest files
		/// </summary>
		public void AddFileReference(FileReference sourcePath, string targetPathFragment)
		{
			_filesToCopy.Add(sourcePath, targetPathFragment);
		}

		private static bool AreFilesDifferent(FileReference file1, FileReference file2)
		{
			FileInfo fileInfo1 = file1.ToFileInfo();
			FileInfo fileInfo2 = file2.ToFileInfo();
			if (fileInfo1.Length != fileInfo2.Length)
			{
				return true;
			}

			byte[] fileContents1 = FileReference.ReadAllBytes(file1);
			byte[] fileContents2 = FileReference.ReadAllBytes(file2);
			return !Enumerable.SequenceEqual(fileContents1, fileContents2);
		}

		/// <summary>
		/// Copies all of the generated files to the output folder
		/// </summary>
		private List<FileReference> CopyFilesToOutput(DirectoryReference outputDirectory)
		{
			List<FileReference> updatedFiles = [];
			if (_filesToCopy.Count == 0)
			{
				return updatedFiles;
			}

			_logger.LogDebug("Updating manifest resource files...");
			foreach (KeyValuePair<FileReference, string> fileToCopy in _filesToCopy)
			{
				FileReference sourceFile = fileToCopy.Key;
				FileReference targetFile = FileReference.Combine(outputDirectory, fileToCopy.Value);
				if (!FileReference.Exists(sourceFile))
				{
					_logger.LogError("    Source file not found {TargetFile}", targetFile);
					continue;
				}
				if (FileReference.Exists(targetFile) && !AreFilesDifferent(targetFile, sourceFile))
				{
					continue;
				}

				// remove old version, if any
				bool fileExists = FileReference.Exists(targetFile);
				if (fileExists)
				{
					try
					{
						FileUtils.ForceDeleteFile(targetFile);
					}
					catch (Exception e)
					{
						_logger.LogError("    Could not replace file {TargetFile} - {Message}", targetFile, e.Message);
					}
				}

				// copy new version
				try
				{
					if (fileExists)
					{
						_logger.LogDebug("    updating {Path}", Utils.MakePathRelativeTo(targetFile.FullName, outputDirectory.FullName!));
					}
					else
					{
						_logger.LogDebug("    adding {Path}", Utils.MakePathRelativeTo(targetFile.FullName, outputDirectory.FullName!));
					}

					Directory.CreateDirectory(Path.GetDirectoryName(targetFile.FullName)!);
					FileReference.Copy(sourceFile, targetFile);
					FileReference.SetAttributes(targetFile, FileAttributes.Normal);
					File.SetCreationTime(targetFile.FullName, File.GetCreationTime(sourceFile.FullName));

					updatedFiles.Add(targetFile);
				}
				catch (Exception e)
				{
					_logger.LogError("    Unable to copy file {TargetFile} - {Message}", targetFile, e.Message);
				}
			}

			return updatedFiles;
		}

		/// <summary>
		/// Adds the given string to the culture string writers
		/// </summary>
		public string AddResourceString(string resourceEntryName, string configKey, string defaultValue, string valueSuffix = "")
		{
			// Get the default culture value
			Resources defaultCultureResources = GetDefaultResources();
			string? defaultCultureString = null;
			if (defaultCultureResources.SourceStrings.TryGetValue(configKey, out string? value) && value != null)
			{
				defaultCultureString = value;
			}
			if (String.IsNullOrEmpty(defaultCultureString))
			{
				defaultCultureString = defaultValue;
			}
			defaultCultureResources.StringResources.Add(resourceEntryName, defaultCultureString + valueSuffix);

			// Get the localized culture values
			foreach (string cultureId in GetAllCultureIds())
			{
				Resources thisCultureResources = GetCultureResources(cultureId);
				if (thisCultureResources.SourceStrings.TryGetValue(configKey, out string? cultureString) && !String.IsNullOrEmpty(cultureString))
				{
					thisCultureResources.StringResources.Add(resourceEntryName, cultureString + valueSuffix);
				}
				else if (FallBackMissingCultureStringsToDefault)
				{
					thisCultureResources.StringResources.Add(resourceEntryName, defaultCultureString + valueSuffix);
				}
			}

			return "ms-resource:" + resourceEntryName;
		}

		/// <summary>
		/// Generate the package resource index and copies all resources files to the output
		/// </summary>
		public List<FileReference> GenerateAppXResources(DirectoryReference outputDirectory, DirectoryReference intermediateDirectory, FileReference manifestFile, string defaultAppXCultureId, string? packageIdentityName)
		{
			// Clean out the resources intermediate path so that we know there are no stale binary files.
			FileUtils.ForceDeleteDirectory(DirectoryReference.Combine(intermediateDirectory, BuildResourceSubPath));

			// Finalize all cultures
			foreach (KeyValuePair<string, Resources> itr in _perCultureResources)
			{
				string appXCultureId = itr.Key;

				// Create the culture folders
				DirectoryReference intermediateCultureResourceDirectory = DirectoryReference.Combine(intermediateDirectory, BuildResourceSubPath, appXCultureId);
				DirectoryReference outputCultureResourceDirectory = DirectoryReference.Combine(outputDirectory, BuildResourceSubPath, appXCultureId);
				FileUtils.CreateDirectoryTree(intermediateCultureResourceDirectory);
				FileUtils.CreateDirectoryTree(outputCultureResourceDirectory);

				// Export the resource tables & add them to the list of files to copy
				FileReference intermediateResWIndexerFile = FileReference.Combine(intermediateDirectory, BuildResourceSubPath, appXCultureId, "resources.resw");
				UEResXWriter resourceWriter = new(intermediateResWIndexerFile.FullName);
				foreach (KeyValuePair<string, string> stringResourcePair in itr.Value.StringResources)
				{
					resourceWriter.AddResource(stringResourcePair.Key, stringResourcePair.Value);
				}
				resourceWriter.Close();

				AddFileReference(intermediateResWIndexerFile, Path.Combine(BuildResourceSubPath, appXCultureId, "resources.resw"));
			}

			// The resource database is dependent on everything else calculated here (manifest, resource string tables, binary resources).
			// So if any file has been updated we'll need to run the config.
			bool hadStaleResources = RemoveStaleResourceFiles(_filesToCopy.Values, outputDirectory);
			List<FileReference> updatedFilePaths = CopyFilesToOutput(outputDirectory);
			FileReference targetResourceIndexFile = FileReference.Combine(outputDirectory, "resources.pri");

			if (hadStaleResources || updatedFilePaths.Count != 0 || !FileReference.Exists(targetResourceIndexFile))
			{
				// Create resource index configuration
				FileReference resourceConfigFile = FileReference.Combine(intermediateDirectory, "priconfig.xml");
				RunMakePri($"createconfig /cf \"{resourceConfigFile}\" /dq {defaultAppXCultureId} /o /pv {TargetOSVersion}");

				// Load the new resource index configuration
				XmlDocument priConfig = new();
				priConfig.Load(resourceConfigFile.FullName);

				// remove the packaging node - we do not want to split the pri & only want one .pri file
				XmlNode packagingNode = priConfig.SelectSingleNode("/resources/packaging")!;
				packagingNode.ParentNode!.RemoveChild(packagingNode);

				// all required resources are explicitly listed in resources.resfiles, rather than relying on makepri to discover them
				FileReference resourcesResFile = FileReference.Combine(intermediateDirectory, "resources.resfiles");
				XmlNode priIndexNode = priConfig.SelectSingleNode("/resources/index")!;
				XmlAttribute priStartIndex = priIndexNode.Attributes!["startIndexAt"]!;
				priStartIndex.Value = resourcesResFile.FullName;

				// swap the folder indexer-config to a RESFILES indexer-config.
				XmlElement folderIndexerConfigNode = (XmlElement)priConfig.SelectSingleNode("/resources/index/indexer-config[@type='folder']")!;
				folderIndexerConfigNode.SetAttribute("type", "RESFILES");
				folderIndexerConfigNode.RemoveAttribute("foldernameAsQualifier");
				folderIndexerConfigNode.RemoveAttribute("filenameAsQualifier");

				priConfig.Save(resourceConfigFile.FullName);

				// generate resources.resfiles
				IEnumerable<FileReference> resources = DirectoryReference.EnumerateFiles(DirectoryReference.Combine(outputDirectory, BuildResourceSubPath), "*.*", SearchOption.AllDirectories);
				System.Text.StringBuilder resourcesList = new();
				foreach (FileReference resource in resources)
				{
					resourcesList.AppendLine(resource.MakeRelativeTo(outputDirectory));
				}
				File.WriteAllText(resourcesResFile.FullName, resourcesList.ToString());

				// remove old Package Resource Index
				FileUtils.ForceDeleteFile(targetResourceIndexFile);

				// generate new Package Resource Index
				FileReference resourceLogFile = FileReference.Combine(intermediateDirectory, "ResIndexLog.xml");
				string makePriCommandLine = $"new /pr \"{outputDirectory}\" /cf \"{resourceConfigFile}\" /mn \"{manifestFile}\" /il \"{resourceLogFile}\" /of \"{targetResourceIndexFile}\" /o";
				if (packageIdentityName != null)
				{
					makePriCommandLine += $" /indexName \"{packageIdentityName}\"";
				}

				_logger.LogDebug("    generating {Path}", targetResourceIndexFile.MakeRelativeTo(outputDirectory));
				RunMakePri(makePriCommandLine);
				updatedFilePaths.Add(targetResourceIndexFile);

				// .resw files are not needed - the data is embedded in the resources.pri
				foreach (FileReference resW in DirectoryReference.EnumerateFiles(outputDirectory, "*.resw", SearchOption.AllDirectories))
				{
					FileUtils.ForceDeleteFile(resW);
				}
			}

			// Report if nothing was changed
			if (!hadStaleResources && updatedFilePaths.Count == 0)
			{
				_logger.LogDebug($"Manifest resource files are up to date");
			}

			return updatedFilePaths;
		}
	}
}

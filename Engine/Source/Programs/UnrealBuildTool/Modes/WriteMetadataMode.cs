// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics.CodeAnalysis;
using System.Text.Json;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace UnrealBuildTool
{
	/// <summary>
	/// Parameters for the WriteMetadata mode
	/// </summary>
	/// <param name="ProjectFile">The project file</param>
	/// <param name="VersionFile">Output location for the version file</param>
	/// <param name="Version">The new version to write. This should only be set on the engine step</param>
	/// <param name="ReceiptFile">Output location for the target file</param>
	/// <param name="Receipt">The new receipt to write. This should only be set on the target step</param>
	/// <param name="FileToManifest">Map of module manifest filenames to their location on disk</param>
	/// <param name="FileToLoadOrderManifest">Map of load order manifest filenames to their locations on disk (generally, at most one load oder manifest is expected)</param>
	/// <param name="MergeModules">If this target uses merged modules. When true module manifests will not be merged with on disk version when buildids match</param>
	[Serializable]
	record WriteMetadataTargetInfo(FileReference? ProjectFile, FileReference? VersionFile, BuildVersion? Version, FileReference? ReceiptFile, TargetReceipt? Receipt, Dictionary<FileReference, ModuleManifest> FileToManifest, Dictionary<FileReference, LoadOrderManifest>? FileToLoadOrderManifest, bool MergeModules)
	{
		/// <summary>
		/// Map of load order manifest filenames to their locations on disk (generally, at most one load order manifest is expected).
		/// </summary>
		public Dictionary<FileReference, LoadOrderManifest> FileToLoadOrderManifest { get; init; } = FileToLoadOrderManifest ?? [];
	}

	/// <summary>
	/// Writes all metadata files at the end of a build (receipts, version files, etc...). This is implemented as a separate mode to allow it to be done as part of the action graph.
	/// </summary>
	internal sealed class WriteMetadataMode : IToolMode<WriteMetadataMode>
	{
		public static string Name => "WriteMetadata";
		public static ToolModeOptions Options => ToolModeOptions.None;

		/// <summary>
		/// Version number for output files. This is not used directly, but can be appended to command-line invocations of the tool to ensure that actions to generate metadata are updated if the output format changes. 
		/// The action graph is regenerated whenever UBT is rebuilt, so this should always match.
		/// </summary>
		public const int CurrentVersionNumber = 2;

		/// <summary>
		/// Serializer options for serializing <see cref="WriteMetadataTargetInfo"/> instances.
		/// </summary>
		internal static readonly JsonSerializerOptions s_serializerOptions = new()
		{
			IncludeFields = true,
		};

		/// <summary>
		/// Execute the command
		/// </summary>
		/// <param name="Arguments">Command line arguments</param>
		/// <returns>Exit code</returns>
		/// <param name="Logger"></param>
		public async Task<int> ExecuteAsync(CommandLineArguments Arguments, ILogger Logger)
		{
			// Acquire a different mutex to the regular UBT instance, since this mode will be called as part of a build. We need the mutex to ensure that building two modular configurations 
			// in parallel don't clash over writing shared *.modules files (eg. DebugGame and Development editors).
			string mutexName = GlobalSingleInstanceMutex.GetUniqueMutexForPath("UnrealBuildTool_WriteMetadata", Unreal.RootDirectory);
			using (await SingleInstanceMutex.AcquireAsync(mutexName))
			{
				return await ExecuteInternalAsync(Arguments, Logger);
			}
		}

		/// <summary>
		/// Execute the command, having obtained the appropriate mutex
		/// </summary>
		/// <param name="arguments">Command line arguments</param>
		/// <param name="logger">Logger for output</param>
		/// <returns>Exit code</returns>
		private static async Task<int> ExecuteInternalAsync(CommandLineArguments arguments, ILogger logger)
		{
			// Read the target info
			FileReference filePath = arguments.GetFileReference("-Input=");
			WriteMetadataTargetInfo targetInfo;
			using (FileStream fileStream = FileReference.Open(filePath, FileMode.Open, FileAccess.Read, FileShare.Read))
			{
				WriteMetadataTargetInfo? maybeTargetInfo = await JsonSerializer.DeserializeAsync<WriteMetadataTargetInfo>(fileStream, s_serializerOptions);
				targetInfo = maybeTargetInfo ?? throw new BuildLogEventException("Target info file '{FilePath}' was invalid", filePath);
			}

			bool bNoManifestChanges = arguments.HasOption("-NoManifestChanges");
			int versionNumber = arguments.GetInteger("-Version=");
			arguments.CheckAllArgumentsUsed();

			// Make sure the version number is correct
			if (versionNumber != CurrentVersionNumber)
			{
				throw new BuildException("Version number to WriteMetadataMode is incorrect (expected {0}, got {1})", CurrentVersionNumber, versionNumber);
			}

			// Get the build id to use
			string? buildId;
			if (targetInfo.Version != null && !String.IsNullOrEmpty(targetInfo.Version.BuildId))
			{
				buildId = targetInfo.Version.BuildId;
			}
			else if (targetInfo.Receipt != null && !String.IsNullOrEmpty(targetInfo.Receipt.Version.BuildId))
			{
				buildId = targetInfo.Receipt.Version.BuildId;
			}
			else if (targetInfo.VersionFile != null && BuildVersion.TryRead(targetInfo.VersionFile, out BuildVersion? prevVersion) && CanRecycleBuildId(prevVersion.BuildId, targetInfo.FileToManifest, logger))
			{
				buildId = prevVersion.BuildId;
			}
			else
			{
				buildId = Guid.NewGuid().ToString();
			}

			// Read all the existing manifests and merge them into the new ones if they have the same build id and not merging modules
			if (!targetInfo.MergeModules)
			{
				foreach (KeyValuePair<FileReference, ModuleManifest> pair in targetInfo.FileToManifest)
				{
					if (TryReadManifest(pair.Key, logger, out ModuleManifest? sourceManifest) && sourceManifest.BuildId == buildId)
					{
						MergeManifests(sourceManifest, pair.Value);
					}
				}
			}

			// Update the build id in all the manifests, and write them out
			foreach (KeyValuePair<FileReference, ModuleManifest> pair in targetInfo.FileToManifest)
			{
				FileReference manifestFile = pair.Key;
				if (!Unreal.IsFileInstalled(manifestFile))
				{
					ModuleManifest manifest = pair.Value;
					manifest.BuildId = buildId ?? String.Empty;

					if (!FileReference.Exists(manifestFile))
					{
						// If the file doesn't already exist, just write it out
						DirectoryReference.CreateDirectory(manifestFile.Directory);
						manifest.Write(manifestFile);
					}
					else
					{
						// Otherwise write it to a buffer first
						string outputText;
#pragma warning disable CA2000 // False positive, the using statement disposes it
						using (StringWriter writer = new())
#pragma warning restore CA2000
						{
							manifest.Write(writer);
							outputText = writer.ToString();
						}

						// Check if the manifest has changed. Note that if a manifest is out of date, we should have generated a new build id causing the contents to differ.
						string currentText = await FileReference.ReadAllTextAsync(manifestFile);
						if (currentText != outputText)
						{
							if (bNoManifestChanges)
							{
								logger.LogError(
									"Build modifies {File}. This is not permitted. Before:\n    {OldFile}\nAfter:\n    {NewFile}",
									manifestFile,
									currentText.Replace("\n", "\n    ", StringComparison.Ordinal),
									outputText.Replace("\n", "\n    ", StringComparison.Ordinal));
							}

							// Write it to disk
							await FileReference.WriteAllTextAsync(manifestFile, outputText);
						}
						else
						{
							FileReference.SetLastWriteTime(manifestFile, DateTime.Now);
						}
					}
				}
			}

			// Write load order manifests out.
			foreach (KeyValuePair<FileReference, LoadOrderManifest> pair in targetInfo.FileToLoadOrderManifest)
			{
				FileReference manifestFile = pair.Key;
				if (!Unreal.IsFileInstalled(manifestFile))
				{
					LoadOrderManifest manifest = pair.Value;

					if (!FileReference.Exists(manifestFile))
					{
						// If the file doesn't already exist, just write it out
						DirectoryReference.CreateDirectory(manifestFile.Directory);
						manifest.Write(manifestFile);
					}
					else
					{
						// Otherwise write it to a buffer first
						string outputText;
						using (StringWriter writer = new())
						{
							manifest.Write(writer);
							outputText = writer.ToString();
						}

						// Check if the manifest has changed. Note that if a manifest is out of date, we should have generated a new build id causing the contents to differ.
						string currentText = await FileReference.ReadAllTextAsync(manifestFile);
						if (currentText != outputText)
						{
							if (bNoManifestChanges)
							{
								logger.LogError(
									"Build modifies {File}. This is not permitted. Before:\n    {OldFile}\nAfter:\n    {NewFile}",
									manifestFile,
									currentText.Replace("\n", "\n    ", StringComparison.Ordinal),
									outputText.Replace("\n", "\n    ", StringComparison.Ordinal));
							}

							// Write it to disk
							await FileReference.WriteAllTextAsync(manifestFile, outputText);
						}
						else
						{
							FileReference.SetLastWriteTime(manifestFile, DateTime.Now);
						}
					}
				}
			}

			// Write out the version file
			if (targetInfo.Version != null && targetInfo.VersionFile != null)
			{
				DirectoryReference.CreateDirectory(targetInfo.VersionFile.Directory);
				targetInfo.Version.BuildId = buildId;
				targetInfo.Version.Write(targetInfo.VersionFile);
			}

			// Write out the receipt
			if (targetInfo.Receipt != null && targetInfo.ReceiptFile != null)
			{
				DirectoryReference.CreateDirectory(targetInfo.ReceiptFile.Directory);
				targetInfo.Receipt.Version.BuildId = buildId;
				targetInfo.Receipt.Write(targetInfo.ReceiptFile);
			}

			return 0;
		}

		/// <summary>
		/// Checks if this 
		/// </summary>
		/// <param name="buildId"></param>
		/// <param name="fileToManifest"></param>
		/// <param name="logger"></param>
		/// <returns></returns>
		private static bool CanRecycleBuildId(string? buildId, Dictionary<FileReference, ModuleManifest> fileToManifest, ILogger logger)
		{
			foreach (FileReference manifestFileName in fileToManifest.Keys)
			{
				ModuleManifest? manifest;
				if (manifestFileName.IsUnderDirectory(Unreal.EngineDirectory) && TryReadManifest(manifestFileName, logger, out manifest) && manifest.BuildId == buildId)
				{
					DateTime manifestTime = FileReference.GetLastWriteTimeUtc(manifestFileName);
					foreach (string fileName in manifest.ModuleNameToFileName.Values)
					{
						FileInfo moduleInfo = new(FileReference.Combine(manifestFileName.Directory, fileName).FullName);
						if (!moduleInfo.Exists || moduleInfo.LastWriteTimeUtc > manifestTime)
						{
							return false;
						}
					}
				}
			}
			return true;
		}

		/// <summary>
		/// Attempts to read a manifest from the given location
		/// </summary>
		/// <param name="manifestFileName">Path to the manifest</param>
		/// <param name="logger"></param>
		/// <param name="Manifest">If successful, receives the manifest that was read</param>
		/// <returns>True if the manifest was read correctly, false otherwise</returns>
		public static bool TryReadManifest(FileReference manifestFileName, ILogger logger, [NotNullWhen(true)] out ModuleManifest? Manifest)
		{
			if (FileReference.Exists(manifestFileName))
			{
				try
				{
					Manifest = ModuleManifest.Read(manifestFileName);
					return true;
				}
				catch (Exception ex)
				{
					logger.LogWarning("Unable to read '{ManifestFileName}'; ignoring.", manifestFileName);
					logger.LogInformation("{Ex}", ExceptionUtils.FormatExceptionDetails(ex));
				}
			}

			Manifest = null;
			return false;
		}

		/// <summary>
		/// Merge a manifest into another manifest
		/// </summary>
		/// <param name="sourceManifest">The source manifest</param>
		/// <param name="targetManifest">The target manifest to merge into</param>
		static void MergeManifests(ModuleManifest sourceManifest, ModuleManifest targetManifest)
		{
			foreach (KeyValuePair<string, string> modulePair in sourceManifest.ModuleNameToFileName)
			{
				if (!targetManifest.ModuleNameToFileName.ContainsKey(modulePair.Key))
				{
					targetManifest.ModuleNameToFileName.Add(modulePair.Key, modulePair.Value);
				}
			}
		}
	}
}

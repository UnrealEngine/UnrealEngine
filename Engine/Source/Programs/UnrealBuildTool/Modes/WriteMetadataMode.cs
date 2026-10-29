// Copyright Epic Games, Inc. All Rights Reserved.

using System.Diagnostics.CodeAnalysis;
using System.Text.Json;
using EpicGames.Core;
using EpicGames.UHT.Serialization;
using Microsoft.Extensions.Logging;
using OpenTelemetry.Trace;
using UnrealBuildBase;
using UnrealBuildTool.Manifests;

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
	/// <param name="FileToClassManifestInputs">Per .uclasses manifest file, the map of module name to the path of that module's UHT-written .classes.json, or null when the module has no reflected types. The files do not exist yet when this is called.</param>
	/// <param name="ReplaceModuleManifests">If the module manifests and the class manifests beside them must list only the modules of this build. When true neither is merged with the on disk version when buildids match</param>
	/// <param name="FileToExecutableClassManifestInputs">Per .uclasses manifest beside a monolithic executable, the same map as FileToClassManifestInputs. Written with an empty build id and never merged with the on disk version: nothing else writes these files</param>
	[Serializable]
	record WriteMetadataTargetInfo(FileReference? ProjectFile, FileReference? VersionFile, BuildVersion? Version, FileReference? ReceiptFile, TargetReceipt? Receipt, Dictionary<FileReference, ModuleManifest> FileToManifest, Dictionary<FileReference, LoadOrderManifest>? FileToLoadOrderManifest, bool MergeModules, Dictionary<FileReference, Dictionary<string, FileReference?>> FileToClassManifestInputs, bool ReplaceModuleManifests, Dictionary<FileReference, Dictionary<string, FileReference?>> FileToExecutableClassManifestInputs)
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
		public const int CurrentVersionNumber = 4;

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
		/// <param name="arguments">Command line arguments</param>
		/// <returns>Exit code</returns>
		/// <param name="logger"></param>
		public async Task<int> ExecuteAsync(CommandLineArguments arguments, ILogger logger)
		{
			// Acquire a different mutex to the regular UBT instance, since this mode will be called as part of a build. We need the mutex to ensure that building two modular configurations 
			// in parallel don't clash over writing shared *.modules files (eg. DebugGame and Development editors).
			string mutexName = GlobalSingleInstanceMutex.GetUniqueMutexForPath("UnrealBuildTool_WriteMetadata", Unreal.RootDirectory);
			using (await SingleInstanceMutex.AcquireAsync(mutexName))
			{
				return await ExecuteInternalAsync(arguments, logger);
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

			bool noManifestChanges = arguments.HasOption("-NoManifestChanges");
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

			// Read all the existing manifests and merge them into the new ones if they have the same build id, unless merging modules or replacing the manifests
			if (!targetInfo.MergeModules && !targetInfo.ReplaceModuleManifests)
			{
				// A module this build writes to one folder must not keep an older entry in another folder's manifest: the module manager takes the first
				// entry it finds for a name, and UEBuildTarget.CleanStaleModules has already deleted the old binary.
				HashSet<string> modulesWrittenByThisBuild = [.. targetInfo.FileToManifest.Values.SelectMany(x => x.ModuleNameToFileName.Keys)];
				foreach (KeyValuePair<FileReference, ModuleManifest> pair in targetInfo.FileToManifest)
				{
					if (TryReadManifest(pair.Key, logger, out ModuleManifest? sourceManifest) && sourceManifest.BuildId == buildId)
					{
						MergeManifests(sourceManifest, pair.Value, pair.Key.Directory, modulesWrittenByThisBuild, logger);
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

					// Note that if a manifest is out of date, we should have generated a new build id causing the contents to differ.
					string outputText;
#pragma warning disable CA2000 // False positive, the using statement disposes it
					using (StringWriter writer = new())
#pragma warning restore CA2000
					{
						manifest.Write(writer);
						outputText = writer.ToString();
					}
					await WriteIfChangedAsync(manifestFile, outputText, noManifestChanges, logger);
				}
			}

			await WriteClassManifestsAsync(targetInfo, buildId, noManifestChanges, logger);

			// The manifest beside a monolithic executable lists the modules linked into it, precompiled ones aside. Nothing
			// else writes it and there is no sibling .modules to check a build id against, so it is neither merged nor
			// given a build id. It belongs to this one target and changes whenever its module set or types do, so the
			// no-manifest-changes check, which catches targets sharing a .modules file, doesn't apply to it.
			foreach ((FileReference classManifestFile, Dictionary<string, FileReference?> moduleToClassesJson) in targetInfo.FileToExecutableClassManifestInputs)
			{
				NativeClassManifest classManifest = NativeClassManifestJsonSerialization.Aggregate(String.Empty, moduleToClassesJson, logger);
				await WriteIfChangedAsync(classManifestFile, NativeClassManifestJsonSerialization.ToJsonString(classManifest), noManifestChanges: false, logger);
			}

			// Write load order manifests out.
			foreach (KeyValuePair<FileReference, LoadOrderManifest> pair in targetInfo.FileToLoadOrderManifest)
			{
				FileReference manifestFile = pair.Key;
				if (!Unreal.IsFileInstalled(manifestFile))
				{
					LoadOrderManifest manifest = pair.Value;

					string outputText;
					using (StringWriter writer = new())
					{
						manifest.Write(writer);
						outputText = writer.ToString();
					}
					await WriteIfChangedAsync(manifestFile, outputText, noManifestChanges, logger);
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
		/// Aggregate and write this step's native-class manifests: the per-directory .uclasses
		/// files, siblings of the .modules manifests.
		/// </summary>
		/// <remarks>
		/// Carries the same BuildId, recycling and no-manifest-changes discipline as the module
		/// manifests, and consumers validate the BuildId against the sibling .modules file. The
		/// manifest beside a monolithic executable has no sibling .modules; it is written separately,
		/// with an empty BuildId and without recycling.
		///
		/// Each file is compared before being written, so a run that changes nothing leaves the
		/// bytes alone and only touches the timestamp.
		/// </remarks>
		static async Task WriteClassManifestsAsync(WriteMetadataTargetInfo targetInfo, string? buildId, bool noManifestChanges, ILogger logger)
		{
			using TelemetrySpan _ = UbtTracer.StartActiveSpan("WriteClassManifests");

			// The manifest stamps a normalized (never null) build id, so the recycle comparison
			// below must use the same normalized value, or a null BuildId would never match a
			// previously written file and would silently drop every unchanged module.
			string classManifestBuildId = buildId ?? String.Empty;

			foreach ((FileReference classManifestFile, Dictionary<string, FileReference?> moduleToClassesJson) in targetInfo.FileToClassManifestInputs)
			{
				NativeClassManifest classManifest = NativeClassManifestJsonSerialization.Aggregate(classManifestBuildId, moduleToClassesJson, logger);
				if (!targetInfo.MergeModules &&
					!targetInfo.ReplaceModuleManifests &&
					NativeClassManifestJsonSerialization.TryRead(classManifestFile, out NativeClassManifest? existingClassManifest, logger) &&
					existingClassManifest.BuildId == classManifestBuildId)
				{
					// Recycle only modules this step knows nothing about - those belong to another
					// target sharing the directory. A module this step was asked about but could
					// not read must stay absent, because reinstating its previous list would
					// present stale data as authoritative.
					foreach ((string moduleName, UhtModuleClasses moduleClasses) in existingClassManifest.Modules)
					{
						if (!moduleToClassesJson.ContainsKey(moduleName))
						{
							classManifest.Modules.Add(moduleName, moduleClasses);
						}
					}
				}

				await WriteIfChangedAsync(classManifestFile, NativeClassManifestJsonSerialization.ToJsonString(classManifest), noManifestChanges, logger);
			}
		}

		/// <summary>
		/// Write a manifest only when its text differs from what is already on disk, touching the
		/// timestamp otherwise so the action does not look out of date next build.
		/// </summary>
		static async Task WriteIfChangedAsync(FileReference file, string outputText, bool noManifestChanges, ILogger logger)
		{
			if (FileReference.Exists(file))
			{
				string currentText = await FileReference.ReadAllTextAsync(file);
				if (currentText == outputText)
				{
					FileReference.SetLastWriteTime(file, DateTime.Now);
					return;
				}
				if (noManifestChanges)
				{
					logger.LogError(
						"Build modifies {File}. This is not permitted. Before:\n    {OldFile}\nAfter:\n    {NewFile}",
						file,
						currentText.Replace("\n", "\n    ", StringComparison.Ordinal),
						outputText.Replace("\n", "\n    ", StringComparison.Ordinal));
				}
			}
			DirectoryReference.CreateDirectory(file.Directory);
			await FileReference.WriteAllTextAsync(file, outputText);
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
		/// <param name="manifest">If successful, receives the manifest that was read</param>
		/// <returns>True if the manifest was read correctly, false otherwise</returns>
		public static bool TryReadManifest(FileReference manifestFileName, ILogger logger, [NotNullWhen(true)] out ModuleManifest? manifest)
		{
			if (FileReference.Exists(manifestFileName))
			{
				try
				{
					manifest = ModuleManifest.Read(manifestFileName);
					return true;
				}
				catch (Exception ex)
				{
					logger.LogWarning("Unable to read '{ManifestFileName}'; ignoring.", manifestFileName);
					logger.LogInformation("{Ex}", ExceptionUtils.FormatExceptionDetails(ex));
				}
			}

			manifest = null;
			return false;
		}

		/// <summary>
		/// Merge the entries of an existing manifest into a new one, for modules this build did not write. An entry is dropped when this build
		/// writes the module to another folder, or when its file is gone from the manifest's folder.
		/// </summary>
		/// <param name="sourceManifest">The manifest read from disk</param>
		/// <param name="targetManifest">The manifest this build writes, which receives the surviving entries</param>
		/// <param name="manifestDirectory">Folder both manifests describe</param>
		/// <param name="modulesWrittenByThisBuild">Every module this build writes, in any folder</param>
		/// <param name="logger">Logger for output</param>
		static void MergeManifests(ModuleManifest sourceManifest, ModuleManifest targetManifest, DirectoryReference manifestDirectory, HashSet<string> modulesWrittenByThisBuild, ILogger logger)
		{
			foreach (KeyValuePair<string, string> modulePair in sourceManifest.ModuleNameToFileName)
			{
				if (targetManifest.ModuleNameToFileName.ContainsKey(modulePair.Key))
				{
					continue;
				}
				if (modulesWrittenByThisBuild.Contains(modulePair.Key))
				{
					logger.LogDebug("Dropping manifest entry for {Module} from {Directory}: this build writes it to another folder", modulePair.Key, manifestDirectory);
					continue;
				}
				if (!FileReference.Exists(FileReference.Combine(manifestDirectory, modulePair.Value)))
				{
					logger.LogDebug("Dropping manifest entry for {Module} from {Directory}: {File} no longer exists", modulePair.Key, manifestDirectory, modulePair.Value);
					continue;
				}
				targetManifest.ModuleNameToFileName.Add(modulePair.Key, modulePair.Value);
			}
		}
	}
}

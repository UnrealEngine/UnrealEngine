// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using AutomationTool;
using AutomationUtils;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Data;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Threading.Tasks;
using UnrealBuildBase;
using UnrealBuildTool;

namespace AutomationScripts.Oplog
{
	/// <summary>
	/// Reads a cooked package oplog from the Zen store, builds a dependency graph, assigns
	/// packages to chunks using a configurable <see cref="ChunkAssigner"/>, and writes
	/// pakchunkN.txt / pakchunklist.txt manifests compatible with CreatePaksUsingChunkManifests.
	/// </summary>
	/// <remarks>
	/// Parameters:
	/// <code>
	///   -Project=&lt;path&gt;      Path to the .uproject file (required — derives the project name)
	///   -ZenHost=&lt;host&gt;      Zen server hostname  (default: localhost)
	///   -ZenPort=&lt;port&gt;      Zen server port       (default: 8558)
	///   -ProjectId=&lt;id&gt;     Zen project ID
	///   -OplogId=&lt;id&gt;       Zen oplog ID
	///   -Platform=&lt;name&gt;    Target platform, e.g. WindowsClient
	///   -CookDir=&lt;path&gt;     Root of the cooked output directory
	///   -OutputDir=&lt;path&gt;   Where to write the chunk manifest files
	///   -GameIni=&lt;path&gt;     Optional: path to a Game.ini used to select a ChunkAssigner
	///   -ChunkAssignmentOpName={name}  Optional: write the op as ChunkAssignment.{name} (see ProjectParams.ResolveChunkAssignmentOpKey)
	/// </code>
	/// The chunk assigner can be overridden per-project via DefaultGame.ini:
	/// <code>
	///   [/Script/UnrealEd.ProjectPackagingSettings]
	///   ChunkAssigner=MyCustomAssignerName
	/// </code>
	/// </remarks>
	[Help("Generates pak chunk manifests from an oplog fetched from the Zen cook store.")]
	[Help("Project=<path>", "Path to the .uproject for this operation.")]
	[Help("ZenHost=<host>", "Zen server hostname (default: localhost)")]
	[Help("ZenPort=<port>", "Zen server port (default: 8558)")]
	[Help("ProjectId=<id>", "Zen project ID")]
	[Help("OplogId=<id>", "Zen oplog ID")]
	[Help("Target=<name>", "Target name to read receipt for (e.g. MyGameClient)")]
	[Help("Configuration=<name>", "Target configuration (default: Development)")]
	[Help("Platform=<name>", "Target platform (e.g. Win64)")]
	[Help("CookPlatform=<name>", "Target platform (e.g. WindowsClient)")]
	[Help("CookDir=<path>", "Root of the cooked output directory")]
	[Help("OutputDir=<path>", "Directory to write pakchunkN.txt / pakchunklist.txt")]
	[Help("GameIni=<path>", "Optional path to a Game.ini for custom assigner selection")]
	[Help("SkipLocalization", "If localization data should not be generated")]
	[Help("ForceCompressed", "Compress files even when the project packaging settings disable compression")]
	[Help("ForceUncompressed", "Do not compress files even when the project packaging settings enable compression")]
	[Help("ChunkAssignmentOpName=<name>", "Write the op as ChunkAssignment.<name> next to the op packaging reads, and skip the steps that feed packaging")]
	public class OplogChunkAssigner : BuildCommand
	{
#nullable enable
		public override void ExecuteBuild()
		{
			// ---- Parse parameters ----
			string ProjectFilePath = ParseParamValue("Project") ?? throw new AutomationException("-Project is required");
			FileReference ProjectFile = new FileReference(ProjectFilePath);

			string zenHost = ParseParamValue("ZenHost", "localhost");
			int zenPort = int.Parse(ParseParamValue("ZenPort", "8558") ?? "8558");
			string projectId = ParseParamValue("ProjectId", ProjectUtils.GetProjectPathId(ProjectFile));
			string oplogId = ParseParamValue("OplogId") ?? throw new AutomationException("-OplogId is required");
			string targetName = ParseParamValue("Target") ?? throw new AutomationException("-Target is required");
			string configName = ParseParamValue("Configuration", "Development") ?? "Development";
			string platform = ParseParamValue("Platform") ?? throw new AutomationException("-Platform is required");
			string cookPlatform = ParseParamValue("CookPlatform") ?? throw new AutomationException("-CookPlatform is required");
			string cookDir = ParseParamValue("CookDir") ?? throw new AutomationException("-CookDir is required");
			string outputDir = ParseParamValue("OutputDir") ?? throw new AutomationException("-OutputDir is required");
			string chunkAssignerName = ParseParamValue("ChunkAssigner") ?? string.Empty;
			bool skipLocalization = ParseParam("SkipLocalization");
			bool forceCompressed = ParseParam("ForceCompressed");
			bool forceUncompressed = ParseParam("ForceUncompressed");
			string? chunkAssignmentOpName = ParseParamValue("ChunkAssignmentOpName");

			ZenRunContext.GetRobustHostNameAndPortStrings(zenHost, zenPort,
				out string SocketHostNameAndPort, out string HttpHostNameAndPort);
			Run(ProjectFile, SocketHostNameAndPort, HttpHostNameAndPort, projectId, oplogId, targetName, configName, platform, cookPlatform, cookDir, outputDir, skipLocalization, this, chunkAssignerName,
				forceCompressed: forceCompressed, forceUncompressed: forceUncompressed, chunkAssignmentOpName: chunkAssignmentOpName);
		}

		/// <summary>
		/// The directory that LocResChunker writes its per-chunk localization to, in the cook output layout. Each chunk
		/// assignment clears it first, and staging stages it after the cooked files.
		/// </summary>
		public static DirectoryReference GetLocalizationChunksDir(DirectoryReference ProjectDir, string CookPlatform)
		{
			// ClearLocalizationChunksDir deletes this directory recursively
			ValidateCookPlatformDirectoryName(CookPlatform);
			return DirectoryReference.Combine(ProjectDir, "Saved", "LocalizationChunks", CookPlatform);
		}

		/// <summary>The cook platform names a directory that a run deletes from, so it must be one directory name.</summary>
		private static void ValidateCookPlatformDirectoryName(string CookPlatform)
		{
			if (string.IsNullOrEmpty(CookPlatform) || CookPlatform == "." || CookPlatform == ".." || CookPlatform.IndexOfAny(['/', '\\', ':']) >= 0 || CookPlatform.IndexOfAny(Path.GetInvalidFileNameChars()) >= 0)
			{
				throw new AutomationException("Cook platform '{0}' is not a valid directory name.", CookPlatform);
			}
		}

		/// <summary>
		/// Where a run that writes a named chunk assignment op writes its chunk_assignments.json and assigner metadata. Outside the
		/// cook output and its Metadata dir, so nothing stages or uploads it, and a run of the default op does not clear it.
		/// </summary>
		public static DirectoryReference GetNamedRunOutputDir(DirectoryReference ProjectDir, string CookPlatform, string OpName)
		{
			// The run deletes the *.txt and *.json files of an earlier run under it
			ValidateCookPlatformDirectoryName(CookPlatform);
			return DirectoryReference.Combine(ProjectDir, "Saved", "ChunkAssignment", CookPlatform, OpName);
		}

		/// <summary>
		/// Delete the localization chunks of an earlier run. Staging takes every file in this directory. Thus each run that
		/// can stage it must clear it first, also when the chunk assignment does not run.
		/// </summary>
		public static void ClearLocalizationChunksDir(DirectoryReference ProjectDir, string CookPlatform)
		{
			// A context that is not cooked has no cook platform, and thus no localization chunks
			if (string.IsNullOrEmpty(CookPlatform))
			{
				return;
			}

			DirectoryReference localizationChunksDir = GetLocalizationChunksDir(ProjectDir, CookPlatform);
			if (DirectoryReference.Exists(localizationChunksDir))
			{
				Logger.LogInformation("Clearing localization chunks dir: {Dir}", localizationChunksDir);
				DirectoryReference.Delete(localizationChunksDir, true);
			}
		}

		/// <summary>
		/// Run OplogChunkAssigner from a staging context, deriving parameters from ProjectParams and DeploymentContext.
		/// </summary>
		public static void RunFromStagingContext(ProjectParams Params, DeploymentContext SC)
		{
			if (string.IsNullOrEmpty(SC.PackageStoreData.ZenServerStore.ProjectId) || string.IsNullOrEmpty(SC.PackageStoreData.ZenServerStore.OplogId))
			{
				throw new AutomationException("SC.PackageStoreData.ZenServerStore must be loaded before performing chunk assignment. Ensure LoadPackageStoreData was called.");
			}

			FileReference ProjectFile = Params.RawProjectPath;
			string projectId = SC.PackageStoreData.ZenServerStore.ProjectId;
			string oplogId = SC.PackageStoreData.ZenServerStore.OplogId;
			string targetName = SC.StageTargets.Count > 0 ? SC.StageTargets[0].Receipt.TargetName : string.Empty;
			string configName = SC.StageTargetConfigurations.FirstOrDefault().ToString();
			string platform = SC.StageTargetPlatform.PlatformType.ToString();
			string cookPlatform = SC.CookPlatform;
			string cookDir = SC.PlatformCookDir.FullName;
			string outputDir = Path.Combine(SC.MetadataDir.FullName, "ChunkManifest");
			// LocResChunker splits the localization targets of the base project. A DLC build stages only the localization of its
			// plugin (see the DLC branch of CreateStagingManifest), so it skips the split.
			bool skipLocalization = Params.SkipChunkAssignerLocalization || Params.HasDLCName;

			ZenRunContext.GetRobustHostNameAndPortStrings(SC.PackageStoreData.ZenServerStore.HostName, SC.PackageStoreData.ZenServerStore.HostPort,
				out string SocketHostNameAndPort, out string HttpHostNameAndPort);
			Run(ProjectFile, SocketHostNameAndPort, HttpHostNameAndPort, projectId, oplogId, targetName, configName, platform, cookPlatform, cookDir, outputDir, skipLocalization, context: null, Params.ChunkAssigner, Params.ConfigOverrideParams, stagingContext: SC,
				forceCompressed: Params.ForceCompressed, forceUncompressed: Params.ForceUncompressed,
				overrideEncryptionKeyGuid: GetStagingEncryptionKeyOverride(Params.DLCOverrideEncryptionKeyGuid, Params.SkipEncryption),
				overrideCryptoSettings: Params.DLCOverrideCryptoSettings, chunkAssignmentOpName: Params.ChunkAssignmentOpName);
		}

		/// <summary>
		/// The module encryption key that staging gives the chunk assigner to stamp on the containers: none under -SkipEncryption. Staging
		/// then creates the paks and containers without a keychain, so a container with a key would fail in IoStore.
		/// </summary>
		internal static string? GetStagingEncryptionKeyOverride(string? overrideEncryptionKeyGuid, bool skipEncryption)
		{
			return skipEncryption ? null : overrideEncryptionKeyGuid;
		}

		/// <summary>
		/// Staging intermediate for the chunk assigner's packaging-specific verse lookup.
		/// </summary>
		public static FileReference GetGameFeatureVersePathsBinFile(FileReference ProjectFile, string cookPlatform)
		{
			return FileReference.Combine(ProjectFile.Directory, "Intermediate", "Staging", cookPlatform, "GameFeatureVersePaths.bin");
		}

		/// <summary>
		/// Resolves whether files are compressed, in the same order staging resolves Params.Compressed: -ForceCompressed
		/// wins, then -ForceUncompressed, then the project's bCompressed packaging setting.
		/// </summary>
		internal static bool ResolveCompressed(bool iniCompressed, bool forceCompressed, bool forceUncompressed)
		{
			if (forceCompressed)
			{
				return true;
			}
			if (forceUncompressed)
			{
				return false;
			}
			return iniCompressed;
		}

		/// <summary>
		/// Writes GameFeatureVersePaths.bin for a stage that does not run chunk assignment (no paks, e.g. zen loose file
		/// streaming), using the assigner's standalone packaging map. Does not read the oplog.
		/// </summary>
		public static void WriteGameFeatureVersePathsFromStagingContext(ProjectParams Params, DeploymentContext SC, FileReference BinPath)
		{
			TargetReceipt? Receipt = SC.StageTargets.Count > 0 ? SC.StageTargets[0].Receipt : null;
			if (Receipt == null)
			{
				Logger.LogInformation("Skipping GameFeatureVersePaths.bin: no stage target receipt");
				return;
			}

			UnrealTargetPlatform TargetPlatform = SC.StageTargetPlatform.PlatformType;
			(ChunkAssigner assigner, _, _) = CreateAssigner(
				Params.RawProjectPath, TargetPlatform, Receipt, Params.ChunkAssigner, Params.ConfigOverrideParams);
			assigner.WriteGameFeatureVersePaths(Receipt, TargetPlatform, jsonPath: null, binPath: BinPath);
		}

		private static (ChunkAssigner Assigner, ConfigHierarchy EngineIni, ConfigHierarchy GameIni) CreateAssigner(
			FileReference ProjectFile,
			UnrealTargetPlatform TargetPlatform,
			TargetReceipt? Receipt,
			string? chunkAssignerName,
			IReadOnlyList<string>? configOverrides)
		{
			// ---- Initialize class registries ----
			{
				Dictionary<string, Type> classRegistry = BuildRegistry([typeof(OplogEntry), typeof(ChunkAssigner)]);
				OplogEntry.s_registry = classRegistry;
				ChunkAssigner.s_registry = classRegistry;
			}

			// ---- Select chunk assigner ----
			// Apply any -ini: config overrides the caller forwarded (e.g. ContentWorker forwards its per-plugin
			// EnableIAS switch) so the assigner's Configure() can read them from the config hierarchy.
			string[]? CustomConfigArgs = (configOverrides != null && configOverrides.Count > 0) ? configOverrides.ToArray() : null;
			ConfigHierarchy ReadConfig(ConfigHierarchyType Type) => ConfigCache.ReadHierarchy(
				Type,
				ProjectFile.Directory,
				TargetPlatform,
				customArgs: CustomConfigArgs,
				includePluginsForTargetType: Receipt?.TargetType);
			ConfigHierarchy engineIni = ReadConfig(ConfigHierarchyType.Engine);
			ConfigHierarchy gameIni = ReadConfig(ConfigHierarchyType.Game);

			// ---- Create the chunk assigner ----
			// The assigner is selected from the config as read so far (no assigner writes the ChunkAssigner key). Before it is
			// configured, the config files it generates are deleted (ClearGeneratedIniFiles) and the config is read again, so
			// it never reads an earlier run's output back as input.
			(ConfigHierarchy EngineIni, ConfigHierarchy GameIni) ReadAssignerConfig(ChunkAssigner newAssigner)
			{
				if (newAssigner.ClearGeneratedIniFiles)
				{
					IReadOnlyList<FileReference> clearedFiles = newAssigner.DeleteGeneratedIniFiles(ProjectFile, TargetPlatform, Receipt);
					foreach (FileReference clearedFile in clearedFiles)
					{
						Logger.LogInformation("OplogChunkAssigner: cleared generated config {File} before reading config", clearedFile);
					}
					if (clearedFiles.Count > 0)
					{
						ConfigCache.InvalidateCaches();
						engineIni = ReadConfig(ConfigHierarchyType.Engine);
						gameIni = ReadConfig(ConfigHierarchyType.Game);
					}
				}
				return (engineIni, gameIni);
			}

			ChunkAssigner assigner;
			if (!string.IsNullOrEmpty(chunkAssignerName))
			{
				assigner = ChunkAssigner.Create(chunkAssignerName);
				(engineIni, gameIni) = ReadAssignerConfig(assigner);
				assigner.Configure(ProjectFile, engineIni, gameIni);
			}
			else
			{
				assigner = ChunkAssigner.CreateFromConfig(ProjectFile, gameIni, ReadAssignerConfig);
			}

			ArgumentNullException.ThrowIfNull(assigner, "Invalid chunk assigner");
			return (assigner, engineIni, gameIni);
		}

		private static void Run(
			FileReference ProjectFile,
			string SocketHostNameAndPort,
			string HttpHostNameAndPort,
			string projectId,
			string oplogId,
			string targetName,
			string configName,
			string platform,
			string cookPlatform,
			string cookDir,
			string outputDir,
			bool skipLocalization,
			BuildCommand? context,
			string? chunkAssignerName = null,
			IReadOnlyList<string>? configOverrides = null,
			DeploymentContext? stagingContext = null,
			bool forceCompressed = false,
			bool forceUncompressed = false,
			string? overrideEncryptionKeyGuid = null,
			EncryptionAndSigning.CryptoSettings? overrideCryptoSettings = null,
			string? chunkAssignmentOpName = null)
		{
			string opKey = ProjectParams.ResolveChunkAssignmentOpKey(chunkAssignmentOpName);
			ChunkAssignmentRunSteps steps = ChunkAssignmentRunSteps.For(opKey);
			if (!steps.IsDefaultOp)
			{
				// The chunk_assignments.json and assigner metadata of the ChunkAssignment op stay where they are
				outputDir = GetNamedRunOutputDir(ProjectFile.Directory, cookPlatform, chunkAssignmentOpName!).FullName;
			}

			Logger.LogInformation("OplogChunkAssigner starting.");
			Logger.LogInformation("  Zen:      {HttpHostNameAndPort}, project={ProjectId}, oplog={OplogId}", HttpHostNameAndPort, projectId, oplogId);
			Logger.LogInformation("  Target:   {Target} {Configuration}", targetName, configName);
			Logger.LogInformation("  Platform: {Platform}", platform);
			Logger.LogInformation("  CookPlatform: {CookPlatform}", cookPlatform);
			Logger.LogInformation("  CookDir:  {CookDir}", cookDir);
			Logger.LogInformation("  OutputDir:{OutputDir}", outputDir);
			Logger.LogInformation("  Op:       {OpKey}", opKey);
			if (!steps.IsDefaultOp)
			{
				Logger.LogInformation("  {OpKey} is not read by packaging: this run skips the assigner's own ops, GameFeatureVersePaths.bin, ChunkAssignerCommandlet and LocResChunker.", opKey);
			}

			Logger.LogInformation($"Clearing output dir: {outputDir}");
			var OutputFilesDir = new DirectoryInfo(outputDir);
			if (OutputFilesDir.Exists)
			{
				OutputFilesDir.GetFiles("*.txt", SearchOption.AllDirectories).ToList().ForEach(File => File.Delete());
				OutputFilesDir.GetFiles("*.json", SearchOption.AllDirectories).ToList().ForEach(File => File.Delete());
			}

			// The localization chunks of an earlier run do not match this chunk assignment, and staging takes every file
			// in this directory. Clear it on every run, also when this run skips localization. A named run keeps the ones of
			// the ChunkAssignment op, which it does not replace.
			if (steps.RunLocResChunker)
			{
				ClearLocalizationChunksDir(ProjectFile.Directory, cookPlatform);
			}

			// ---- Read target receipt (only when there is a stage target) ----
			// When SC.StageTargets is empty there is no target to read a receipt from, so Receipt stays null.
			// This could happen when running a DLC pak and using post cook chunk assignment for DLCs.
			UnrealTargetPlatform TargetPlatform = UnrealTargetPlatform.Parse(platform);
			TargetReceipt? Receipt = null;
			if (!string.IsNullOrEmpty(targetName))
			{
				UnrealTargetConfiguration TargetConfig = (UnrealTargetConfiguration)Enum.Parse(typeof(UnrealTargetConfiguration), configName, ignoreCase: true);
				DirectoryReference ReceiptBaseDir = ProjectFile.Directory;
				FileReference ReceiptFileName = TargetReceipt.GetDefaultPath(ReceiptBaseDir, targetName, TargetPlatform, TargetConfig, null);
				if (!FileReference.Exists(ReceiptFileName))
				{
					throw new AutomationException($"Missing receipt '{ReceiptFileName}'. Check that this target has been built. UBT can be ran with SkipBuild=\"true\" to only create this file.");
				}
				if (!TargetReceipt.TryRead(ReceiptFileName, out Receipt))
				{
					throw new AutomationException("Missing or invalid target receipt ({0})", ReceiptFileName);
				}
				Logger.LogInformation("  Receipt:  {ReceiptFileName}", ReceiptFileName);
			}
			else
			{
				Logger.LogInformation("  Receipt:  (none - no stage targets)");
			}

			(ChunkAssigner assigner, ConfigHierarchy engineIni, ConfigHierarchy gameIni) = CreateAssigner(
				ProjectFile, TargetPlatform, Receipt, chunkAssignerName, configOverrides);

			// ---- Read oplog entries from Zen server ----
			var reader = new OplogReader(SocketHostNameAndPort, HttpHostNameAndPort, projectId, oplogId, gameIni);
			bool ReadRuntimeDependencies = true;
			IReadOnlyList<OplogEntry> entries = reader.ReadEntries(ReadRuntimeDependencies);

			// ---- Give the assigner an oplog writer ----
			// So it can append its own post-assignment ops (e.g. InstallManifest). Reused below for the ChunkAssignment op.
			// A named run gives it none: those ops have fixed keys, and packaging would read the named run's versions.
			var oplogWriter = new OplogWriter(SocketHostNameAndPort, HttpHostNameAndPort, projectId, oplogId);
			assigner.OplogWriter = steps.GiveAssignerWriter ? oplogWriter : null;
			assigner.MetadataOutputDir = outputDir;
			assigner.StagingContext = stagingContext;
			if (skipLocalization)
			{
				assigner.SkipLocalization = true;
			}

			// ---- Assign packages to chunks ----
			ChunkAssignments assignments = assigner.AssignChunks(entries, TargetPlatform, Receipt);

			// ---- Bring every UfsPath onto the mount relative form the directory index needs ----
			// Done here rather than in each assigner so a new assigner cannot forget it, and so no container
			// can end up with a mix of prefixed and unprefixed entries.
			assignments.ApplyUfsPathPrefix();

			string normalizedCookDir = cookDir.Replace('/', Path.DirectorySeparatorChar).TrimEnd(Path.DirectorySeparatorChar);

			// DLC staging does not consume the base project's lookup and must not replace or delete it.
			if (stagingContext?.DLCRoot == null)
			{
				FileReference versePathsBin = GetGameFeatureVersePathsBinFile(ProjectFile, cookPlatform);
				// An assigner without lookup output must not reuse a previous invocation's file.
				if (FileReference.Exists(versePathsBin))
				{
					FileReference.Delete(versePathsBin);
				}
				if (Receipt != null && steps.WriteVersePaths)
				{
					// ---- Emit GameFeatureVersePaths.bin during pak ----
					assigner.WriteGameFeatureVersePaths(Receipt, TargetPlatform, jsonPath: null, binPath: versePathsBin);
					Logger.LogInformation("OplogChunkAssigner: requested GameFeatureVersePaths.bin at {Path} (no-op if the assigner does not override it).", versePathsBin.FullName);
				}
			}

			// ---- Stamp the module encryption key ----
			// A DLC build with its own module key encrypts every container with it, as the staging manifest path does. The key
			// goes on the containers before the packaging flags, which force full encryption of a container that has one.
			// Only staging sets the override. The standalone command has no ProjectParams, so it leaves the containers as they are.
			int keyedContainers = assignments.ApplyEncryptionKeyOverride(overrideEncryptionKeyGuid);
			if (!string.IsNullOrEmpty(overrideEncryptionKeyGuid))
			{
				Logger.LogInformation("OplogChunkAssigner: gave encryption key {Guid} to {Count} of {Total} containers (the rest already had a key).",
					overrideEncryptionKeyGuid, keyedContainers, assignments.ContainerChunks.Count);
			}

			// ---- Stamp per-file packaging flags (compress / encrypt / rehydrate) ----
			// Known issue, for base game and DLC builds alike: -SkipEncryption does not reach these flags. Staging creates the
			// containers without a keychain under it, but the keychain's own settings (e.g. bEnablePakIniEncryption) still flag files
			// for encryption here, and IoStore then fails to find a key for them. Under -SkipEncryption no file should be flagged.
			{
				EncryptionAndSigning.CryptoSettings cryptoSettings = PackagingFileFlags.ResolveKeychain(overrideCryptoSettings,
					() => EncryptionAndSigning.ParseCryptoSettings(ProjectFile.Directory, TargetPlatform, Log.Logger));

				gameIni.GetBool("/Script/UnrealEd.ProjectPackagingSettings", "bCompressed", out bool bIniCompressed);
				bool bCompressed = ResolveCompressed(bIniCompressed, forceCompressed, forceUncompressed);
				if (bCompressed != bIniCompressed)
				{
					Logger.LogInformation("OplogChunkAssigner: compression {State} by {Flag} (project bCompressed={IniCompressed}).",
						bCompressed ? "enabled" : "disabled", forceCompressed ? "-ForceCompressed" : "-ForceUncompressed", bIniCompressed);
				}
				gameIni.GetBool("/Script/UnrealEd.ProjectPackagingSettings", "bRehydrateAssets", out bool bRehydrateAssets);

				gameIni.GetArray("/Script/UnrealEd.ProjectPackagingSettings", "FileExtensionsToSkipCompressionInPak", out List<string>? skipCompressionList);
				HashSet<string>? skipCompression = skipCompressionList != null ? new HashSet<string>(skipCompressionList) : null;

				gameIni.GetArray("/Script/UnrealEd.ProjectPackagingSettings", "FileExtensionsToSkipEncryptionInPak", out List<string>? skipEncryptionList);
				HashSet<string>? skipEncryption = skipEncryptionList != null ? new HashSet<string>(skipEncryptionList) : null;

				// Per-container compression overrides. A container matching AllowPerChunkCompressionWildcard
				// uses its own decision (compressed only when it also matches CompressedChunkWildcard);
				// everything else follows the global bCompressed. Mirrors AssetRegistryGenerator's pak path.
				gameIni.GetArray("/Script/UnrealEd.ProjectPackagingSettings", "CompressedChunkWildcard", out List<string>? compressedChunkWildcards);
				gameIni.GetArray("/Script/UnrealEd.ProjectPackagingSettings", "AllowPerChunkCompressionWildcard", out List<string>? allowPerChunkCompressionWildcards);

				assignments.ApplyPackagingFlags(bCompressed, bRehydrateAssets, cryptoSettings, skipCompression, skipEncryption,
					compressedChunkWildcards, allowPerChunkCompressionWildcards);
			}

			// ---- Write chunk_assignments.json (debug-only; oplog op is authoritative) ----
			var jsonWriter = new ChunkAssignmentJsonWriter();
			jsonWriter.Write(assignments, outputDir);

			// ---- Append ChunkAssignment op to the Zen oplog ----
			// A named run exists to write its op, so for it a failed write propagates.
			try
			{
				jsonWriter.WriteOp(assignments, oplogWriter, opKey);
			}
			catch (System.Exception ex) when (steps.IsDefaultOp)
			{
				Logger.LogWarning("Failed to append ChunkAssignment op to oplog ({Proj}.{Oplog}): {Msg}. " +
					"chunk_assignments.json was still written.",
					projectId, oplogId, ex.Message);
			}

			// ---- Run Commandlet ----
			if (!steps.RunCommandlet)
			{
				Logger.LogInformation("ChunkAssignerCommandlet reads the {DefaultOpKey} op, so it does not run for {OpKey}.", ProjectParams.DefaultChunkAssignmentOpKey, opKey);
			}
			else if (!assigner.SkipChunkAssignerCommandlet)
			{
				// Commandlet is used to fixup the AssetRegistry.bin; LocResChunker tool below used to write out the localization files.
				StringBuilder CommandletArgs = new();
				CommandletArgs.Append($" -CookDir=\"{normalizedCookDir}\"");
				CommandletArgs.Append($" -Platform=\"{cookPlatform}\"");
				// ChunkAssignerCommandlet reads chunk assignments from the per-platform Zen
				// oplog (ChunkAssignment op written above)
				CommandletArgs.Append($" -ProjectId=\"{projectId}\"");
				CommandletArgs.Append($" -OplogId=\"{oplogId}\"");

				// Always pass the registry paths. When a file is missing on disk (e.g. snapshot-import
				// machines) the commandlet falls back to materializing it from the Zen oplog, so the path
				// still identifies which loose file to read.
				FileReference AssetRegistryFile = new FileReference($"{normalizedCookDir}/{ProjectFile.GetFileNameWithoutAnyExtensions()}/AssetRegistry.bin");
				CommandletArgs.Append($" -AssetRegistryFile=\"{AssetRegistryFile.FullName}\"");
				if (!AssetRegistryFile.ToFileInfo().Exists)
				{
					Logger.LogInformation($"AssetRegistry.bin does not exist on disk at {AssetRegistryFile.FullName}; the commandlet will attempt to read it from the oplog.");
				}

				FileReference DevelopmentAssetRegistryFile = new FileReference($"{normalizedCookDir}/{ProjectFile.GetFileNameWithoutAnyExtensions()}/Metadata/DevelopmentAssetRegistry.bin");
				CommandletArgs.Append($" -DevelopmentAssetRegistryFile=\"{DevelopmentAssetRegistryFile.FullName}\"");
				if (!DevelopmentAssetRegistryFile.ToFileInfo().Exists)
				{
					Logger.LogInformation($"DevelopmentAssetRegistry.bin does not exist on disk at {DevelopmentAssetRegistryFile.FullName}; the commandlet will attempt to read it from the oplog.");
				}

				CommandUtils.RunCommandlet(ProjectFile, UnrealExe: null, "ChunkAssignerCommandlet", CommandletArgs.ToString());
			}

			// ---- Generate per-chunk localization with the standalone LocResChunker tool ----
			if (!steps.RunLocResChunker)
			{
				Logger.LogInformation("LocResChunker reads the {DefaultOpKey} op, so it does not run for {OpKey}.", ProjectParams.DefaultChunkAssignmentOpKey, opKey);
			}
			else if (assigner.SkipLocalization)
			{
				Logger.LogInformation("{Assigner} skips the split of the localization into chunks, so LocResChunker does not run.", assigner.GetType().Name);
			}
			else
			{
				RunLocResChunker(ProjectFile, projectId, oplogId, normalizedCookDir, GetLocalizationChunksDir(ProjectFile.Directory, cookPlatform), TargetPlatform, engineIni, configOverrides);
			}

			Logger.LogInformation("OplogChunkAssigner complete.");
		}

		/// <summary>
		/// Split localized text into per-chunk LocRes/LocMeta by running a standalone LocResChunker program,
		/// reading the chunk assignment from the same Zen oplog the commandlet used.
		/// Replacement of the old ChunkAssignerCommandlet -GenerateLocalization. The output goes to
		/// <paramref name="localizationChunksDir"/>, not to the cook output, so the next incremental cook does not see it.
		/// </summary>
		private static void RunLocResChunker(
			FileReference ProjectFile,
			string projectId,
			string oplogId,
			string normalizedCookDir,
			DirectoryReference localizationChunksDir,
			UnrealTargetPlatform TargetPlatform,
			ConfigHierarchy engineIni,
			IReadOnlyList<string>? configOverrides)
		{
			// LocResChunker is game-agnostic: it takes the IniPlatformName directly and the game's AssetManager config section for the named-pakchunk override
			string iniPlatformName = ConfigHierarchy.GetIniPlatformName(TargetPlatform);
			engineIni.GetString("/Script/Engine.Engine", "AssetManagerClassName", out string namedChunkSection);

			FileReference LocResChunkerExe = new FileReference(Path.Combine(
				Unreal.EngineDirectory.FullName, "Binaries",
				HostPlatform.Current.HostEditorPlatform.ToString(),
				$"LocResChunker{RuntimePlatform.ExeExtension}"));

			// Build the tool on demand when it is missing. An installed engine has no source to compile from, so
			// there it must be provided with the build instead.
			if (!FileReference.Exists(LocResChunkerExe) && !Unreal.IsEngineInstalled())
			{
				CommandUtils.RunUBT(CommandUtils.CmdEnv, Unreal.UnrealBuildToolDllPath,
					CommandUtils.UBTCommandline(null, "LocResChunker", HostPlatform.Current.HostEditorPlatform, UnrealTargetConfiguration.Development));
			}
			if (!FileReference.Exists(LocResChunkerExe))
			{
				throw new AutomationException("LocResChunker executable not found at {0} (built as a staging tool for source engines; on an installed engine it must ship with the build)", LocResChunkerExe.FullName);
			}

			StringBuilder Args = new();
			Args.Append($"-project=\"{ProjectFile.FullName}\"");
			Args.Append($" -ProjectId=\"{projectId}\"");
			Args.Append($" -OplogId=\"{oplogId}\"");
			Args.Append($" -CookDir=\"{normalizedCookDir}\"");
			DirectoryReference.CreateDirectory(localizationChunksDir);
			Args.Append($" -OutputDir=\"{localizationChunksDir.FullName}\"");
			Args.Append($" -Platform=\"{iniPlatformName}\"");
			if (!string.IsNullOrEmpty(namedChunkSection))
			{
				Args.Append($" -NamedPakChunkConfigSection=\"{namedChunkSection}\"");
			}
			// The chunk assigner read its config with these overrides. LocResChunker must read the same values.
			foreach (string configOverride in configOverrides ?? [])
			{
				Args.Append($" -{configOverride}");
			}

			Logger.LogInformation("Running LocResChunker for platform '{Platform}' ...", iniPlatformName);
			CommandUtils.RunAndLog(CommandUtils.CmdEnv, LocResChunkerExe.FullName, Args.ToString(),
				Options: ERunOptions.Default | ERunOptions.UTF8Output | ERunOptions.LoggingOfRunDuration);
		}


		public class OplogAttribute : Attribute
		{
			public string Name { get; }
			public OplogAttribute(string name) => Name = name;
		}
		internal static Dictionary<string, Type> BuildRegistry(Type[] Subclasses)
		{
			var registry = new ConcurrentDictionary<string, Type>(StringComparer.OrdinalIgnoreCase);
			Parallel.ForEach(ScriptManager.AllScriptAssemblies, asm =>
			{
				foreach (Type t in asm.GetTypes())
				{
					if (t.IsAbstract)
					{
						continue;
					}
					bool bIsSubclass = false;
					foreach (Type subclass in Subclasses)
					{
						if (t.IsSubclassOf(subclass))
						{
							bIsSubclass = true;
							break;
						}
					}
					if (!bIsSubclass)
					{
						continue;
					}

					OplogAttribute? attr = t.GetCustomAttribute<OplogAttribute>();
					if (attr != null)
					{
						registry[attr.Name] = t;
					}
				}
			});

			return new Dictionary<string, Type>(registry, StringComparer.OrdinalIgnoreCase);
		}
	}

	/// <summary>
	/// The steps of a chunk assignment run that write the inputs of packaging, or that read the ChunkAssignment op by its
	/// exact key. A run that writes a named op skips them all, so the packaged layout stays the one of the ChunkAssignment op.
	/// </summary>
	/// <param name="IsDefaultOp">The run writes the ChunkAssignment op.</param>
	/// <param name="GiveAssignerWriter">The assigner may append its own ops (e.g. InstallManifest).</param>
	/// <param name="WriteVersePaths">Write GameFeatureVersePaths.bin into the cook dir.</param>
	/// <param name="RunCommandlet">Run ChunkAssignerCommandlet, which rewrites AssetRegistry.bin from the ChunkAssignment op.</param>
	/// <param name="RunLocResChunker">Clear the localization chunks and write them from the ChunkAssignment op.</param>
	internal readonly record struct ChunkAssignmentRunSteps(bool IsDefaultOp, bool GiveAssignerWriter, bool WriteVersePaths, bool RunCommandlet, bool RunLocResChunker)
	{
		public static ChunkAssignmentRunSteps For(string opKey) => opKey == ProjectParams.DefaultChunkAssignmentOpKey
			? new(true, true, true, true, true)
			: new(false, false, false, false, false);
	}
}

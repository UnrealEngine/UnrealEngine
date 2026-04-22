// Copyright Epic Games, Inc. All Rights Reserved.

using AutomationTool;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using Microsoft.Win32;
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using System.Threading.Tasks;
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
	[Help("Platform=<name>", "Target platform (e.g. WindowsClient)")]
	[Help("CookDir=<path>", "Root of the cooked output directory")]
	[Help("OutputDir=<path>", "Directory to write pakchunkN.txt / pakchunklist.txt")]
	[Help("GameIni=<path>", "Optional path to a Game.ini for custom assigner selection")]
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
			string cookDir = ParseParamValue("CookDir") ?? throw new AutomationException("-CookDir is required");
			string outputDir = ParseParamValue("OutputDir") ?? throw new AutomationException("-OutputDir is required");

			Logger.LogInformation("OplogChunkAssigner starting.");
			Logger.LogInformation("  Zen:      {Host}:{Port}, project={ProjectId}, oplog={OplogId}",
				zenHost, zenPort, projectId, oplogId);
			Logger.LogInformation("  Target:   {Target} {Configuration}", targetName, configName);
			Logger.LogInformation("  Platform: {Platform}", platform);
			Logger.LogInformation("  CookDir:  {CookDir}", cookDir);
			Logger.LogInformation("  OutputDir:{OutputDir}", outputDir);

			// ---- Read target receipt ----
			UnrealTargetPlatform TargetPlatform = UnrealTargetPlatform.Parse(platform);
			UnrealTargetConfiguration TargetConfig = (UnrealTargetConfiguration)Enum.Parse(typeof(UnrealTargetConfiguration), configName, ignoreCase: true);
			DirectoryReference ReceiptBaseDir = ProjectFile.Directory;
			FileReference ReceiptFileName = TargetReceipt.GetDefaultPath(ReceiptBaseDir, targetName, TargetPlatform, TargetConfig, null);
			if (!FileReference.Exists(ReceiptFileName))
			{
				throw new AutomationException($"Missing receipt '{ReceiptFileName}'. Check that this target has been built. UBT can be ran with SkipBuild=\"true\" to only create this file.");
			}
			TargetReceipt? Receipt;
			if (!TargetReceipt.TryRead(ReceiptFileName, out Receipt))
			{
				throw new AutomationException("Missing or invalid target receipt ({0})", ReceiptFileName);
			}
			Logger.LogInformation("  Receipt:  {ReceiptFileName}", ReceiptFileName);

			// ---- Initialize class registries ----
			{
				Dictionary<string, Type> classRegistry = BuildRegistry([typeof(OplogEntry), typeof(ChunkAssigner)]);
				OplogEntry.s_registry = classRegistry;
				ChunkAssigner.s_registry = classRegistry;
			}

			// ---- Select chunk assigner ----
			ConfigHierarchy engineIni = ConfigCache.ReadHierarchy(
				ConfigHierarchyType.Engine,
				ProjectFile.Directory,
				TargetPlatform);
			ConfigHierarchy gameIni = ConfigCache.ReadHierarchy(
				ConfigHierarchyType.Game,
				ProjectFile.Directory,
				TargetPlatform);
			ChunkAssigner Assigner = ChunkAssigner.CreateFromConfig(ProjectFile, engineIni, gameIni);
			Assigner.context = this;

			// ----Read oplog entries from Zen server ----
			var reader = new OplogReader(zenHost, zenPort, projectId, oplogId, gameIni);
			IReadOnlyList<OplogEntry> entries = reader.ReadEntries();

			// ---- Assign packages to chunks ----
			IReadOnlyList<ChunkAssignmentEntry> chunkAssignment = Assigner.AssignChunks(entries, TargetPlatform, Receipt);

			// ---- Write chunk manifests ----
			// Strip the workspace root from the absolute cookDir to get the workspace-relative prefix
			// that is prepended to each oplog filename (e.g. "MyGame\Saved\Cooked\WindowsClient").
			// The workspace root is the parent of the project directory (e.g. D:\Workspace for D:\Workspace\MyGame).
			string workspaceRoot = (ProjectFile.Directory.ParentDirectory ?? ProjectFile.Directory).FullName
				.Replace('/', '\\').TrimEnd('\\');
			string normalizedCookDir = cookDir.Replace('/', '\\').TrimEnd('\\');
			string relativeCookDir = normalizedCookDir.StartsWith(workspaceRoot, System.StringComparison.OrdinalIgnoreCase)
				? normalizedCookDir.Substring(workspaceRoot.Length).TrimStart('\\')
				: normalizedCookDir;
			var writer = new ChunkManifestWriter(outputDir, relativeCookDir);
			writer.Write(chunkAssignment);

			Logger.LogInformation("OplogChunkAssigner complete.");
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
}

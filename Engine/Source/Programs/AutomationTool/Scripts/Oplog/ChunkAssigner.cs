// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using AutomationTool;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System;
using System.Collections.Generic;
using UnrealBuildTool;
using static AutomationScripts.Oplog.OplogChunkAssigner;

namespace AutomationScripts.Oplog
{
#nullable enable
	/// <summary>
	/// Abstract base class for chunk assignment transforms.
	/// Games can provide a custom implementation by:
	/// <list type="number">
	///   <item>Subclassing <see cref="ChunkAssigner"/>.</item>
	///   <item>Tagging the subclass with <c>[ChunkAssigner("MyAssignerName")]</c>.</item>
	///   <item>Setting <c>[/Script/UnrealEd.ProjectPackagingSettings] ChunkAssigner=MyAssignerName</c>
	///         in DefaultGame.ini.</item>
	/// </list>
	/// If no custom assigner is configured, the engine default (<see cref="DefaultChunkAssigner"/>) is used.
	/// <para>
	/// This mirrors the <c>CustomStageCopyHandler</c> extensibility pattern.
	/// </para>
	/// </summary>
	public abstract class ChunkAssigner
	{
		/// <summary>
		/// Zen oplog writer
		/// An assigner may use it to append its own post-assignment ops
		/// to the same oplog. Null when the assigner is run in a context with no
		/// oplog, so callers must null-check.
		/// </summary>
		public OplogWriter? OplogWriter { get; set; }

		/// <summary>
		/// Allows certain chunk assigners to specify if they need a fixup commandlet.
		/// Useful for DLC chunking where you might not want/need to update the AssetRegistry.bin
		/// </summary>
		public virtual bool SkipChunkAssignerCommandlet { get; set; } = false;

		/// <summary>
		/// Allows certain chunk assigners to specify if the config files they generate (<see cref="GetGeneratedIniFiles"/>)
		/// are deleted before the config they get in <see cref="Configure"/> is read. Those files are the output of an earlier
		/// run, of this assigner or of another one, so reading them back makes the result depend on what ran before.
		/// </summary>
		public virtual bool ClearGeneratedIniFiles { get; set; } = true;

		/// <summary>
		/// True when LocResChunker does not split the localization into chunks. The localization files then ship unsplit,
		/// where the assigner puts them. LocResChunker needs each file that it writes in the chunk assignment. Thus only an
		/// assigner that also puts these chunk files into the assignment sets this to false. -SkipLocalization sets it to true
		/// for one run.
		/// </summary>
		public virtual bool SkipLocalization { get; set; } = true;

		/// <summary>
		/// Directory chunk_assignments.json is written to (the platform's Metadata/ChunkManifest dir when run from
		/// staging). Set before <see cref="AssignChunks"/> so an assigner can place its own report artifacts next
		/// to it; null when the caller supplies none.
		/// </summary>
		public string? MetadataOutputDir { get; set; }

		/// <summary>
		/// The staging context the assigner runs for. Set from staging after <see cref="Configure"/> and before
		/// <see cref="AssignChunks"/>; null otherwise.
		/// </summary>
		public DeploymentContext? StagingContext { get; set; }

		/// <summary>
		/// Assigns packages in the graph to chunks and returns the structured
		/// <see cref="ChunkAssignments"/> result. OplogEntries can be transformed into a package
		/// graph via <see cref="PackageGraphBuilder.Build"/>. All package metadata is accessible
		/// via <see cref="PackageGraph.GetMetadata"/> and <see cref="PackageGraph.QueryNodes"/>.
		/// </summary>
		/// <param name="OplogEntries">The oplog entries read from the Zen cook store.</param>
		/// <param name="TargetPlatform">The target platform being staged.</param>
		/// <param name="Receipt">The build receipt for the staged target.</param>
		/// <returns>
		/// A <see cref="ChunkAssignments"/> with one <see cref="ContainerChunk"/> per pakchunk,
		/// each carrying its <see cref="ContainerChunkFile"/> list. Files identified by
		/// <see cref="ContainerChunkFile.ChunkId"/> alone may leave PackageName/FilePath unset;
		/// loose files (no IoChunkId) or files whose staged path diverges from the canonical
		/// cooked path must carry PackageName/FilePath explicitly.
		/// </returns>
		public abstract ChunkAssignments AssignChunks(IReadOnlyList<OplogEntry> OplogEntries, UnrealTargetPlatform TargetPlatform, TargetReceipt? Receipt);


		/// <summary>
		/// Returns the plugin → <see cref="PluginPackaging"/> map (chunk id + pakchunk name + install-bundle
		/// name) this assigner would use for the given build. It is the single source of truth for
		/// plugin→chunk/pakchunk resolution: <see cref="AssignChunks"/> consumes the same map internally, so
		/// the in-cook and standalone invocation paths cannot diverge.
		/// <para>
		/// Precondition: <see cref="Configure"/> was already called (supplies the project file + engine/game
		/// ini). The mapping must be computable purely from the <paramref name="receipt"/> (BuildPlugins),
		/// the plugin hierarchy (<c>.uplugin</c>), and engine/game/install-bundle ini — it must NOT read the
		/// <c>OplogEntries</c>, a <c>PackageGraph</c>, the cooked Asset Registry, or live GFP/UObject state.
		/// </para>
		/// <para>
		/// The base implementation throws <see cref="NotSupportedException"/>; assigners that support a
		/// standalone packaging map (Fort/EVO) override it.
		/// </para>
		/// </summary>
		public virtual IReadOnlyDictionary<string, PluginPackaging> GetPluginPackagingMap(TargetReceipt receipt, UnrealTargetPlatform targetPlatform)
		{
			throw new NotSupportedException($"{GetType().Name} does not support standalone plugin packaging map");
		}

		/// <summary>
		/// Optionally writes the GameFeature verse-path lookup (the <c>GameFeatureVersePaths</c> .json and/or .bin)
		/// for the given build.
		/// <para>
		/// A null <paramref name="jsonPath"/> or <paramref name="binPath"/> suppresses writing that artifact
		/// (e.g. during pak only the .bin is requested).
		/// </para>
		/// </summary>
		public virtual void WriteGameFeatureVersePaths(TargetReceipt receipt, UnrealTargetPlatform targetPlatform, FileReference? jsonPath, FileReference? binPath) { }

		/// <summary>
		/// The config files this assigner writes for the given build (e.g. a Generated&lt;Platform&gt;Engine.ini layer) and so
		/// owns. When <see cref="ClearGeneratedIniFiles"/> is set, <see cref="OplogChunkAssigner"/> deletes them
		/// (<see cref="DeleteGeneratedIniFiles"/>) before it reads the config for <see cref="Configure"/>. Called before
		/// <see cref="Configure"/>, so an override may only use its arguments. The default is none.
		/// </summary>
		public virtual IReadOnlyList<FileReference> GetGeneratedIniFiles(FileReference projectFile, UnrealTargetPlatform targetPlatform, TargetReceipt? receipt)
		{
			return [];
		}

		/// <summary>
		/// Deletes the files of <see cref="GetGeneratedIniFiles"/> that exist, read-only ones included, and returns them.
		/// The caller invalidates <see cref="ConfigCache"/> before it reads the config again.
		/// </summary>
		public IReadOnlyList<FileReference> DeleteGeneratedIniFiles(FileReference projectFile, UnrealTargetPlatform targetPlatform, TargetReceipt? receipt)
		{
			List<FileReference> deleted = [];
			foreach (FileReference file in GetGeneratedIniFiles(projectFile, targetPlatform, receipt))
			{
				if (FileReference.Exists(file))
				{
					FileUtils.ForceDeleteFile(file);
					deleted.Add(file);
				}
			}
			return deleted;
		}

		/// <summary>
		/// Called after instantiation (see <see cref="CreateFromConfig(FileReference, ConfigHierarchy, ConfigHierarchy)"/>)
		/// to supply the project file and game config. Override to receive either or both
		/// (e.g. <see cref="PrimaryAssetChunkAssigner"/> needs <paramref name="gameIni"/>;
		/// a custom game-side assigner may need both). <see cref="OplogChunkAssigner"/> reads that config after
		/// deleting the files of <see cref="GetGeneratedIniFiles"/> when <see cref="ClearGeneratedIniFiles"/> is set.
		/// The default implementation is a no-op.
		/// </summary>
		public virtual void Configure(FileReference projectFile, ConfigHierarchy engineIni, ConfigHierarchy gameIni) { }

		/// <summary>
		/// Creates a <see cref="ChunkAssigner"/> by name, scanning all loaded script assemblies
		/// for a class tagged with <c>[ChunkAssignerAttribute("name")]</c>.
		/// </summary>
		/// <exception cref="BuildException">Thrown if the named assigner is not found or cannot be instantiated.</exception>
		public static ChunkAssigner Create(string name)
		{
			if (s_registry == null)
			{
				s_registry = BuildRegistry([typeof(ChunkAssigner)]);
			}

			if (!s_registry!.TryGetValue(name, out Type? type) || type == null)
			{
				throw new BuildException($"Unknown custom chunk assigner '{name}'. " +
					"Ensure the class is tagged with [ChunkAssigner(\"{name}\")] " +
					"and is in a loaded script assembly.");
			}

			ChunkAssigner? instance = (ChunkAssigner?)Activator.CreateInstance(type);
			if (instance == null)
			{
				throw new BuildException($"Could not instantiate custom chunk assigner '{name}'.");
			}

			return instance;
		}

		/// <summary>
		/// Creates a <see cref="ChunkAssigner"/> by reading the ini key
		/// <c>[/Script/UnrealEd.ProjectPackagingSettings] ChunkAssigner</c>
		/// from the supplied game config. Falls back to <see cref="DefaultChunkAssigner"/>
		/// if the key is absent or the named type is not found.
		/// </summary>
		public static ChunkAssigner CreateFromConfig(FileReference projectFile, ConfigHierarchy engineIni, ConfigHierarchy gameIni)
		{
			return CreateFromConfig(projectFile, gameIni, _ => (engineIni, gameIni));
		}

		/// <summary>
		/// <see cref="CreateFromConfig(FileReference, ConfigHierarchy, ConfigHierarchy)"/>, configuring the named assigner with
		/// the config <paramref name="readConfig"/> returns for it rather than with config read before the assigner was
		/// known, so the caller can prepare that config for the assigner first (see <see cref="ClearGeneratedIniFiles"/>).
		/// An exception from <paramref name="readConfig"/> is not caught; when the named assigner cannot be created or
		/// configured, the result falls back to <see cref="DefaultChunkAssigner"/>.
		/// </summary>
		public static ChunkAssigner CreateFromConfig(FileReference projectFile, ConfigHierarchy gameIni, Func<ChunkAssigner, (ConfigHierarchy EngineIni, ConfigHierarchy GameIni)> readConfig)
		{
			gameIni.GetString("/Script/UnrealEd.ProjectPackagingSettings", "ChunkAssigner", out string? assignerName);
			if (!string.IsNullOrEmpty(assignerName))
			{
				Log.Logger.LogInformation("Using custom chunk assigner: {Name}", assignerName);
				ChunkAssigner? namedAssigner = null;
				try
				{
					namedAssigner = Create(assignerName!);
				}
				catch (Exception ex)
				{
					LogCreateFailure(assignerName!, ex);
				}

				if (namedAssigner != null)
				{
					(ConfigHierarchy assignerEngineIni, ConfigHierarchy assignerGameIni) = readConfig(namedAssigner);
					try
					{
						namedAssigner.Configure(projectFile, assignerEngineIni, assignerGameIni);
						return namedAssigner;
					}
					catch (Exception ex)
					{
						LogCreateFailure(assignerName!, ex);
					}
				}
			}

			Log.Logger.LogInformation("Using default chunk assigner");
			return new DefaultChunkAssigner();
		}

		private static void LogCreateFailure(string assignerName, Exception ex)
		{
			Log.Logger.LogWarning(
				"Failed to create custom chunk assigner '{Name}': {Message}. " +
				"Falling back to DefaultChunkAssigner.",
				assignerName, ex.Message);
		}

		// ---- Registry (built once, lazily) ----
		internal static Dictionary<string, Type>? s_registry;
	}

	/// <summary>
	/// Packaging destination for a single plugin, produced by <see cref="ChunkAssigner.GetPluginPackagingMap"/>:
	/// the chunk id it resolves to, the pakchunk container name (<c>pakchunk&lt;token&gt;</c>), and the
	/// InstallBundle it lands in. An empty <see cref="InstallBundleName"/> means the plugin ships via the
	/// file protocol (no bundle).
	/// </summary>
	public sealed record PluginPackaging(int ChunkId, string PakChunkName, string InstallBundleName);

	/// <summary>
	/// Attribute used to register a <see cref="ChunkAssigner"/> subclass by name.
	/// </summary>
	[AttributeUsage(AttributeTargets.Class)]
	public sealed class ChunkAssignerAttribute : OplogAttribute
	{
		public ChunkAssignerAttribute(string name) : base(name)
		{
		}
	}
#nullable disable
}

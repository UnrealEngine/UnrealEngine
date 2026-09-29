// Copyright Epic Games, Inc. All Rights Reserved.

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
		/// Directory chunk_assignments.json is written to (the platform's Metadata/ChunkManifest dir when run from
		/// staging). Set before <see cref="AssignChunks"/> so an assigner can place its own report artifacts next
		/// to it; null when the caller supplies none.
		/// </summary>
		public string? MetadataOutputDir { get; set; }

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
		/// Called by <see cref="CreateFromConfig"/> after instantiation to supply the project file and
		/// game config. Override to receive either or both
		/// (e.g. <see cref="PrimaryAssetChunkAssigner"/> needs <paramref name="gameIni"/>;
		/// a custom game-side assigner may need both).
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
			gameIni.GetString("/Script/UnrealEd.ProjectPackagingSettings", "ChunkAssigner", out string? assignerName);
			if (!string.IsNullOrEmpty(assignerName))
			{
				Log.Logger.LogInformation("Using custom chunk assigner: {Name}", assignerName);
				try
				{
					ChunkAssigner namedAssigner = Create(assignerName!);
					namedAssigner.Configure(projectFile, engineIni, gameIni);
					return namedAssigner;
				}
				catch (Exception ex)
				{
					Log.Logger.LogWarning(
						"Failed to create custom chunk assigner '{Name}': {Message}. " +
						"Falling back to DefaultChunkAssigner.",
						assignerName, ex.Message);
				}
			}

			Log.Logger.LogInformation("Using default chunk assigner");
			return new DefaultChunkAssigner();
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

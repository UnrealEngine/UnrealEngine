// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Linq;
using AutomationScripts;
using EpicGames.Core;
using EpicGames.IoStore;
using Microsoft.Extensions.Logging;
using UnrealBuildTool;

namespace AutomationScripts.Oplog
{
#nullable enable
	/// <summary>
	/// Pass-through chunk assigner for ContentWorker (UEFN module) cooks.
	///
	/// Export data always lands in a single container named 'plugin'. Bulk data (.ubulk/.uptnl) is routed to an
	/// on-demand container 'pluginondemand' based on the following precedence:
	///   1. Selector: if one or more SelectorFile GFP ops own at least one package in this cook (each GFP is masked
	///      to its own plugin's packages), the selector policies decide
	///      - per package - whether that package's bulk streams on-demand. This ALWAYS wins over the global
	///      switch, even when the global switch is on.
	///   2. Global IAS: otherwise, if the [ValkyrieContentWorker] EnableIAS config switch is set, ALL bulk data
	///      streams on-demand. TriggerCookPlugin computes this switch (from the plugin's CookBehavior.EnableIAS
	///      or the config) and forwards it as a config override, so it is read here purely via config.
	///   3. Otherwise all data (bulk included) stays in 'plugin'.
	///
	/// Container names are fixed so the ContentWorker deploy step's output layout is preserved.
	/// </summary>
	[ChunkAssigner("ContentWorkerChunkAssigner")]
	public sealed class ContentWorkerChunkAssigner : ChunkAssigner
	{
		public override bool SkipChunkAssignerCommandlet { get => true; set => base.SkipChunkAssignerCommandlet = value; }

		private const string PluginContainerName = "plugin";
		private const string OnDemandContainerName = "pluginondemand";

		// The containers are not pak chunks: their names don't resolve to a chunk index at runtime, so they must not
		// claim one (a claimed id would be written into the pak trailer and make the pak count as part of that chunk).
		// -1 is INDEX_NONE; the pak trailer and IoStore both treat it as "no chunk".
		private const int NoChunkId = -1;

		// One global IAS source: the [ValkyrieContentWorker] EnableIAS config switch, read in Configure().
		private bool _configIASEnabled = false;

		public override void Configure(FileReference projectFile, ConfigHierarchy engineIni, ConfigHierarchy gameIni)
		{
			_configIASEnabled = gameIni != null
				&& gameIni.GetBool("ValkyrieContentWorker", "EnableIAS", out bool enableIAS)
				&& enableIAS;
		}

		public override ChunkAssignments AssignChunks(IReadOnlyList<OplogEntry> OplogEntries, UnrealTargetPlatform TargetPlatform, TargetReceipt? Receipt)
		{
			// Only 'plugin' and 'pluginondemand' may be produced, so PakFileRules must not add or redirect to
			// containers (e.g. a platform rule that creates pakchunk<N> for the base game).
			if (StagingContext != null)
			{
				StagingContext.SkipPakFileRuleChunkOverrides = true;
			}

			PackageGraph graph = PackageGraphBuilder.Build(OplogEntries);

			// a selector op, when present, always decides on-demand placement (per package).
			SelectorResolution? resolution = TryResolveSelectors(OplogEntries, graph, TargetPlatform);

			// otherwise the global IAS switch ([ValkyrieContentWorker] EnableIAS config, forwarded by
			// TriggerCookPlugin from the plugin's CookBehavior.EnableIAS / config) routes ALL bulk on-demand.
			bool bGlobalIASEnabled = (resolution == null) && _configIASEnabled;

			Log.Logger.LogInformation(
				"ContentWorkerChunkAssigner: assigning chunks for {Count} packages (mode = {Mode}).",
				graph.NodeCount,
				resolution != null ? "selector" : (bGlobalIASEnabled ? "global-all-bulk" : "none"));

			var pluginContainer = new ContainerChunk
			{
				ContainerChunkId = NoChunkId,
				Name             = PluginContainerName,
			};

			var onDemandContainer = new ContainerChunk
			{
				ContainerChunkId = NoChunkId,
				Name             = OnDemandContainerName,
				IsOnDemand       = true,
				Compress         = true,
			};

			int onDemandPayloads = 0;

			foreach (PackageNode node in graph.AllNodes)
			{
				PackageMetadata meta = graph.GetMetadata(node);

				PackageSelection? selection = null;
				if (resolution != null && resolution.TryGetSelection(meta.PackageName, out PackageSelection found))
				{
					selection = found;
				}

				// Route each bulkdata payload individually so a selector file can move only the payloads it
				// selects (e.g. specific texture mips / optional data) on-demand. IoChunkAssigner rebuilds the
				// package's bulk IoChunks when its payloads disagree on a container, and places the export data
				// in 'plugin'.
				IoChunkAssigner ioChunkAssigner = new IoChunkAssigner(meta.PackageFiles);

				for (int i = 0; i < meta.BulkDataPayloadMetaData.Count; i++)
				{
					BulkDataPayloadMetaData payload = meta.BulkDataPayloadMetaData[i];

					bool bOnDemand;
					if (resolution != null)
					{
						// Selector decides per payload; only a MoveToOnDemand (or an on-demand MoveToPak) streams.
						BulkPayloadAssignment assignment = selection?.ResolveBulkPayloadAssignment(i, payload) ?? BulkPayloadAssignment.None;
						bOnDemand = assignment.Action == EBulkPayloadAction.MoveToOnDemand
							|| (assignment.Action == EBulkPayloadAction.MoveToPak && assignment.PakOnDemand);
					}
					else
					{
						// Global IAS: every payload streams on-demand.
						bOnDemand = bGlobalIASEnabled;
					}

					// Memory-mapped payloads cannot live in an on-demand container; keep them installed.
					ContainerChunk target = (bOnDemand && !payload.IsMemoryMapped) ? onDemandContainer : pluginContainer;
					if (target == onDemandContainer)
					{
						onDemandPayloads++;
					}
					ioChunkAssigner.AssignPayload(payload, target);
				}

				ioChunkAssigner.BuildIoChunks(pluginContainer, meta.PackageName);
			}

			Log.Logger.LogInformation("ContentWorkerChunkAssigner: '{Plugin}' has {PackageFiles} file(s); '{OnDemand}' has {OnDemandFiles} file(s) ({Payloads} payload(s) routed on-demand).",
				PluginContainerName, pluginContainer.Files.Count, OnDemandContainerName, onDemandContainer.Files.Count, onDemandPayloads);

			var result = new ChunkAssignments();
			result.ContainerChunks.Add(pluginContainer);
			if (onDemandContainer.Files.Count > 0)
			{
				result.ContainerChunks.Add(onDemandContainer);
			}
			return result;
		}

		/// <summary>
		/// Resolves the oplog's GFP selector ops, each masked to its own plugin's packages. Returns null when no GFP
		/// owns a package in this cook, so the caller falls back to the global IAS switch. An op whose selector
		/// failed to parse is skipped with a warning, so a base-game GFP's mistake can't fail a creator cook.
		/// </summary>
		internal static SelectorResolution? TryResolveSelectors(IReadOnlyList<OplogEntry> oplogEntries, PackageGraph graph, UnrealTargetPlatform platform, ILogger? logger = null)
		{
			logger ??= Log.Logger;
			var gfpOps = new List<SelectorFileGFPOp>();
			foreach (SelectorFileGFPOp op in oplogEntries.OfType<SelectorFileGFPOp>())
			{
				if (op.ParseError != null)
				{
					logger.LogWarning("ContentWorkerChunkAssigner: GFP selector file for plugin '{Plugin}' is invalid and is ignored: {Error}", op.PluginName, op.ParseError);
					continue;
				}
				gfpOps.Add(op);
			}
			List<ResolveScope> gfpScopes = SelectorFileUtils.BuildGfpSelectorScopes(graph, gfpOps, "ContentWorkerChunkAssigner");
			if (gfpScopes.Count == 0)
			{
				return null;
			}

			// An empty mask (e.g. a base-game GFP op in a creator oplog) selects nothing; drop it so it can't
			// switch off the global IAS fallback.
			List<ResolveScope> scopes = gfpScopes
				.Where(scope => scope.AllowedNodes is { Count: > 0 })
				.ToList();

			if (scopes.Count == 0)
			{
				logger.LogInformation("ContentWorkerChunkAssigner: {Count} GFP selector-file op(s) present but none owns a package in this cook; falling back to the global IAS switch.", gfpScopes.Count);
				return null;
			}

			logger.LogInformation("ContentWorkerChunkAssigner: {Count} of {Total} GFP selector-file op(s) own packages in this cook; selector policies decide on-demand (overrides the global IAS switch).", scopes.Count, gfpScopes.Count);

			SelectorClassHierarchyOp? classOp = oplogEntries.OfType<SelectorClassHierarchyOp>().FirstOrDefault();
			SelectorClassHierarchy classes = SelectorClassHierarchy.FromOp(classOp);
			return SelectorFileUtils.Resolve(graph, scopes, platform, classes, logger);
		}

	}
}

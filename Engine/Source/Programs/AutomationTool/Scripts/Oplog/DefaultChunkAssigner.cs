// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System.Collections.Generic;
using UnrealBuildTool;

namespace AutomationScripts.Oplog
{
#nullable enable
	/// <summary>
	/// Engine-default chunk assignment implementation.
	/// Gives a quick way users can write their own method for chunk assignment.
	/// This implementation assigns all packages to chunk 0 or 10
	/// </summary>
	[ChunkAssigner("DefaultChunkAssigner")]
	public sealed class DefaultChunkAssigner : ChunkAssigner
	{
		public override IReadOnlyList<ChunkAssignmentEntry> AssignChunks(IReadOnlyList<OplogEntry> OplogEntries, UnrealTargetPlatform TargetPlatform, TargetReceipt Receipt)
		{
			PackageGraph graph = PackageGraphBuilder.Build(OplogEntries);
			Log.Logger.LogInformation("DefaultChunkAssigner: assigning chunks for {Count} packages.", graph.NodeCount);

			// mutable per-node chunk assignment (index → chunkId)
			int[] assignedChunk = new int[graph.NodeCount];
			for (int i = 0; i < graph.NodeCount; i++)
			{
				assignedChunk[i] = -1; // unset
			}

			// --- Override startup packages → chunk 0 ---
			foreach (PackageNode node in graph.GetStartupPackages())
			{
				assignedChunk[node.Index] = 0;
			}

			// --- Build the result dictionary ---
			var result = new Dictionary<int, HashSet<string>>();
			foreach (PackageNode node in graph.AllNodes)
			{
				int chunk = assignedChunk[node.Index];
				if (chunk < 0)
				{
					chunk = 10; // safety: unresolved nodes go to chunk 10
				}

				if (!result.TryGetValue(chunk, out HashSet<string>? packages))
				{
					packages = new HashSet<string>();
					result[chunk] = packages;
				}
				PackageMetadata meta = graph.GetMetadata(node);
				foreach (PackageFileInfo file in meta.PackageFiles)
				{
					packages.Add(file.Filename);
				}
				foreach (PackageFileInfo file in meta.BulkDataFiles)
				{
					packages.Add(file.Filename);
				}
			}

			int totalPackages = 0;
			foreach (var kv in result)
			{
				totalPackages += kv.Value.Count;
			}

			Log.Logger.LogInformation("DefaultChunkAssigner: assigned {Total} packages across {Chunks} chunks.",
				totalPackages, result.Count);

			var entries = new List<ChunkAssignmentEntry>(result.Count);
			foreach (var (chunkId, packages) in result)
			{
				entries.Add(new ChunkAssignmentEntry
				{
					ChunkId = chunkId.ToString(),
					CookedPackages = packages,
					Parameters = string.Empty
				});
			}
			return entries;
		}
	}
#nullable disable
}

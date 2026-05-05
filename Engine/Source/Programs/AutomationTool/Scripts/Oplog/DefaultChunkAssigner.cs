// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System.Collections.Generic;
using System.Data;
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
		public override DataTable AssignChunks(IReadOnlyList<OplogEntry> OplogEntries, UnrealTargetPlatform TargetPlatform, TargetReceipt Receipt)
		{
			PackageGraph graph = PackageGraphBuilder.Build(OplogEntries);
			Log.Logger.LogInformation("DefaultChunkAssigner: assigning chunks for {Count} packages.", graph.NodeCount);

			int[] assignedChunk = new int[graph.NodeCount];
			for (int i = 0; i < graph.NodeCount; i++)
			{
				assignedChunk[i] = -1;
			}

			// Startup packages → chunk 0
			foreach (PackageNode node in graph.GetStartupPackages())
			{
				assignedChunk[node.Index] = 0;
			}

			// Build the DataTable — unresolved nodes fall back to chunk 10
			DataTable table = ChunkAssignmentTable.CreateEmpty();
			int totalFiles = 0;

			foreach (PackageNode node in graph.AllNodes)
			{
				int chunk = assignedChunk[node.Index];
				if (chunk < 0)
				{
					chunk = 10;
				}

				PackageMetadata meta = graph.GetMetadata(node);
				foreach (PackageFileInfo file in meta.PackageFiles)
				{
					ChunkAssignmentTable.AddRow(table, meta.PackageName, meta.Class, chunk, "Required", file.Filename, file.Size);
					totalFiles++;
				}
				foreach (PackageFileInfo file in meta.BulkDataFiles)
				{
					string deliveryType = file.FileType == EPackageFileType.BulkOptional ? "Optional" : "Required";
					ChunkAssignmentTable.AddRow(table, meta.PackageName, meta.Class, chunk, deliveryType, file.Filename, file.Size);
					totalFiles++;
				}
			}

			Log.Logger.LogInformation("DefaultChunkAssigner: built table with {Files} file rows across {Nodes} packages.",
				totalFiles, graph.NodeCount);

			return table;
		}
	}
#nullable disable
}

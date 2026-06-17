// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using EpicGames.IoStore;
using Microsoft.Extensions.Logging;
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using UnrealBuildTool;

namespace AutomationScripts.Oplog
{
#nullable enable
	/// <summary>
	/// A custom chunk assigner that assigns bulk data into mid/high resolution container file(s).
	/// </summary>
	[ChunkAssigner("BulkDataChunkAssigner")]
	public sealed class BulkDataChunkAssigner : ChunkAssigner
	{
		public override ChunkAssignments AssignChunks(IReadOnlyList<OplogEntry> OplogEntries, UnrealTargetPlatform TargetPlatform, TargetReceipt Receipt)
		{
			string[] args = Environment.GetCommandLineArgs();

			if (args.Contains("-AssignOptional"))
			{
				return AssignAsOptional(OplogEntries, TargetPlatform, Receipt);
			}
			else
			{
				// The default behavior
				return AssignBySize(OplogEntries, TargetPlatform, Receipt);
			}
		}

		private ChunkAssignments AssignBySize(IReadOnlyList<OplogEntry> OplogEntries, UnrealTargetPlatform TargetPlatform, TargetReceipt Receipt)
		{
			PackageGraph graph = PackageGraphBuilder.Build(OplogEntries);
			Log.Logger.LogInformation("BulkDataChunkAssigner (AssignBySize): assigning chunks for {Count} packages.", graph.NodeCount);

			Int64 maxMidResSize = 1024 * 1024;
			var baseContainer = new ContainerChunk
			{
				ContainerChunkId = 0,
				Name = "pakchunk0"
			};

			var midResContainer = new ContainerChunk
			{
				ContainerChunkId = 1,
				Name = "pakchunk1"
			};

			var highResContainer = new ContainerChunk
			{
				ContainerChunkId = 2,
				Name = "pakchunk2"
			};

			var UfsPrefix = "../../../";
			foreach (PackageNode node in graph.AllNodes)
			{
				PackageMetadata meta = graph.GetMetadata(node);
				var packageFileInfo = meta.PackageFiles[0];
				var packageId = new IoChunkId(packageFileInfo.ChunkId).AsPackage.PackageId;
				var bulkMetas = meta.BulkDataPayloadMetaData.Where(bd => bd.ChunkId.AsPackage.PackageId == packageId).ToList();

				var packageFile = new ContainerChunkFile
				{
					ChunkId = packageFileInfo.ChunkId,
					PackageName = meta.PackageName,
					UfsPath = UfsPrefix + packageFileInfo.Filename,
					Size = packageFileInfo.Size
				};

				var midResFile = new ContainerChunkFile
				{
					ChunkId = IoChunkId.CreateBulkDataIoChunkId(packageId.Value, false, 1, IoChunkType.BulkData).AsObjectId,
					PackageName = meta.PackageName,
					UfsPath = UfsPrefix + Path.ChangeExtension(packageFileInfo.Filename, ".001.ubulk")
				};

				var highResFile = new ContainerChunkFile
				{
					ChunkId = IoChunkId.CreateBulkDataIoChunkId(packageId.Value, false, 2, IoChunkType.BulkData).AsObjectId,
					PackageName = meta.PackageName,
					UfsPath = UfsPrefix + Path.ChangeExtension(packageFileInfo.Filename, ".002.ubulk")
				};

				foreach (var bulkMetaData in bulkMetas)
				{
					if (bulkMetaData.Size >= maxMidResSize)
					{
						packageFile.BulkDataMap.Add(new BulkDataMapEntry(
							highResFile.Size,
							-1,
							bulkMetaData.Size,
							BulkDataFlags.PayloadInSeparateFile | BulkDataFlags.PayloadAtEndOfFile,
							2));

						highResFile.BulkDataSegments.Add(new BulkDataSegments(
							bulkMetaData.ChunkId.AsObjectId,
							bulkMetaData.Offset,
							bulkMetaData.Size,
							null));

						highResFile.Size += bulkMetaData.Size;
					}
					else
					{
						packageFile.BulkDataMap.Add(new BulkDataMapEntry(
							midResFile.Size,
							-1,
							bulkMetaData.Size,
							BulkDataFlags.PayloadInSeparateFile | BulkDataFlags.PayloadAtEndOfFile,
							1));

						midResFile.BulkDataSegments.Add(new BulkDataSegments(
							bulkMetaData.ChunkId.AsObjectId,
							bulkMetaData.Offset,
							bulkMetaData.Size,
							null));

						midResFile.Size += bulkMetaData.Size;
					}
				}

				baseContainer.Files.Add(packageFile);

				if (midResFile.BulkDataSegments.Count > 0)
				{
					midResContainer.Files.Add(midResFile);
				}

				if (highResFile.BulkDataSegments.Count > 0)
				{
					highResContainer.Files.Add(highResFile);
				}
			}

			var assignments = new ChunkAssignments();
			assignments.ContainerChunks.Add(baseContainer);
			assignments.ContainerChunks.Add(midResContainer);
			assignments.ContainerChunks.Add(highResContainer);

			return assignments;
		}

		private ChunkAssignments AssignAsOptional(IReadOnlyList<OplogEntry> OplogEntries, UnrealTargetPlatform TargetPlatform, TargetReceipt Receipt)
		{
			PackageGraph graph = PackageGraphBuilder.Build(OplogEntries);
			Log.Logger.LogInformation("BulkDataChunkAssigner (AssignAsOptional): assigning chunks for {Count} packages.", graph.NodeCount);

			// Note that we are sending all bulkdata to pakBulkData as .ubulk OR pakBulkDataOptional as .uptnl so we generate unique FIoChunkId
			// via IoChunkType and don't need to worry about using the CookedIndex to tell them apart.

			var baseContainer = new ContainerChunk
			{
				ContainerChunkId = 0,
				Name = "pakBase"
			};

			var bulkdataContainer = new ContainerChunk
			{
				ContainerChunkId = 1,
				Name = "pakBulkData"
			};

			var optionalBulkDataContainer = new ContainerChunk
			{
				ContainerChunkId = 2,
				Name = "pakBulkDataOptional"
			};

			var assignments = new ChunkAssignments();

			var UfsPrefix = "../../../";
			foreach (PackageNode node in graph.AllNodes)
			{
				PackageMetadata meta = graph.GetMetadata(node);
				PackageFileInfo packageFileInfo = meta.PackageFiles[0];
				PackageId packageId = new IoChunkId(packageFileInfo.ChunkId).AsPackage.PackageId;
				List<BulkDataPayloadMetaData> bulkMetas = meta.BulkDataPayloadMetaData.Where(bd => bd.ChunkId.AsPackage.PackageId == packageId).ToList();

				var packageFile = new ContainerChunkFile
				{
					ChunkId = packageFileInfo.ChunkId,
					PackageName = meta.PackageName,
					UfsPath = UfsPrefix + packageFileInfo.Filename,
					Size = packageFileInfo.Size
				};

				var bulkdataIoChunk = new ContainerChunkFile
				{
					ChunkId = IoChunkId.CreateBulkDataIoChunkId(packageId.Value, false, 0, IoChunkType.BulkData).AsObjectId,
					PackageName = meta.PackageName,
					UfsPath = UfsPrefix + Path.ChangeExtension(packageFileInfo.Filename, ".ubulk")
				};

				var optionalBulkdataIoChunk = new ContainerChunkFile
				{
					ChunkId = IoChunkId.CreateBulkDataIoChunkId(packageId.Value, false, 0, IoChunkType.OptionalBulkData).AsObjectId,
					PackageName = meta.PackageName,
					UfsPath = UfsPrefix + Path.ChangeExtension(packageFileInfo.Filename, ".uptnl")
				};

				foreach (BulkDataPayloadMetaData bulkMetaData in bulkMetas)
				{
					if (IsTexture(bulkMetaData) && IsVirtualTexture(bulkMetaData) == false && ShouldMipBeOptional(bulkMetaData))
					{
						packageFile.BulkDataMap.Add(new BulkDataMapEntry(
							optionalBulkdataIoChunk.Size,
							-1,
							bulkMetaData.Size,
							BulkDataFlags.PayloadInSeparateFile | BulkDataFlags.PayloadAtEndOfFile | BulkDataFlags.OptionalPayload,
							0));

						optionalBulkdataIoChunk.BulkDataSegments.Add(new BulkDataSegments(
							bulkMetaData.ChunkId.AsObjectId,
							bulkMetaData.Offset,
							bulkMetaData.Size,
							null));

						optionalBulkdataIoChunk.Size += bulkMetaData.Size;
					}
					else
					{
						packageFile.BulkDataMap.Add(new BulkDataMapEntry(
							bulkdataIoChunk.Size,
							-1,
							bulkMetaData.Size,
							BulkDataFlags.PayloadInSeparateFile | BulkDataFlags.PayloadAtEndOfFile,
							0));

						bulkdataIoChunk.BulkDataSegments.Add(new BulkDataSegments(
							bulkMetaData.ChunkId.AsObjectId,
							bulkMetaData.Offset,
							bulkMetaData.Size,
							null));

						bulkdataIoChunk.Size += bulkMetaData.Size;
					}
				}

				baseContainer.Files.Add(packageFile);

				if (bulkdataIoChunk.BulkDataSegments.Count > 0)
				{
					bulkdataContainer.Files.Add(bulkdataIoChunk);
				}

				if (optionalBulkdataIoChunk.BulkDataSegments.Count > 0)
				{
					optionalBulkDataContainer.Files.Add(optionalBulkdataIoChunk);
				}
			}

			assignments.ContainerChunks.Add(baseContainer);
			assignments.ContainerChunks.Add(bulkdataContainer);
			assignments.ContainerChunks.Add(optionalBulkDataContainer);

			return assignments;
		}

		private bool IsTexture(BulkDataPayloadMetaData bulkMetaData)
		{
			return bulkMetaData.OwningClass == "/Script/Engine.Texture2D";
		}

		private bool IsVirtualTexture(BulkDataPayloadMetaData bulkMetaData)
		{
			if (bulkMetaData.Tags.TryGetValue("VirtualTexture", out var tagValue) && tagValue == "true")
			{
				return true;
			}

			return false;
		}

		private bool ShouldMipBeOptional(BulkDataPayloadMetaData bulkMetaData)
		{
			if (bulkMetaData.Tags.TryGetValue("Width", out var tagValue))
			{
				if (uint.TryParse(tagValue, out uint MipWidth) && MipWidth >= 256)
				{
					return true;
				}
			}
			
			return false;
		}
	}
#nullable disable
}

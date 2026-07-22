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
using static System.Runtime.InteropServices.JavaScript.JSType;

namespace AutomationScripts.Oplog
{
#nullable enable
	/// <summary>
	/// A custom chunk assigner that show cases different ways that ChunkAssigner can be used.
	/// By default it will attempt to assign via bulkdata size.
	/// If '-AssignOptional' is used then it will try to assign certain texture mips as optional.
	/// If '-AssignOnDemand' is used then it will try to assign certain texture mips as ondemand.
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
			else if (args.Contains("-AssignOnDemand"))
			{
				return AssignAsOnDemand(OplogEntries, TargetPlatform, Receipt);
			}
			else
			{
				// The default behavior
				return AssignBySize(OplogEntries, TargetPlatform, Receipt);
			}
		}

		// -----------------------------------------------------------------------------
		// Assigners
		// -----------------------------------------------------------------------------

		/// <summary>
		/// Assigns export data to container 'pakchunk0' and bulkdata to either 'pakchunk1' or 'pakchunk2' depending on the bulkdata size
		/// </summary>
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

		/// <summary>
		/// Assigned export data to container 'pakBase' and bulkdata to either 'pakBulkData' or if it is optional to 'pakBulkDataOptional'.
		/// This assigner ignores any optional flags that were designated at cook time and instead only marks certain mips of textures as
		/// optional depending on the logic of ::ShouldMipBeOptional.
		/// 
		/// Note that this assigner uses IoChunk splitting to assign bulkdata payloads to different containers, ignoring the IoChunk
		/// assignments created during cooking!.
		/// </summary>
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

		/// <summary>
		/// Assigned export data to container 'pakStartup' and bulkdata to either 'pakData' or if it is onDemand to 'pakOnDemand'.
		/// The function ::HasOnDemandBulkData is used to determin if a bulkdata payload should be on demand or not.
		/// 
		/// Note that this assigner uses IoChunk splitting to assign bulkdata payloads to different containers, ignoring the IoChunk
		/// assignments created during cooking!
		/// </summary>
		/// <returns></returns>
		private ChunkAssignments AssignAsOnDemand(IReadOnlyList<OplogEntry> OplogEntries, UnrealTargetPlatform TargetPlatform, TargetReceipt Receipt)
		{
			PackageGraph graph = PackageGraphBuilder.Build(OplogEntries);
			Log.Logger.LogInformation("BulkDataChunkAssigner (AssignAsOnDemand): assigning chunks for {Count} packages.", graph.NodeCount);

			ContainerChunk startupContainer = new ContainerChunk
			{
				ContainerChunkId = 0,
				Name = "pakStartup"
			};

			ContainerChunk dataContainer = new ContainerChunk
			{
				ContainerChunkId = 1,
				Name = "pakData"
			};

			ContainerChunk onDemandContainer = new ContainerChunk
			{
				ContainerChunkId = 2,
				Name = "pakOnDemand",
				IsOnDemand = true
			};

			int NormalPackages = 0;
			int SplitPackage = 0;
			int PayloadsSplitToBase = 0;
			int PayloadsSplitToOnDemand = 0;

			foreach (PackageNode node in graph.AllNodes)
			{
				PackageMetadata meta = graph.GetMetadata(node);
				PackageFileInfo packageFileInfo = meta.PackageFiles[0];
				PackageId packageId = new IoChunkId(packageFileInfo.ChunkId).AsPackage.PackageId;

				bool isStartupPackage = meta.IsStartupPackage;

				ContainerChunk containerToUse = isStartupPackage ? startupContainer : dataContainer;

				List<BulkDataPayloadMetaData> bulkMetas = meta.BulkDataPayloadMetaData.Where(bd => bd.ChunkId.AsPackage.PackageId == packageId).ToList();

				if (!HasOnDemandBulkData(bulkMetas))
				{
					NormalPackages++;

					// No OnDemand data so we can just assign the entire thing
					AssignPackageToContainer(containerToUse, meta);
				}
				else
				{
					SplitPackage++;

					ContainerChunkFile packageFile = new ContainerChunkFile
					{
						ChunkId = packageFileInfo.ChunkId,
						PackageName = meta.PackageName,
						UfsPath = UfsPrefix + packageFileInfo.Filename,
						Size = packageFileInfo.Size
					};

					BulkDataCookedIndex normalCookedIndex = new BulkDataCookedIndex(0);
					ContainerChunkFile normalIoChunk = new ContainerChunkFile
					{
						ChunkId = IoChunkId.CreateBulkDataIoChunkId(packageId.Value, false, normalCookedIndex.Value, IoChunkType.BulkData).AsObjectId,
						PackageName = meta.PackageName,
						UfsPath = UfsPrefix + Path.ChangeExtension(packageFileInfo.Filename, normalCookedIndex.Extension + ".ubulk")
					};

					BulkDataCookedIndex onDemandCookedIndex = new BulkDataCookedIndex(1);
					ContainerChunkFile onDemandIoChunk = new ContainerChunkFile
					{
						ChunkId = IoChunkId.CreateBulkDataIoChunkId(packageId.Value, false, onDemandCookedIndex.Value, IoChunkType.BulkData).AsObjectId,
						PackageName = meta.PackageName,
						UfsPath = UfsPrefix + Path.ChangeExtension(packageFileInfo.Filename, onDemandCookedIndex.Extension + ".ubulk")
					};

					BulkDataFlags Flags = BulkDataFlags.PayloadInSeparateFile | BulkDataFlags.PayloadAtEndOfFile | BulkDataFlags.NoOffsetFixUp;
					foreach (BulkDataPayloadMetaData bulkMetaData in bulkMetas)
					{
						if (ShouldBeOnDemand(bulkMetaData))
						{
							AssignBulkDataToIoChunk(packageFile, onDemandIoChunk, bulkMetaData, Flags, onDemandCookedIndex.Value);
						}
						else
						{
							AssignBulkDataToIoChunk(packageFile, normalIoChunk, bulkMetaData, Flags, normalCookedIndex.Value);
						}
					}

					containerToUse.Files.Add(packageFile);

					if (normalIoChunk.BulkDataSegments.Count > 0)
					{
						PayloadsSplitToBase += normalIoChunk.BulkDataSegments.Count;
						containerToUse.Files.Add(normalIoChunk);
					}

					if (onDemandIoChunk.BulkDataSegments.Count > 0)
					{
						PayloadsSplitToOnDemand  += onDemandIoChunk.BulkDataSegments.Count;
						onDemandContainer.Files.Add(onDemandIoChunk);
					}
				}
			}

			var assignments = new ChunkAssignments();

			assignments.ContainerChunks.Add(startupContainer);
			assignments.ContainerChunks.Add(dataContainer);
			assignments.ContainerChunks.Add(onDemandContainer);

			Log.Logger.LogInformation("Packages assigned: {TotalCount}", NormalPackages + SplitPackage);
			Log.Logger.LogInformation("\tNormal: {Count}", NormalPackages);
			Log.Logger.LogInformation("\tSplit: {Count}", SplitPackage);

			Log.Logger.LogInformation("Payloads split: {TotalCount}", PayloadsSplitToBase + PayloadsSplitToOnDemand);
			Log.Logger.LogInformation("\tBase: {Count}", PayloadsSplitToBase);
			Log.Logger.LogInformation("\tOnDemand: {Count}", PayloadsSplitToOnDemand);

			return assignments;
		}

		// -----------------------------------------------------------------------------
		// Utility Methods
		// -----------------------------------------------------------------------------

		private const string UfsPrefix = "../../../";

		private static int AssignPackageToContainer(ContainerChunk container, PackageMetadata meta)
		{
			int totalFiles = 0;

			foreach (PackageFileInfo file in meta.PackageFiles)
			{
				container.Files.Add(new ContainerChunkFile
				{
					ChunkId = file.ChunkId,
					PackageName = meta.PackageName,
					UfsPath = UfsPrefix + file.Filename,
					Size = file.Size,
				});
				totalFiles++;
			}

			foreach (PackageFileInfo file in meta.BulkDataFiles)
			{
				container.Files.Add(new ContainerChunkFile
				{
					ChunkId = file.ChunkId,
					PackageName = meta.PackageName,
					UfsPath = UfsPrefix + file.Filename,
					Size = file.Size,
				});
				totalFiles++;
			}

			return totalFiles;
		}

		private static void AssignBulkDataToIoChunk(ContainerChunkFile packageIoChunk, ContainerChunkFile bulkdataIoChunk, BulkDataPayloadMetaData bulkMetaData, BulkDataFlags Flags, byte CookedIndex)
		{
			packageIoChunk.BulkDataMap.Add(new BulkDataMapEntry(
				bulkdataIoChunk.Size,
				-1,
				bulkMetaData.Size,
				Flags,
				CookedIndex));

			bulkdataIoChunk.BulkDataSegments.Add(new BulkDataSegments(
				bulkMetaData.ChunkId.AsObjectId,
				bulkMetaData.Offset,
				bulkMetaData.Size,
				null));

			bulkdataIoChunk.Size += bulkMetaData.Size;
		}

		private static bool IsTexture(BulkDataPayloadMetaData bulkMetaData)
		{
			return bulkMetaData.OwningClass == "/Script/Engine.Texture2D";
		}

		private static bool IsVirtualTexture(BulkDataPayloadMetaData bulkMetaData)
		{
			if (bulkMetaData.Tags.TryGetValue("VirtualTexture", out var tagValue) && tagValue == "true")
			{
				return true;
			}

			return false;
		}

		private static bool ShouldMipBeOptional(BulkDataPayloadMetaData bulkMetaData)
		{
			if (bulkMetaData.Tags.TryGetValue("Width", out var tagValue))
			{
				if (uint.TryParse(tagValue, out uint MipWidth) && MipWidth >= 128)
				{
					return true;
				}
			}

			return false;
		}

		private static bool IsEnvironmentTexture(BulkDataPayloadMetaData bulkMetaData)
		{
			if (!bulkMetaData.Tags.TryGetValue("LODGroup", out var lodGroup))
			{
				return false;
			}

			return lodGroup == "TEXTUREGROUP_World" || lodGroup == "TEXTUREGROUP_WorldNormalMap" || lodGroup == "TEXTUREGROUP_WorldSpecular";
		}

		private static bool ShouldMipBeOnDemand(BulkDataPayloadMetaData bulkMetaData)
		{
			// Only looking at environment textures
			if (!IsEnvironmentTexture(bulkMetaData))
			{
				return false;
			}

			if (bulkMetaData.Tags.TryGetValue("Width", out var tagValue))
			{
				if (uint.TryParse(tagValue, out uint MipWidth) && MipWidth >= 128)
				{
					return true;
				}
			}

			return false;
		}

		private static bool HasOnDemandBulkData(List<BulkDataPayloadMetaData> bulkMetas)
		{
			if (bulkMetas.Count == 0)
			{
				return false;
			}

			bool hasEligableOnDemandData = false;

			foreach (BulkDataPayloadMetaData bulkMetaData in bulkMetas)
			{
				if (DoesPreventIoChunkSplitting(bulkMetaData))
				{
					return false;
				}
				else if (ShouldBeOnDemand(bulkMetaData))
				{
					hasEligableOnDemandData = true;
				}
			}

			return hasEligableOnDemandData;
		}

		private static bool ShouldBeOnDemand(BulkDataPayloadMetaData bulkMetaData)
		{
			return IsTexture(bulkMetaData) && !IsVirtualTexture(bulkMetaData) && ShouldMipBeOnDemand(bulkMetaData);
		}

		/// <summary>
		/// Check to see if the BulkDataPayloadMetaData prevents IoChunk splitting or not.
		/// 
		/// In order to simplify things, we initially do not support splitting if the package
		/// contains any bulkdata payload that has a multi output index (editor optional) or
		/// is using a cooked index value.
		/// 
		/// These restrictions will be lifted in a future work item.
		/// </summary>
		/// <param name="bulkMetaData"></param>
		/// <returns></returns>
		private static bool DoesPreventIoChunkSplitting(BulkDataPayloadMetaData bulkMetaData)
		{
			BulkDataIoChunkId chunkId = bulkMetaData.ChunkId.AsBulkData;
			if (chunkId.MultiOutputIndexEnabled)
			{
				return true;
			}

			if (chunkId.BulkDataCookedIndex.IsSet)
			{
				return true;
			}

			return false;
		}
	}
#nullable disable
}

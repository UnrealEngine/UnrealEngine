// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.IoStore;
using Microsoft.Extensions.Logging;
using System;
using System.Collections.Generic;
using System.Linq;
using UnrealBuildTool;

namespace AutomationScripts.Oplog
{
#nullable enable
	/// <summary>
	/// A custom chunk assigner that show cases different ways that ChunkAssigner can be used. Every option
	/// routes its payloads through <see cref="IoChunkAssigner"/>, which hands a cooked IoChunk over untouched
	/// when all of its payloads agree on one container and only rebuilds the ones that actually have to move.
	/// <list type="bullet">
	///   <item>By default it will assign bulkdata by payload size.</item>
	///   <item>'-AssignOptional' assigns certain texture mips to an optional container.</item>
	///   <item>'-AssignByType' assigns each bulkdata type to a container of its own.</item>
	///   <item>'-AssignOnDemand' assigns certain texture mips to an on demand container.</item>
	/// </list>
	/// </summary>
	[ChunkAssigner("BulkDataChunkAssigner")]
	public sealed class BulkDataChunkAssigner : ChunkAssigner
	{
		public override ChunkAssignments AssignChunks(IReadOnlyList<OplogEntry> OplogEntries, UnrealTargetPlatform TargetPlatform, TargetReceipt? Receipt)
		{
			string[] args = Environment.GetCommandLineArgs();

			if (args.Contains("-AssignOptional"))
			{
				return AssignAsOptional(OplogEntries, TargetPlatform, Receipt);
			}
			else if (args.Contains("-AssignByType"))
			{
				return AssignByType(OplogEntries, TargetPlatform, Receipt);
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
		/// Assigns export data to container 'pakchunk0' and each bulkdata payload to either 'pakchunk1' or
		/// 'pakchunk2' depending on whether it is smaller or larger than <see cref="MaxMidResSize"/>.
		///
		/// Splitting is expected here. A package holding payloads either side of the size limit has its
		/// bulkdata rebuilt into one IoChunk per container, and the cooked index is what keeps the two
		/// FIoChunkIds apart.
		/// </summary>
		private ChunkAssignments AssignBySize(IReadOnlyList<OplogEntry> OplogEntries, UnrealTargetPlatform TargetPlatform, TargetReceipt? Receipt)
		{
			PackageGraph graph = PackageGraphBuilder.Build(OplogEntries);
			Log.Logger.LogInformation("BulkDataChunkAssigner (AssignBySize): assigning chunks for {Count} packages.", graph.NodeCount);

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

			IoChunkAssignerResult totals = new IoChunkAssignerResult();
			int splitPackages = 0;

			foreach (PackageNode node in graph.AllNodes)
			{
				PackageMetadata meta = graph.GetMetadata(node);

				IoChunkAssigner ioChunkAssigner = new IoChunkAssigner(meta.PackageFiles);

				foreach (BulkDataPayloadMetaData bulkMetaData in meta.BulkDataPayloadMetaData)
				{
					ioChunkAssigner.AssignPayload(bulkMetaData, bulkMetaData.Size >= MaxMidResSize ? highResContainer : midResContainer);
				}

				IoChunkAssignerResult result = ioChunkAssigner.BuildIoChunks(baseContainer, meta.PackageName);

				totals = totals.Combine(result);

				if (result.WasSplit)
				{
					splitPackages++;
				}
			}

			var assignments = new ChunkAssignments();

			AddContainer(assignments, baseContainer);
			AddContainer(assignments, midResContainer);
			AddContainer(assignments, highResContainer);

			LogAssignerResult(assignments, totals, splitPackages);

			return assignments;
		}

		/// <summary>
		/// Assigns export data to container 'pakBase' and each bulkdata payload to either 'pakBulkData' or, if
		/// ::ShouldMipBeOptional considers it optional, to 'pakBulkDataOptional'. This assigner ignores any
		/// optional flags that were designated at cook time and instead only picks out certain mips of textures.
		///
		/// Note that a payload moved to 'pakBulkDataOptional' is not turned into an optional payload. It keeps
		/// the bulkdata type that it was cooked as, so it is still found in a .ubulk IoChunk, just one living in
		/// a different container with a different cooked index.
		/// </summary>
		private ChunkAssignments AssignAsOptional(IReadOnlyList<OplogEntry> OplogEntries, UnrealTargetPlatform TargetPlatform, TargetReceipt? Receipt)
		{
			PackageGraph graph = PackageGraphBuilder.Build(OplogEntries);
			Log.Logger.LogInformation("BulkDataChunkAssigner (AssignAsOptional): assigning chunks for {Count} packages.", graph.NodeCount);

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

			IoChunkAssignerResult totals = new IoChunkAssignerResult();
			int splitPackages = 0;
			int payloadsToOptional = 0;
			Int64 bytesToOptional = 0;

			foreach (PackageNode node in graph.AllNodes)
			{
				PackageMetadata meta = graph.GetMetadata(node);

				IoChunkAssigner ioChunkAssigner = new IoChunkAssigner(meta.PackageFiles);

				foreach (BulkDataPayloadMetaData bulkMetaData in meta.BulkDataPayloadMetaData)
				{
					if (IsTexture(bulkMetaData) && IsVirtualTexture(bulkMetaData) == false && ShouldMipBeOptional(bulkMetaData))
					{
						ioChunkAssigner.AssignPayload(bulkMetaData, optionalBulkDataContainer);

						payloadsToOptional++;
						bytesToOptional += bulkMetaData.Size;
					}
					else
					{
						ioChunkAssigner.AssignPayload(bulkMetaData, bulkdataContainer);
					}
				}

				IoChunkAssignerResult result = ioChunkAssigner.BuildIoChunks(baseContainer, meta.PackageName);

				totals = totals.Combine(result);

				if (result.WasSplit)
				{
					splitPackages++;
				}
			}

			var assignments = new ChunkAssignments();

			AddContainer(assignments, baseContainer);
			AddContainer(assignments, bulkdataContainer);
			AddContainer(assignments, optionalBulkDataContainer);

			LogAssignerResult(assignments, totals, splitPackages);
			Log.Logger.LogInformation("Payloads treated as optional: {Count} with rawsize of {RawSize:F2} MiB", payloadsToOptional, bytesToOptional / (1024.0 * 1024.0));

			return assignments;
		}

		/// <summary>
		/// Assigns export data to container 'pak01' and each bulkdata payload to a container picked purely by
		/// its bulkdata type, so 'pak01-bulk', 'pak01-optionalbulk' or 'pak01-memorymappedbulk'.
		///
		/// The bulkdata type is part of a payload's FIoChunkId, so every payload cooked into the same IoChunk
		/// is sent to the same container here and nothing can ever need splitting. <see cref="IoChunkAssigner"/>
		/// should hand every cooked IoChunk over untouched and leave every bulkdata map alone, which makes this
		/// a way to exercise that path on its own.
		/// </summary>
		private ChunkAssignments AssignByType(IReadOnlyList<OplogEntry> OplogEntries, UnrealTargetPlatform TargetPlatform, TargetReceipt? Receipt)
		{
			PackageGraph graph = PackageGraphBuilder.Build(OplogEntries);
			Log.Logger.LogInformation("BulkDataChunkAssigner (AssignByType): assigning chunks for {Count} packages.", graph.NodeCount);

			var packageContainer = new ContainerChunk
			{
				ContainerChunkId = 0,
				Name = "pak01"
			};

			var bulkDataContainer = new ContainerChunk
			{
				ContainerChunkId = 1,
				Name = "pak01-bulk"
			};

			var optionalBulkDataContainer = new ContainerChunk
			{
				ContainerChunkId = 2,
				Name = "pak01-optionalbulk"
			};

			var memoryMappedBulkDataContainer = new ContainerChunk
			{
				ContainerChunkId = 3,
				Name = "pak01-memorymappedbulk"
			};

			IoChunkAssignerResult totals = new IoChunkAssignerResult();
			int splitPackages = 0;

			foreach (PackageNode node in graph.AllNodes)
			{
				PackageMetadata meta = graph.GetMetadata(node);

				IoChunkAssigner ioChunkAssigner = new IoChunkAssigner(meta.PackageFiles);

				foreach (BulkDataPayloadMetaData bulkMetaData in meta.BulkDataPayloadMetaData)
				{
					switch (bulkMetaData.ChunkId.AsBulkData.IoChunkType)
					{
						case IoChunkType.OptionalBulkData:
							ioChunkAssigner.AssignPayload(bulkMetaData, optionalBulkDataContainer);
							break;

						case IoChunkType.MemoryMappedBulkData:
							ioChunkAssigner.AssignPayload(bulkMetaData, memoryMappedBulkDataContainer);
							break;

						default:
							ioChunkAssigner.AssignPayload(bulkMetaData, bulkDataContainer);
							break;
					}
				}

				IoChunkAssignerResult result = ioChunkAssigner.BuildIoChunks(packageContainer, meta.PackageName);

				totals = totals.Combine(result);

				if (result.WasSplit)
				{
					splitPackages++;
				}
			}

			// Not every cook produces all three kinds of bulkdata, so only keep the containers that ended up
			// with something in them.
			var assignments = new ChunkAssignments();

			AddContainer(assignments, packageContainer);
			AddContainer(assignments, bulkDataContainer);
			AddContainer(assignments, optionalBulkDataContainer);
			AddContainer(assignments, memoryMappedBulkDataContainer);

			LogAssignerResult(assignments, totals, splitPackages);
			Log.Logger.LogInformation("Nothing should have needed splitting as each container holds a single bulkdata type.");

			return assignments;
		}

		/// <summary>
		/// Assigns export data to container 'pakStartup' or 'pakData' depending on whether the package is a
		/// startup package, and each bulkdata payload that ::ShouldBeOnDemand picks out to 'pakOnDemand'.
		///
		/// Payloads that stay behind are left in whichever container their package went to, so a package with
		/// no on demand data at all needs no splitting and hands its cooked IoChunks straight over.
		/// </summary>
		private ChunkAssignments AssignAsOnDemand(IReadOnlyList<OplogEntry> OplogEntries, UnrealTargetPlatform TargetPlatform, TargetReceipt? Receipt)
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

			IoChunkAssignerResult totals = new IoChunkAssignerResult();
			int splitPackages = 0;
			int payloadsToOnDemand = 0;
			Int64 bytesToOnDemand = 0;

			foreach (PackageNode node in graph.AllNodes)
			{
				PackageMetadata meta = graph.GetMetadata(node);

				// A startup package has to be in the startup container, and its bulkdata follows it unless the
				// payload is being moved out to the on demand container.
				ContainerChunk packageTarget = meta.IsStartupPackage ? startupContainer : dataContainer;

				IoChunkAssigner ioChunkAssigner = new IoChunkAssigner(meta.PackageFiles);

				foreach (BulkDataPayloadMetaData bulkMetaData in meta.BulkDataPayloadMetaData)
				{
					if (ShouldBeOnDemand(bulkMetaData))
					{
						ioChunkAssigner.AssignPayload(bulkMetaData, onDemandContainer);

						payloadsToOnDemand++;
						bytesToOnDemand += bulkMetaData.Size;
					}
					else
					{
						ioChunkAssigner.AssignPayload(bulkMetaData, packageTarget);
					}
				}

				IoChunkAssignerResult result = ioChunkAssigner.BuildIoChunks(packageTarget, meta.PackageName);

				totals = totals.Combine(result);

				if (result.WasSplit)
				{
					splitPackages++;
				}
			}

			var assignments = new ChunkAssignments();

			AddContainer(assignments, startupContainer);
			AddContainer(assignments, dataContainer);
			AddContainer(assignments, onDemandContainer);

			LogAssignerResult(assignments, totals, splitPackages);
			Log.Logger.LogInformation("Payloads moved to on demand: {Count} with rawsize of {RawSize:F2} MiB", payloadsToOnDemand, bytesToOnDemand / (1024.0 * 1024.0));

			return assignments;
		}

		// -----------------------------------------------------------------------------
		// Utility Methods
		// -----------------------------------------------------------------------------

		/// <summary>Payloads at or above this size are treated as high resolution by ::AssignBySize.</summary>
		private const Int64 MaxMidResSize = 1024 * 1024;

		/// <summary>
		/// Reports the results of IoChunkAssigner.BuildIoChunks <see cref="IoChunkAssignerResult"/> 
		/// </summary>
		private static void LogAssignerResult(ChunkAssignments assignments, IoChunkAssignerResult totals, int splitPackages)
		{
			Log.Logger.LogInformation("Files assigned: {Count}", totals.FileCount);
			Log.Logger.LogInformation("Bulkdata payloads assigned: {Count}", totals.BulkDataPayloadCount);
			Log.Logger.LogInformation("IoChunks split across containers: {Count} in {Packages} packages", totals.SplitIoChunkCount, splitPackages);
			Log.Logger.LogInformation("IoChunks unmodified: {Count}", totals.UnmodifiedIoChunkCount);
			Log.Logger.LogInformation("IoChunks modified: {Count}", totals.ModifiedIoChunkCount);
			Log.Logger.LogInformation("IoChunks created: {Count}", totals.CreatedIoChunkCount);
			Log.Logger.LogInformation("IoChunks defunct: {Count}", totals.DefunctIoChunkCount);
			Log.Logger.LogInformation("IoChunks empty: {Count}", totals.EmptyIoChunkCount);
			Log.Logger.LogInformation("Bulkdata payloads stripped of their duplicate non optional flag: {Count}", totals.StrippedDuplicatePayloadCount);

			Log.Logger.LogInformation("Container assignment breakdown:");
			// Note that these are IoChunk counts rather than payload counts, as a cooked IoChunk that was handed
			// over untouched no longer says how many payloads are inside it.
			foreach (ContainerChunk container in assignments.ContainerChunks)
			{
				Log.Logger.LogInformation("\t{Container}: {Count} files", container.Name, container.Files.Count);
			}
		}

		/// <summary>
		/// Adds a container to the assignments unless nothing was assigned to it. An empty container is still
		/// built, leaving behind a utoc/ucas pair holding nothing but a container header.
		/// </summary>
		private static void AddContainer(ChunkAssignments assignments, ContainerChunk container)
		{
			if (container.Files.Count > 0)
			{
				assignments.ContainerChunks.Add(container);
			}
			else
			{
				Log.Logger.LogInformation("Skipping container '{Container}' as no files were assigned to it.", container.Name);
			}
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
				if (uint.TryParse(tagValue, out uint MipWidth) && MipWidth >= 256)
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
				if (uint.TryParse(tagValue, out uint MipWidth) && MipWidth >= 256)
				{
					return true;
				}
			}

			return false;
		}

		private static bool ShouldBeOnDemand(BulkDataPayloadMetaData bulkMetaData)
		{
			return IsTexture(bulkMetaData) && !IsVirtualTexture(bulkMetaData) && ShouldMipBeOnDemand(bulkMetaData);
		}
	}
#nullable disable
}

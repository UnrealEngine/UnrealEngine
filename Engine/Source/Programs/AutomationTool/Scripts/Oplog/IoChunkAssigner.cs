// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.IoStore;
using EpicGames.Serialization;
using Microsoft.Extensions.Logging;
using System;
using System.Collections.Generic;
using System.IO;
using UnrealBuildTool;

namespace AutomationScripts.Oplog
{
#nullable enable
	/// <summary>
	/// The outcome of a call to <see cref="IoChunkAssigner.BuildIoChunks"/>.
	/// </summary>
	/// <param name="FileCount">Files added across all containers, being the export data files plus the bulkdata IoChunks.</param>
	/// <param name="BulkDataPayloadCount">The number of bulkdata payloads that were successfully resolved.</param>
	/// <param name="UnmodifiedIoChunkCount">IoChunks that were not modified during assignment.</param>
	/// <param name="SplitIoChunkCount">IoChunks that were split due to their bulkdata payloads assigned to different containers.</param>
	/// <param name="ModifiedIoChunkCount">IoChunks that existed at cook time but have been modified by the assignment process but still exist and will be written to containers. </param>
	/// <param name="CreatedIoChunkCount">IoChunks that were newly created during the assignment process and did not exist at cook time.</param>
	/// <param name="DefunctIoChunkCount">IoChunks that have had all data removed as part of the assignment process and will not be written to containers.</param>
	/// <param name="EmptyIoChunkCount">Empty IoChunks that were never assigned data during cooking.</param>
	/// <param name="StrippedDuplicatePayloadCount">The number of bulkdata payloads that had the duplicate non optional flag removed due to IoChunk splitting.</param>
	public readonly record struct IoChunkAssignerResult(
		int FileCount,
		int BulkDataPayloadCount,
		int UnmodifiedIoChunkCount,
		int SplitIoChunkCount,
		int ModifiedIoChunkCount,
		int CreatedIoChunkCount,
		int DefunctIoChunkCount,
		int EmptyIoChunkCount,
		int StrippedDuplicatePayloadCount)
	{
		/// <summary>Whether any of the package's bulkdata had to be rebuilt into new IoChunks.</summary>
		public bool WasSplit => ModifiedIoChunkCount + CreatedIoChunkCount > 0;

		/// <summary>Adds another result to this one, for totaling over many packages.</summary>
		public IoChunkAssignerResult Combine(IoChunkAssignerResult other)
		{
			return new IoChunkAssignerResult(
				FileCount + other.FileCount,
				BulkDataPayloadCount + other.BulkDataPayloadCount,
				UnmodifiedIoChunkCount + other.UnmodifiedIoChunkCount,
				SplitIoChunkCount + other.SplitIoChunkCount,
				ModifiedIoChunkCount + other.ModifiedIoChunkCount,
				CreatedIoChunkCount + other.CreatedIoChunkCount,
				DefunctIoChunkCount + other.DefunctIoChunkCount,
				EmptyIoChunkCount + other.EmptyIoChunkCount,
				StrippedDuplicatePayloadCount + other.StrippedDuplicatePayloadCount);
		}
	}

	/// <summary>
	/// Assigns the bulkdata payloads of a single cooked package to containers. Call
	/// <see cref="AssignPayload"/> for every payload, naming the container it should end up in, then
	/// <see cref="BuildIoChunks"/> to place the package's files. A cooked IoChunk whose payloads all agree on
	/// one container is handed over untouched, only a disagreement forces a rebuild.
	/// </summary>
	public class IoChunkAssigner
	{
		/// <summary>
		/// The package's export data files, from the oplog packagedata array. Expected to be a single entry, or
		/// two when the package also has an optional segment, in which case they differ by their multi output
		/// index and that is what decides which one a payload belongs to.
		/// </summary>
		private readonly IReadOnlyList<PackageFileInfo> PackageFiles;

		private readonly List<(BulkDataPayloadMetaData Payload, ContainerChunk Target)> PayloadAssignments = new();

		/// <summary>
		/// The index into <see cref="PackageFiles"/> of each segment's export data file, or
		/// <see cref="NotFound"/> if the package has no such segment. Resolved up front to keep the FIoChunkId
		/// decode out of the per payload path.
		/// </summary>
		private readonly int NormalSegmentPackageFileIndex = NotFound;
		private readonly int OptionalSegmentPackageFileIndex = NotFound;

		/// <summary>The container this package's memory mapped payloads went to, if any. See <see cref="AssignPayload"/>.</summary>
		private ContainerChunk? MemoryMappedTarget;

		public IoChunkAssigner(IReadOnlyList<PackageFileInfo> packageFiles)
		{
			PackageFiles = packageFiles;

			for (int Index = 0; Index < packageFiles.Count; Index++)
			{
				bool multiOutputIndexEnabled = new IoChunkId(packageFiles[Index].ChunkId).MultiOutputIndexEnabled;

				if (FindPackageFileIndex(multiOutputIndexEnabled) is int existingIndex && existingIndex != NotFound)
				{
					// Two export data files for the same segment leaves no way to tell which of them a payload
					// belongs to, and the one we do not pick keeps a bulkdata map whose payloads have moved.
					Log.Logger.LogError("{PackageFile}: shares a multi output index with '{OtherPackageFile}'. Its payloads will be patched into the latter.",
						packageFiles[Index].Filename, packageFiles[existingIndex].Filename);

					continue;
				}

				if (multiOutputIndexEnabled)
				{
					OptionalSegmentPackageFileIndex = Index;
				}
				else
				{
					NormalSegmentPackageFileIndex = Index;
				}
			}
		}

		/// <summary>
		/// Records that <paramref name="payload"/> should end up in <paramref name="target"/>. Every payload of
		/// the package must be assigned, in <see cref="PackageMetadata.BulkDataPayloadMetaData"/> order. The
		/// bulkdata map that <see cref="BuildIoChunks"/> produces is applied to the cooked package header by
		/// position, so a missing or re-ordered payload corrupts the header.
		/// </summary>
		/// <exception cref="BuildException">Thrown if a memory mapped payload is assigned to an on demand container.</exception>
		public void AssignPayload(BulkDataPayloadMetaData payload, ContainerChunk target)
		{
			if (payload.IsInline)
			{
				// Inline payloads live in the export data rather than an IoChunk of their own. They are also
				// skipped when the bulkdata map is applied to the cooked header, so they must not add an entry.
				return;
			}

			if (payload.IsMemoryMapped)
			{
				if (target.IsOnDemand)
				{
					throw new BuildException($"{DebugName}: memory mapped payload '{payload.ChunkId}' cannot be assigned to the on demand container '{target.Name}'.");
				}

				// The runtime forces a memory mapped payload's cooked index back to the default when it
				// rebuilds the FIoChunkId (see FExportArchive::SerializeBulkData), so a package cannot have a
				// second memory mapped IoChunk to split into.
				if (MemoryMappedTarget == null)
				{
					MemoryMappedTarget = target;
				}
				else if (MemoryMappedTarget != target)
				{
					Log.Logger.LogError("{PackageFile}: memory mapped payloads cannot be split across containers. Keeping the payload in '{Container}' rather than '{RejectedContainer}'.",
						DebugName, MemoryMappedTarget.Name, target.Name);

					target = MemoryMappedTarget;
				}
			}

			PayloadAssignments.Add((payload, target));
		}

		/// <summary>
		/// Places the package's export data files in <paramref name="packageTarget"/> and its bulkdata in the
		/// containers that the payloads were assigned to. Should only be called once, after all payloads have
		/// been assigned.
		/// <para>
		/// An export data file whose cooked IoChunks are each wanted by only one container keeps its cooked
		/// bulkdata map and those IoChunks are handed over as they are. Otherwise its bulkdata is rebuilt into
		/// one IoChunk per bulkdata type and target container, each given a cooked index that keeps their
		/// FIoChunkIds apart. Rebuilding is all or nothing per export data file, as the bulkdata map is applied
		/// to the cooked header by position and so supplying one entry means supplying them all.
		/// </para>
		/// </summary>
		/// <param name="packageTarget">The container to add the package's export data files to.</param>
		/// <param name="packageName">The name of the package that owns the payloads.</param>
		public IoChunkAssignerResult BuildIoChunks(ContainerChunk packageTarget, string packageName)
		{
			if (PackageFiles.Count == 0)
			{
				if (PayloadAssignments.Count > 0)
				{
					Log.Logger.LogError("{PackageName}: {Count} bulkdata payloads were assigned but the package has no export data to patch.", packageName, PayloadAssignments.Count);
				}

				return new IoChunkAssignerResult();
			}

			List<ResolvedPayload> payloads = ResolvePayloads(packageName);
			Dictionary<CbObjectId, long> payloadBytesByChunkId = SumPayloadBytesByChunkId(payloads);
			bool[] requiresSplit = FindSegmentsRequiringSplit(payloads, out int splitIoChunkCount);

			// Parallel to PackageFiles so that a payload's package file index finds its export data.
			List<ContainerChunkFile> packageIoChunks = new List<ContainerChunkFile>(PackageFiles.Count);
			foreach (PackageFileInfo packageFileInfo in PackageFiles)
			{
				packageIoChunks.Add(new ContainerChunkFile
				{
					ChunkId = packageFileInfo.ChunkId,
					PackageName = packageName,
					UfsPath = packageFileInfo.Filename,
					Size = packageFileInfo.Size
				});
			}

			// Unmodified IoChunks are keyed by their cooked FIoChunkId, rebuilt ones by the properties that
			// decide which payloads can share one. The list keeps creation order so files are added
			// deterministically.
			Dictionary<CbObjectId, ContainerChunkFile> unmodifiedIoChunks = new();
			Dictionary<(int PackageFileIndex, IoChunkType ChunkType, ContainerChunk Target), ContainerChunkFile> rebuiltIoChunks = new();
			List<(ContainerChunk Target, ContainerChunkFile IoChunk)> bulkDataIoChunkOrder = new();

			// The cooked IoChunks that a rebuild has taken over from, to work out which of them a rebuilt IoChunk
			// modifies in place and which are left defunct.
			HashSet<CbObjectId> replacedCookedChunkIds = new();

			// The next cooked index per package file and bulkdata type. The type is already part of the
			// FIoChunkId, so each type starts again from the default value.
			Dictionary<(int PackageFileIndex, IoChunkType ChunkType), int> nextCookedIndex = new();

			// The rebuilt IoChunks of each package file and bulkdata type in creation order. An empty payload of a
			// split package uses one of these when no rebuilt IoChunk exists for its own target.
			Dictionary<(int PackageFileIndex, IoChunkType ChunkType), List<(ContainerChunk Target, ContainerChunkFile IoChunk)>> rebuiltIoChunksByType = new();

			// The rebuilt IoChunks already added to bulkDataIoChunkOrder. A rebuilt IoChunk is added when its first
			// payload with bytes is placed, which keeps the order of the files the same as when every rebuilt
			// IoChunk was created at first use.
			HashSet<ContainerChunkFile> orderedRebuiltIoChunks = new();

			// The rebuilt IoChunks are created before any payload is placed, and only for payloads with bytes. An
			// empty payload has nothing to move, so it must not cause an IoChunk to exist. Such an IoChunk would end
			// up with no bytes and no segments, and so with nothing for the IoStore utilities to write.
			foreach (ResolvedPayload resolved in payloads)
			{
				if (!requiresSplit[resolved.PackageFileIndex] || resolved.Payload.Size == 0)
				{
					continue;
				}

				(int PackageFileIndex, IoChunkType ChunkType, ContainerChunk Target) rebuiltKey = (resolved.PackageFileIndex, resolved.ChunkId.IoChunkType, resolved.Target);
				if (rebuiltIoChunks.ContainsKey(rebuiltKey))
				{
					continue;
				}

				ContainerChunkFile rebuiltIoChunk = CreateBulkDataIoChunk(
					PackageFiles[resolved.PackageFileIndex],
					packageName,
					resolved.ChunkId,
					AllocateCookedIndex(nextCookedIndex, resolved.PackageFileIndex, resolved.ChunkId.IoChunkType, packageName));

				rebuiltIoChunks.Add(rebuiltKey, rebuiltIoChunk);

				(int PackageFileIndex, IoChunkType ChunkType) typeKey = (resolved.PackageFileIndex, resolved.ChunkId.IoChunkType);
				if (!rebuiltIoChunksByType.TryGetValue(typeKey, out List<(ContainerChunk Target, ContainerChunkFile IoChunk)>? typeIoChunks))
				{
					typeIoChunks = new List<(ContainerChunk Target, ContainerChunkFile IoChunk)>();
					rebuiltIoChunksByType.Add(typeKey, typeIoChunks);
				}

				typeIoChunks.Add((resolved.Target, rebuiltIoChunk));
			}

			int strippedDuplicatePayloadCount = 0;

			foreach (ResolvedPayload resolved in payloads)
			{
				CbObjectId cookedChunkId = resolved.Payload.ChunkId.AsObjectId;

				if (payloadBytesByChunkId[cookedChunkId] == 0)
				{
					// This payload's IoChunk is empty, so there is nothing to hand over or rebuild. The payload
					// still owns a slot in the bulkdata map, which is applied by position, so a rebuilt map has
					// to carry its entry through.
					if (requiresSplit[resolved.PackageFileIndex])
					{
						if (PreservePayloadMapEntry(packageIoChunks[resolved.PackageFileIndex], resolved))
						{
							strippedDuplicatePayloadCount++;
						}
					}

					continue;
				}

				if (requiresSplit[resolved.PackageFileIndex])
				{
					replacedCookedChunkIds.Add(cookedChunkId);

					// The payload's cooked IoChunk has bytes, and they belong to a payload of the same package file
					// and type, so that type always has a rebuilt IoChunk. Only an empty payload can be without one
					// for its own target.
					if (!rebuiltIoChunks.TryGetValue((resolved.PackageFileIndex, resolved.ChunkId.IoChunkType, resolved.Target), out ContainerChunkFile? rebuiltIoChunk))
					{
						rebuiltIoChunk = SelectRebuiltIoChunkForEmptyPayload(rebuiltIoChunksByType[(resolved.PackageFileIndex, resolved.ChunkId.IoChunkType)]);
					}

					if (resolved.Payload.Size > 0 && orderedRebuiltIoChunks.Add(rebuiltIoChunk))
					{
						bulkDataIoChunkOrder.Add((resolved.Target, rebuiltIoChunk));
					}

					if (AssignPayloadToIoChunk(packageIoChunks[resolved.PackageFileIndex], rebuiltIoChunk, resolved.Payload))
					{
						strippedDuplicatePayloadCount++;
					}
				}
				else if (resolved.Payload.Size > 0 && !unmodifiedIoChunks.ContainsKey(cookedChunkId))
				{
					// Reusing the payload's own cooked index and type reproduces the cooked IoChunk exactly, so
					// there is nothing to patch and no segments to gather. Size is left unset as the IoStore
					// utilities take it from the cook package store. An empty payload does not take part in the
					// agreement on the target, so it must not decide which container the IoChunk goes to.
					ContainerChunkFile unmodifiedIoChunk = CreateBulkDataIoChunk(
						PackageFiles[resolved.PackageFileIndex],
						packageName,
						resolved.ChunkId,
						resolved.ChunkId.BulkDataCookedIndex);

					unmodifiedIoChunks.Add(cookedChunkId, unmodifiedIoChunk);
					bulkDataIoChunkOrder.Add((resolved.Target, unmodifiedIoChunk));
				}
			}

			int totalFiles = 0;

			foreach (ContainerChunkFile packageIoChunk in packageIoChunks)
			{
				packageTarget.Files.Add(packageIoChunk);
				totalFiles++;
			}

			foreach ((ContainerChunk target, ContainerChunkFile bulkDataIoChunk) in bulkDataIoChunkOrder)
			{
				target.Files.Add(bulkDataIoChunk);
				totalFiles++;
			}

			// A rebuilt IoChunk either kept the FIoChunkId of a cooked one, modifying it in place, or carries an
			// FIoChunkId of its own. The cooked IoChunks left without a rebuilt one to keep their FIoChunkId
			// alive are the ones that go defunct.
			int modifiedIoChunkCount = CountModifiedIoChunks(replacedCookedChunkIds, rebuiltIoChunks.Values);

			return new IoChunkAssignerResult(
				totalFiles,
				payloads.Count,
				unmodifiedIoChunks.Count,
				splitIoChunkCount,
				modifiedIoChunkCount,
				rebuiltIoChunks.Count - modifiedIoChunkCount,
				replacedCookedChunkIds.Count - modifiedIoChunkCount,
				CountEmptyIoChunks(payloadBytesByChunkId),
				strippedDuplicatePayloadCount);
		}

		// -----------------------------------------------------------------------------
		// Utility Methods
		// -----------------------------------------------------------------------------

		private const int NotFound = -1;

		private const long NoDuplicateOffset = -1;

		/// <summary>An assigned payload paired with the values decoded from its FIoChunkId.</summary>
		private readonly record struct ResolvedPayload(BulkDataPayloadMetaData Payload, BulkDataIoChunkId ChunkId, int PackageFileIndex, ContainerChunk Target);

		/// <summary>Identifies this package in log messages before the package name is known.</summary>
		private string DebugName => PackageFiles.Count > 0 ? PackageFiles[0].Filename : "unknown package";

		/// <summary>
		/// Decodes each assigned payload's FIoChunkId once and drops any that cannot be placed, so the passes
		/// that follow repeat neither the work nor the validation.
		/// </summary>
		private List<ResolvedPayload> ResolvePayloads(string packageName)
		{
			List<ResolvedPayload> payloads = new List<ResolvedPayload>(PayloadAssignments.Count);

			foreach ((BulkDataPayloadMetaData payload, ContainerChunk target) in PayloadAssignments)
			{
				BulkDataIoChunkId payloadChunkId = payload.ChunkId.AsBulkData;

				if (!payloadChunkId.IoChunkType.IsBulkDataType())
				{
					Log.Logger.LogError("{PackageName}: payload '{ChunkId}' is not a bulkdata chunk type and cannot be assigned.", packageName, payload.ChunkId);
					continue;
				}

				int packageFileIndex = FindPackageFileIndex(payloadChunkId.MultiOutputIndexEnabled);
				if (packageFileIndex == NotFound)
				{
					Log.Logger.LogError("{PackageName}: payload '{ChunkId}' does not belong to any of the package's export data files.", packageName, payload.ChunkId);
					continue;
				}

				payloads.Add(new ResolvedPayload(payload, payloadChunkId, packageFileIndex, target));
			}

			return payloads;
		}

		/// <summary>
		/// Calculates the total number of bulkdata payload bytes assigned to each IoChunk. Note that due to
		/// a bug in cooking output it is possible to create empty IoChunks that have no bytes assigned. Although
		/// these IoChunks do not exist there will be empty bulkdata payloads referencing them in the
		/// package headers bulkdata map, so these entries need to be maintained.
		/// </summary>
		private static Dictionary<CbObjectId, long> SumPayloadBytesByChunkId(List<ResolvedPayload> payloads)
		{
			Dictionary<CbObjectId, long> payloadBytesByChunkId = new();

			foreach (ResolvedPayload resolved in payloads)
			{
				CbObjectId cookedChunkId = resolved.Payload.ChunkId.AsObjectId;

				payloadBytesByChunkId.TryGetValue(cookedChunkId, out long groupBytes);
				payloadBytesByChunkId[cookedChunkId] = groupBytes + resolved.Payload.Size;
			}

			return payloadBytesByChunkId;
		}

		/// <summary>Calculates how many IoChunks are empty because all of their assigned payloads are empty.</summary>
		private static int CountEmptyIoChunks(Dictionary<CbObjectId, long> payloadBytesByChunkId)
		{
			int emptyIoChunkCount = 0;

			foreach (KeyValuePair<CbObjectId, long> group in payloadBytesByChunkId)
			{
				if (group.Value == 0)
				{
					emptyIoChunkCount++;
				}
			}

			return emptyIoChunkCount;
		}

		/// <summary>
		/// Returns, per export data file, whether its bulkdata IoChunks need to be rebuilt, which is will
		/// only occur when the payloads for one of its cooked IoChunks are assigned to different containers.
		/// Empty payloads are skipped as they are not a valid reason to rebuild an IoChunk.
		/// </summary>
		/// <param name="splitIoChunkCount">The number of cooked IoChunks whose payloads disagreed.</param>
		private bool[] FindSegmentsRequiringSplit(List<ResolvedPayload> payloads, out int splitIoChunkCount)
		{
			bool[] requiresSplit = new bool[PackageFiles.Count];
			Dictionary<CbObjectId, ContainerChunk> targetByCookedChunkId = new();
			HashSet<CbObjectId> splitCookedChunkIds = new();

			foreach (ResolvedPayload resolved in payloads)
			{
				CbObjectId cookedChunkId = resolved.Payload.ChunkId.AsObjectId;

				if (resolved.Payload.Size == 0)
				{
					continue;
				}

				if (targetByCookedChunkId.TryGetValue(cookedChunkId, out ContainerChunk? agreedTarget))
				{
					if (agreedTarget != resolved.Target)
					{
						requiresSplit[resolved.PackageFileIndex] = true;
						splitCookedChunkIds.Add(cookedChunkId);
					}
				}
				else
				{
					targetByCookedChunkId.Add(cookedChunkId, resolved.Target);
				}
			}

			splitIoChunkCount = splitCookedChunkIds.Count;

			return requiresSplit;
		}

		/// <summary>
		/// Selects the rebuilt IoChunk for an empty payload of a split package when no payload with bytes shares
		/// its target. The payload has no bytes to read, but its bulkdata map entry still names the IoChunk, so an
		/// IoChunk in a container that is always installed is preferred over one that is fetched on demand.
		/// </summary>
		/// <param name="typeIoChunks">The rebuilt IoChunks of the payload's package file and type in creation order.</param>
		private static ContainerChunkFile SelectRebuiltIoChunkForEmptyPayload(List<(ContainerChunk Target, ContainerChunkFile IoChunk)> typeIoChunks)
		{
			foreach ((ContainerChunk target, ContainerChunkFile ioChunk) in typeIoChunks)
			{
				if (!target.IsOnDemand)
				{
					return ioChunk;
				}
			}

			return typeIoChunks[0].IoChunk;
		}

		/// <summary>
		/// Counts the rebuilt IoChunks that modify a cooked IoChunk in place. A rebuilt IoChunk given the default
		/// cooked index reproduces the FIoChunkId of the cooked one it took over from, so that FIoChunkId still
		/// names a chunk in the build, just one holding fewer payloads than cooking put in it. The rest carry an
		/// FIoChunkId that cooking never wrote and so are new IoChunks.
		/// </summary>
		private static int CountModifiedIoChunks(HashSet<CbObjectId> replacedCookedChunkIds, IEnumerable<ContainerChunkFile> rebuiltIoChunks)
		{
			int modifiedIoChunkCount = 0;

			foreach (ContainerChunkFile rebuiltIoChunk in rebuiltIoChunks)
			{
				if (replacedCookedChunkIds.Contains(rebuiltIoChunk.ChunkId))
				{
					modifiedIoChunkCount++;
				}
			}

			return modifiedIoChunkCount;
		}

		/// <summary>
		/// Creates the IoChunk that a payload of the given type and cooked index is packed into, building the
		/// FIoChunkId from the same values the runtime rebuilds it from. Passing the payload's own cooked index
		/// reproduces the FIoChunkId and filename that cooking gave it.
		/// </summary>
		private static ContainerChunkFile CreateBulkDataIoChunk(PackageFileInfo packageFileInfo, string packageName, BulkDataIoChunkId payloadChunkId, BulkDataCookedIndex cookedIndex)
		{
			PackageId packageId = new IoChunkId(packageFileInfo.ChunkId).AsPackage.PackageId;

			return new ContainerChunkFile
			{
				ChunkId = IoChunkId.CreateBulkDataIoChunkId(packageId.Value, payloadChunkId.MultiOutputIndexEnabled, cookedIndex.Value, payloadChunkId.IoChunkType).AsObjectId,
				PackageName = packageName,
				UfsPath = Path.ChangeExtension(packageFileInfo.Filename, cookedIndex.Extension + GetBulkDataExtension(payloadChunkId.IoChunkType))
			};
		}

		/// <summary>
		/// Appends a payload to the end of an IoChunk and patches the package's bulkdata map to point at its new
		/// home. Flags are copied so it stays the kind of bulkdata it was cooked as although it is possible for
		/// the duplicate non optional flag to be stripped. The cooked index is read back out of the
		/// IoChunk's own FIoChunkId so the two can never disagree.
		/// </summary>
		/// <returns>Whether the payload had a duplicated non optional flag removed.</returns>
		private static bool AssignPayloadToIoChunk(ContainerChunkFile packageIoChunk, ContainerChunkFile bulkDataIoChunk, BulkDataPayloadMetaData payload)
		{
			packageIoChunk.BulkDataMap.Add(new BulkDataMapEntry(
				bulkDataIoChunk.Size,
				NoDuplicateOffset,
				payload.Size,
				StripDuplicateNonOptionalPayload(payload.Flags),
				new IoChunkId(bulkDataIoChunk.ChunkId).AsBulkData.BulkDataCookedIndex.Value));

			// An empty payload has no bytes to gather, and the map entry above already points at the right
			// offset for a zero length read.
			if (payload.Size > 0)
			{
				bulkDataIoChunk.BulkDataSegments.Add(new BulkDataSegments(
					payload.ChunkId.AsObjectId,
					payload.Offset,
					payload.Size));

				bulkDataIoChunk.Size += payload.Size;
			}

			return payload.IsDuplicateNonOptional;
		}

		/// <summary>
		/// Copies a payload's cooked bulkdata map entry while attempting to preserve the existing values. Typically
		/// this will be used for payload entries representing empty payloads, which can't be assigned anywhere but
		/// take up space in the bulkdata map and need to be included in the patching.
		/// Note that the duplicate non optional flag can still be stripped if required.
		/// </summary>
		/// <returns>Whether the payload had to give up its duplicate non optional payload flag.</returns>
		private static bool PreservePayloadMapEntry(ContainerChunkFile packageIoChunk, ResolvedPayload resolved)
		{
			bool isDuplicateNonOptional = resolved.Payload.IsDuplicateNonOptional;

			packageIoChunk.BulkDataMap.Add(new BulkDataMapEntry(
				resolved.Payload.Offset,
				isDuplicateNonOptional ? NoDuplicateOffset : resolved.Payload.DuplicateOffset,
				resolved.Payload.Size,
				StripDuplicateNonOptionalPayload(resolved.Payload.Flags),
				resolved.ChunkId.BulkDataCookedIndex.Value));

			return isDuplicateNonOptional;
		}

		/// <summary>
		/// Removes BulkDataFlags.DuplicateNonOptionalPayload from the provided BulkDataFlags and then returns it.
		/// </summary>
		private static BulkDataFlags StripDuplicateNonOptionalPayload(BulkDataFlags flags)
		{
			return flags & ~BulkDataFlags.DuplicateNonOptionalPayload;
		}

		/// <summary>
		/// Hands out the next unused cooked index for a package file and bulkdata type. The first IoChunk of each
		/// type keeps the default index, so an unsplit package keeps the FIoChunkId and filename cooking gave it.
		/// </summary>
		private static BulkDataCookedIndex AllocateCookedIndex(Dictionary<(int PackageFileIndex, IoChunkType ChunkType), int> nextCookedIndex, int packageFileIndex, IoChunkType ioChunkType, string packageName)
		{
			(int PackageFileIndex, IoChunkType ChunkType) counterKey = (packageFileIndex, ioChunkType);

			nextCookedIndex.TryGetValue(counterKey, out int cookedIndexValue);

			if (cookedIndexValue > byte.MaxValue)
			{
				Log.Logger.LogError("{PackageName}: ran out of cooked index values for '{ChunkType}' payloads. IoChunks will share an FIoChunkId.", packageName, ioChunkType);
				cookedIndexValue = byte.MaxValue;
			}

			nextCookedIndex[counterKey] = cookedIndexValue + 1;

			return new BulkDataCookedIndex((byte)cookedIndexValue);
		}

		/// <summary>
		/// Finds the export data file that a payload was serialized with. The multi output index means the
		/// same thing on export data and bulkdata chunk ids, so the payload's own index pairs them up.
		/// </summary>
		private int FindPackageFileIndex(bool multiOutputIndexEnabled)
		{
			return multiOutputIndexEnabled ? OptionalSegmentPackageFileIndex : NormalSegmentPackageFileIndex;
		}

		/// <summary>
		/// Returns the file extension that cooking gives to the given bulkdata type. The IoStore utilities fall
		/// back to matching on these extensions when a chunk type cannot be derived from an FIoChunkId, so the
		/// generated paths have to agree with them. Callers reject non bulkdata types already, so reaching the
		/// default case means a new bulkdata type needs an extension here.
		/// </summary>
		private static string GetBulkDataExtension(IoChunkType ioChunkType)
		{
			switch (ioChunkType)
			{
				case IoChunkType.BulkData:
					return ".ubulk";

				case IoChunkType.OptionalBulkData:
					return ".uptnl";

				case IoChunkType.MemoryMappedBulkData:
					return ".m.ubulk";

				default:
					Log.Logger.LogError("'{ChunkType}' has no bulkdata file extension, defaulting to '.ubulk'.", ioChunkType);
					return ".ubulk";
			}
		}
	}
#nullable disable
}

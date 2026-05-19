// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using EpicGames.Serialization;
using Microsoft.Extensions.Logging;
using System.Collections.Generic;

namespace AutomationScripts.Oplog
{
#nullable enable
	/// <summary>
	/// Reader-side counterpart to <c>ChunkAssignmentJsonWriter.WriteOp</c>. The op key is
	/// <c>"ChunkAssignment"</c>; the attachment payload is a CbObject containing a
	/// <c>chunks</c> array of <c>{ id, name?, encguid?, path?, ondemand?, signed?,
	/// encrypt_index?, files: [ { id?, pkg?, path?, size? } ] }</c>.
	/// <c>id</c> on the file is the <see cref="CbObjectId"/> from the cook oplog's packagedata
	/// / bulkdata; <c>pkg</c> and <c>path</c> are populated only when the file has no
	/// CbObjectId or the staged path diverges from the canonical cook path. The container-level
	/// <c>path</c>/<c>ondemand</c>/<c>signed</c>/<c>encrypt_index</c> fields are consumed by
	/// the IoStore container generator (see <c>FChunkAssignment::FromOplog</c>).
	/// </summary>
	[OplogEntry("ChunkAssignmentOp")]
	public sealed class ChunkAssignmentOp : OplogEntry
	{
		public ChunkAssignments Assignments { get; private set; } = new ChunkAssignments();

		public override string GetKey() { return "ChunkAssignment"; }

		public override bool ParseData(CbField entryField, string BaseOplogURL)
		{
			CbField attachmentData = entryField["value"];
			CbObject attachment = DownloadAttachment(BaseOplogURL, attachmentData.AsAttachment());
			if (attachment == CbObject.Empty)
			{
				Log.Logger.LogWarning("ChunkAssignmentOp: empty attachment");
				return false;
			}

			foreach (CbField chunkField in attachment["chunks"].AsArray())
			{
				CbObject chunkObj = chunkField.AsObject();
				Assignments.ContainerChunks.Add(ContainerChunk.FromCbObject(chunkObj));
			}

			Log.Logger.LogInformation("ChunkAssignmentOp: parsed {Count} chunk(s) from oplog", Assignments.ContainerChunks.Count);
			return true;
		}

		/// <summary>
		/// Fills in missing <see cref="ContainerChunkFile.FilePath"/> values by looking up
		/// each file's <see cref="IoChunkId"/> against the packagedata / bulkdata entries of
		/// all <see cref="PackageOplogEntry"/> instances in <paramref name="entries"/>. Files
		/// with no IoChunkId (already carrying explicit FilePath) are left untouched.
		/// </summary>
		public void ResolveFilenames(IReadOnlyCollection<OplogEntry> entries)
		{
			var idToFile = new Dictionary<CbObjectId, (string PackageName, string Filename)>();
			foreach (OplogEntry entry in entries)
			{
				if (entry is not PackageOplogEntry pkg)
				{
					continue;
				}
				foreach (PackageFileInfo pf in pkg.PackageFiles)
				{
					idToFile[pf.ChunkId] = (pkg.PackageName, pf.Filename);
				}
				foreach (PackageFileInfo bf in pkg.BulkDataFiles)
				{
					idToFile[bf.ChunkId] = (pkg.PackageName, bf.Filename);
				}
			}

			int resolved = 0, missing = 0;
			foreach (ContainerChunk chunk in Assignments.ContainerChunks)
			{
				foreach (ContainerChunkFile file in chunk.Files)
				{
					if (file.ChunkId == CbObjectId.Zero)
					{
						continue;
					}
					if (idToFile.TryGetValue(file.ChunkId, out var info))
					{
						file.PackageName ??= info.PackageName;
						file.UfsPath     ??= info.Filename;
						file.FilePath    ??= info.Filename;
						resolved++;
					}
					else
					{
						missing++;
					}
				}
			}

			if (missing > 0)
			{
				Log.Logger.LogWarning(
					"ChunkAssignmentOp: failed to resolve {Missing} IoChunkId(s) against packagedata/bulkdata; {Resolved} resolved",
					missing, resolved);
			}
		}
	}
#nullable disable
}

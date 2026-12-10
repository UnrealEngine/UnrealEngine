// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.IoStore;
using EpicGames.Serialization;
using Microsoft.Extensions.Logging;
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using UnrealBuildTool;

namespace AutomationScripts.Oplog
{
#nullable enable
	/// <summary>
	/// One entry from the cook bulkdata lookup table (mirrors <c>FZenBulkDataLookupTableEntry</c> on the C++ side).
	/// Carried per file so the chunk-assignment output can describe bulk slicing without
	/// re-reading the oplog at consume time.
	/// </summary>
	public record BulkDataMapEntry(Int64 Offset, Int64 DuplicateOffset, Int64 Size, BulkDataFlags Flags, byte CookedIndex);

	/// <summary>
	/// One inline bulk-data segment (a sub-range inside another IO Store chunk).
	/// </summary>
	public record BulkDataSegments(CbObjectId ChunkId, Int64 Offset, Int64 Size);

	/// <summary>
	/// One file assigned to a <see cref="ContainerChunk"/>.
	/// <para>
	/// <see cref="ChunkId"/> is the identifying CbObjectId from the cook oplog. <see cref="PackageName"/>
	/// and <see cref="UfsPath"/> are written for every asset so readers can interpret the entry
	/// directly without resolving <see cref="ChunkId"/> back to the oplog. <see cref="FilePath"/>
	/// (the on-disk source path) is only carried for files that have no <see cref="ChunkId"/>
	/// (loose / uncooked / locres / locmeta files); files with a ChunkId are sourced from their
	/// IO Store chunk, so they need no source FilePath.
	/// </para>
	/// </summary>
	public class ContainerChunkFile
	{
		public CbObjectId ChunkId { get; set; }

		public string? PackageName { get; set; }

		public string? FilePath { get; set; }

		public string? UfsPath { get; set; }

		public Int64 Size { get; set; }

		public bool Compress { get; set; } = true;

		public bool Encrypt { get; set; } = false;

		public bool Rehydrate { get; set; } = false;

		public List<BulkDataMapEntry> BulkDataMap { get; init; } = new List<BulkDataMapEntry>();

		public List<BulkDataSegments> BulkDataSegments { get; init; } = new List<BulkDataSegments>();
	};

	/// <summary>
	/// One pak/iostore container chunk produced by the chunk assigner.
	/// </summary>
	public class ContainerChunk
	{
		public int ContainerChunkId { get; set; }

		public string? Name { get; set; }

		public string? EncryptionKeyGuid { get; set; }

		public string? EncryptionMethod { get; set; }

		public string? Path { get; set; }

		public bool IsOnDemand { get; set; }

		/// <summary>
		/// True when the chunk assigner designates this container as Individual Asset Download (IAD) content.
		/// Serialized as an explicit "iad" flag so the IO Store shader library processor can exclude IAD
		/// containers from shader assignment authoritatively, instead of inferring IAD-ness from the container name.
		/// </summary>
		public bool IsIAD { get; set; }

		/// <summary>
		/// Name of the installed container (e.g. "pakchunk40") that receives this IAD container's shader code,
		/// overriding PrimaryContainerForIADShaderCodeRedirect for this container only. Serialized as
		/// "iadshaderredirect"; ignored unless <see cref="IsIAD"/> is set and the platform is listed in
		/// [ShaderCodeLibrary.PakChunkOverride]:IADShaderAssignmentDisabledPlatforms.
		/// </summary>
		public string? IadShaderRedirectContainer { get; set; }

		public bool IsSigned { get; set; }

		public bool EncryptIndex { get; set; }

		/// <summary>
		/// Container-level compression decision resolved from the CompressedChunkWildcard /
		/// AllowPerChunkCompressionWildcard packaging settings (see
		/// <see cref="ChunkAssignments.ApplyPackagingFlags"/>). Defaults off; serialized as an
		/// explicit "compressed" flag so the IO Store commandlet can mark the container compressed
		/// even when extension skip-lists leave no individually-compressed file behind.
		/// </summary>
		public bool Compress { get; set; } = false;

		public List<ContainerChunkFile> Files { get; init; } = new List<ContainerChunkFile>();

		public static ContainerChunk FromCbObject(CbObject chunkObj)
		{
			var container = new ContainerChunk
			{
				ContainerChunkId = (int)chunkObj["id"].AsInt64(),
				Name = chunkObj["name"].AsString(),
				EncryptionKeyGuid = chunkObj["encguid"].AsString(),
				EncryptionMethod = ReadOptionalString(chunkObj, "encmode"),
				Path = ReadOptionalString(chunkObj, "path"),
				IsOnDemand = chunkObj.Find("ondemand").AsBool(false),
				IsIAD = chunkObj.Find("iad").AsBool(false),
				IadShaderRedirectContainer = ReadOptionalString(chunkObj, "iadshaderredirect"),
				IsSigned = chunkObj.Find("signed").AsBool(false),
				EncryptIndex = chunkObj.Find("encrypt_index").AsBool(false),
				Compress = chunkObj.Find("compressed").AsBool(false),
			};

			foreach (CbField fileField in chunkObj["files"].AsArray())
			{
				CbObject fileObj = fileField.AsObject();

				CbObjectId chunkId = CbObjectId.Zero;
				CbField idField = fileObj.Find("id");
				if (idField.HasValue())
				{
					chunkId = idField.AsObjectId();
				}

				string? pkg = ReadOptionalString(fileObj, "pkg");
				string? ufs = ReadOptionalString(fileObj, "ufs");
				string? path = ReadOptionalString(fileObj, "path");
				long size = (long)fileObj.Find("size").AsInt64();

				var file = new ContainerChunkFile
				{
					ChunkId = chunkId,
					PackageName = pkg,
					FilePath = path,
					UfsPath = ufs,
					Size = size,
					Compress = !fileObj.Find("uncompressed").AsBool(false),
					Encrypt = fileObj.Find("encrypt").AsBool(false),
					Rehydrate = fileObj.Find("rehydrate").AsBool(false),
				};

				CbField bulkMap = fileObj.Find("bulk_data_map");
				if (bulkMap.HasValue())
				{
					foreach (CbField entry in bulkMap.AsArray())
					{
						CbObject e = entry.AsObject();
						file.BulkDataMap.Add(new BulkDataMapEntry(
							Offset: (long)e["offset"].AsInt64(),
							DuplicateOffset: (long)e["duplicate_offset"].AsInt64(),
							Size: (long)e["size"].AsInt64(),
							Flags: (BulkDataFlags)e["flags"].AsUInt32(),
							CookedIndex: (byte)e["cooked_index"].AsUInt64()
						));
					}
				}

				CbField bulkSegs = fileObj.Find("bulk_data_segments");
				if (bulkSegs.HasValue())
				{
					foreach (CbField entry in bulkSegs.AsArray())
					{
						CbObject e = entry.AsObject();
						CbObjectId segId = e.Find("id").HasValue()
							? e["id"].AsObjectId()
							: CbObjectId.Zero;
						file.BulkDataSegments.Add(new BulkDataSegments(
							ChunkId: segId,
							Offset: (long)e["offset"].AsInt64(),
							Size: (long)e["size"].AsInt64()
						));
					}
				}

				container.Files.Add(file);
			}
			return container;
		}

		public void WriteToCompactBinary(CbWriter Writer)
		{
			Writer.BeginObject();
			Writer.WriteInteger("id", ContainerChunkId);
			if (!string.IsNullOrEmpty(Name))
			{
				Writer.WriteString("name", Name);
			}
			if (!string.IsNullOrEmpty(EncryptionKeyGuid))
			{
				Writer.WriteString("encguid", EncryptionKeyGuid);
			}
			if (!string.IsNullOrEmpty(EncryptionMethod))
			{
				Writer.WriteString("encmode", EncryptionMethod);
			}
			if (!string.IsNullOrEmpty(Path))
			{
				Writer.WriteString("path", Path);
			}
			if (IsOnDemand)
			{
				Writer.WriteBool("ondemand", true);
			}
			if (IsIAD)
			{
				Writer.WriteBool("iad", true);
			}
			if (IsIAD && !string.IsNullOrEmpty(IadShaderRedirectContainer))
			{
				Writer.WriteString("iadshaderredirect", IadShaderRedirectContainer);
			}
			if (IsSigned)
			{
				Writer.WriteBool("signed", true);
			}
			if (EncryptIndex)
			{
				Writer.WriteBool("encrypt_index", true);
			}
			if (Compress)
			{
				Writer.WriteBool("compressed", true);
			}
			Writer.BeginArray("files", CbFieldType.Object);
			foreach (ContainerChunkFile file in Files)
			{
				WriteFileCb(Writer, file);
			}
			Writer.EndArray();
			Writer.EndObject();
		}

		private static void WriteFileCb(CbWriter w, ContainerChunkFile file)
		{
			w.BeginObject();

			bool hasChunkId = file.ChunkId != CbObjectId.Zero;
			if (hasChunkId)
			{
				w.WriteObjectId("id", file.ChunkId);
			}

			if (!string.IsNullOrEmpty(file.PackageName))
			{
				w.WriteString("pkg", file.PackageName);
			}
			if (!string.IsNullOrEmpty(file.UfsPath))
			{
				w.WriteString("ufs", file.UfsPath);
			}

			// Only files without a chunk id are sourced from an on-disk file; those need the
			// FilePath. Files with a chunk id read their bytes from the IO Store chunk.
			if (!hasChunkId && !string.IsNullOrEmpty(file.FilePath))
			{
				w.WriteString("path", file.FilePath);
			}

			if (file.Size != 0)
			{
				w.WriteInteger("size", file.Size);
			}

			if (!file.Compress)
			{
				w.WriteBool("uncompressed", true);
			}
			if (file.Encrypt)
			{
				w.WriteBool("encrypt", true);
			}
			if (file.Rehydrate)
			{
				w.WriteBool("rehydrate", true);
			}

			if (file.BulkDataMap.Count > 0)
			{
				w.BeginArray("bulk_data_map", CbFieldType.Object);
				foreach (BulkDataMapEntry e in file.BulkDataMap)
				{
					w.BeginObject();
					w.WriteInteger("offset", e.Offset);
					w.WriteInteger("duplicate_offset", e.DuplicateOffset);
					w.WriteInteger("size", e.Size);
					w.WriteInteger("flags", (uint)e.Flags);
					w.WriteInteger("cooked_index", e.CookedIndex);
					w.EndObject();
				}
				w.EndArray();
			}

			if (HasNonZeroSegment(file.BulkDataSegments))
			{
				w.BeginArray("bulk_data_segments", CbFieldType.Object);
				foreach (BulkDataSegments seg in file.BulkDataSegments)
				{
					if (seg.Offset == 0 && seg.Size == 0 && seg.ChunkId == CbObjectId.Zero)
					{
						continue;
					}
					w.BeginObject();
					if (seg.ChunkId != CbObjectId.Zero)
					{
						w.WriteObjectId("id", seg.ChunkId);
					}
					w.WriteInteger("offset", seg.Offset);
					w.WriteInteger("size", seg.Size);
					w.EndObject();
				}
				w.EndArray();
			}

			w.EndObject();
		}

		private static bool HasNonZeroSegment(IReadOnlyList<BulkDataSegments> segments)
		{
			foreach (BulkDataSegments seg in segments)
			{
				if (seg.Offset != 0 || seg.Size != 0 || seg.ChunkId != CbObjectId.Zero)
				{
					return true;
				}
			}
			return false;
		}

		private static string? ReadOptionalString(CbObject obj, string name)
		{
			CbField f = obj.Find(name);
			if (!f.HasValue())
			{
				return null;
			}
			string s = f.AsString();
			return string.IsNullOrEmpty(s) ? null : s;
		}
	};

	/// <summary>
	/// Result of <see cref="ChunkAssigner.AssignChunks"/>. Replaces the DataTable-based output
	/// the assigner pipeline used historically.
	/// </summary>
	public class ChunkAssignments
	{
		public List<ContainerChunk> ContainerChunks { get; init; } = new List<ContainerChunk>();

		/// <summary>
		/// The standard prefix for a ufs path.
		/// </summary>
		public const string UfsPathPrefix = "../../../";

		/// <summary>
		/// Make sure that every ufs path in every container starts with the Ufs prefix.
		/// </summary>
		public void ApplyUfsPathPrefix()
		{
			foreach (ContainerChunk container in ContainerChunks)
			{
				Parallel.ForEach(container.Files, file =>
				{
					if (!string.IsNullOrEmpty(file.UfsPath) && !file.UfsPath!.StartsWith(UfsPathPrefix, StringComparison.Ordinal))
					{
						file.UfsPath = UfsPathPrefix + file.UfsPath;
					}
				});
			}
		}

		/// <summary>
		/// Gives every container that has no encryption key yet the given key. A container that already carries a key keeps it.
		/// Does nothing when <paramref name="encryptionKeyGuid"/> is empty. Must run before <see cref="ApplyPackagingFlags"/>,
		/// which forces full encryption of the files of a container with a key.
		/// </summary>
		/// <returns>The number of containers that were given the key.</returns>
		public int ApplyEncryptionKeyOverride(string? encryptionKeyGuid)
		{
			if (string.IsNullOrEmpty(encryptionKeyGuid))
			{
				return 0;
			}

			int stamped = 0;
			foreach (ContainerChunk container in ContainerChunks)
			{
				if (string.IsNullOrEmpty(container.EncryptionKeyGuid))
				{
					container.EncryptionKeyGuid = encryptionKeyGuid;
					stamped++;
				}
			}
			return stamped;
		}

		/// <summary>
		/// Stamps every <see cref="ContainerChunkFile"/> with its per-file
		/// <see cref="ContainerChunkFile.Compress"/> / <see cref="ContainerChunkFile.Encrypt"/> /
		/// <see cref="ContainerChunkFile.Rehydrate"/> flags using the same global-packaging-setting
		/// rules.
		/// <para>
		/// Compression is resolved per container against the CompressedChunkWildcard /
		/// AllowPerChunkCompressionWildcard packaging settings
		/// The resolved value is stored on <see cref="ContainerChunk.Compress"/> and, after the
		/// per-file extension skip-lists are applied, on each <see cref="ContainerChunkFile.Compress"/>.
		/// </para>
		/// </summary>
		public void ApplyPackagingFlags(
			bool compressed,
			bool rehydrateAssets,
			EncryptionAndSigning.CryptoSettings? cryptoSettings,
			HashSet<string>? fileExtensionsToSkipCompression,
			HashSet<string>? fileExtensionsToSkipEncryption,
			IReadOnlyList<string>? compressedChunkWildcards = null,
			IReadOnlyList<string>? allowPerChunkCompressionWildcards = null)
		{
			foreach (ContainerChunk container in ContainerChunks)
			{
				string matchName = !string.IsNullOrEmpty(container.Name) ? container.Name! : $"pakchunk{container.ContainerChunkId}";
				bool containerCompressed = PackagingFileFlags.MatchesAnyWildcard(matchName, allowPerChunkCompressionWildcards)
					? PackagingFileFlags.MatchesAnyWildcard(matchName, compressedChunkWildcards)
					: compressed;
				// if the container was already marked as compressed let it be compressed.
				container.Compress |= containerCompressed;

				bool forceFullEncryption = !string.IsNullOrEmpty(container.EncryptionKeyGuid);
				Parallel.ForEach(container.Files, file =>
				{
					string pathForExtension = !string.IsNullOrEmpty(file.UfsPath) ? file.UfsPath! : (file.FilePath ?? string.Empty);
					PackagingFileFlags.Compute(
						pathForExtension,
						containerCompressed,
						rehydrateAssets,
						cryptoSettings,
						forceFullEncryption,
						fileExtensionsToSkipCompression,
						fileExtensionsToSkipEncryption,
						out bool compress, out bool encrypt, out bool rehydrate);
					file.Compress = compress;
					file.Encrypt = encrypt;
					file.Rehydrate = rehydrate;
				});
			}
		}

		/// <summary>Home chunk id + accumulated on-disk byte size for one package within a layout.</summary>
		private readonly record struct PackageAssignment(int HomeChunkId, long TotalSize);

		/// <summary>
		/// Logs how this (newly produced) layout differs from a <paramref name="reference"/> layout at the
		/// package→chunk level: the total number of differences (packages that changed chunk, plus new and
		/// removed packages), the per <c>from→to</c> asset-count and size breakdown, and a per-plugin
		/// (mount-point) breakdown of what moved and where. Intended for release-over-release comparison of
		/// two chunk_assignments.json snapshots.
		/// </summary>
		/// <param name="reference">The layout to compare against (e.g. the previous release).</param>
		/// <param name="logger">Destination for the diff report.</param>
		/// <param name="context">Optional tag (e.g. platform) included in the summary line.</param>
		public void LogDiffAgainst(ChunkAssignments reference, ILogger logger, string? context = null)
		{
			Dictionary<string, PackageAssignment> previous = BuildPackageAssignments(reference.ContainerChunks);
			Dictionary<string, PackageAssignment> updated  = BuildPackageAssignments(ContainerChunks);

			Dictionary<int, string> chunkNames = BuildChunkNameMap();
			string ChunkLabel(int id) => chunkNames.TryGetValue(id, out string? name) ? $"{id} ({name})" : id.ToString();

			int moved = 0, added = 0, removed = 0;
			long movedSize = 0;

			var moves = new Dictionary<(int From, int To), (int Count, long Size)>();
			var pluginMoves = new Dictionary<string, (int Count, long Size, Dictionary<(int From, int To), int> Transitions)>(StringComparer.OrdinalIgnoreCase);

			foreach (KeyValuePair<string, PackageAssignment> entry in updated)
			{
				if (!previous.TryGetValue(entry.Key, out PackageAssignment prior))
				{
					added++;
					continue;
				}
				if (prior.HomeChunkId == entry.Value.HomeChunkId)
				{
					continue;
				}

				moved++;
				movedSize += entry.Value.TotalSize;

				(int From, int To) transition = (prior.HomeChunkId, entry.Value.HomeChunkId);
				moves.TryGetValue(transition, out (int Count, long Size) aggregate);
				moves[transition] = (aggregate.Count + 1, aggregate.Size + entry.Value.TotalSize);

				string plugin = PackageGraph.ExtractMountPoint(entry.Key);
				if (!pluginMoves.TryGetValue(plugin, out (int Count, long Size, Dictionary<(int From, int To), int> Transitions) pluginInfo))
				{
					pluginInfo = (0, 0, new Dictionary<(int From, int To), int>());
				}
				pluginInfo.Transitions.TryGetValue(transition, out int transitionCount);
				pluginInfo.Transitions[transition] = transitionCount + 1;
				pluginMoves[plugin] = (pluginInfo.Count + 1, pluginInfo.Size + entry.Value.TotalSize, pluginInfo.Transitions);
			}

			foreach (string package in previous.Keys)
			{
				if (!updated.ContainsKey(package))
				{
					removed++;
				}
			}

			string suffix = string.IsNullOrEmpty(context) ? string.Empty : $" [{context}]";
			logger.LogInformation(
				"ChunkAssignments diff{Suffix}: {Total} differences — {Moved} assets changed chunk ({MovedMiB:F2} MiB), {Added} new assets, {Removed} removed assets.",
				suffix, moved + added + removed, moved, movedSize / (1024.0 * 1024.0), added, removed);

			if (moved == 0)
			{
				return;
			}

			logger.LogInformation("ChunkAssignments diff — asset moves by chunk (from -> to):");
			foreach (KeyValuePair<(int From, int To), (int Count, long Size)> move in moves.OrderByDescending(m => m.Value.Size))
			{
				logger.LogInformation(
					"  {From} -> {To}: {Count} assets, {MiB:F2} MiB.",
					ChunkLabel(move.Key.From), ChunkLabel(move.Key.To), move.Value.Count, move.Value.Size / (1024.0 * 1024.0));
			}

			logger.LogInformation("ChunkAssignments diff — plugins with moved assets:");
			foreach (KeyValuePair<string, (int Count, long Size, Dictionary<(int From, int To), int> Transitions)> plugin in pluginMoves.OrderByDescending(p => p.Value.Size))
			{
				string transitions = string.Join(", ",
					plugin.Value.Transitions.OrderByDescending(t => t.Value)
						.Select(t => $"{ChunkLabel(t.Key.From)}->{ChunkLabel(t.Key.To)} x{t.Value}"));
				logger.LogInformation(
					"  plugin '{Plugin}': {Count} assets moved ({MiB:F2} MiB) [{Transitions}].",
					plugin.Key, plugin.Value.Count, plugin.Value.Size / (1024.0 * 1024.0), transitions);
			}
		}

		/// <summary>
		/// Reduces containers to a package → <see cref="PackageAssignment"/> map: the home chunk (the lowest
		/// container id holding the package's non-bulk export entry) plus the summed size of every file
		/// (export + bulk) carrying that package name. On-demand bulk collapses onto its base chunk id (same
		/// <see cref="ContainerChunk.ContainerChunkId"/>). Non-package entries — names that do not begin with
		/// <c>/</c>, i.e. loose loc / asset-registry files — are ignored so the diff stays package-centric.
		/// </summary>
		private static Dictionary<string, PackageAssignment> BuildPackageAssignments(IEnumerable<ContainerChunk> containers)
		{
			var homeChunk = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
			var anyChunk  = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
			var size      = new Dictionary<string, long>(StringComparer.OrdinalIgnoreCase);

			foreach (ContainerChunk container in containers)
			{
				foreach (ContainerChunkFile file in container.Files)
				{
					string? packageName = file.PackageName;
					if (string.IsNullOrEmpty(packageName) || packageName[0] != '/')
					{
						continue;
					}

					int id = container.ContainerChunkId;
					bool isBulk = file.UfsPath != null && file.UfsPath.EndsWith(".ubulk", StringComparison.OrdinalIgnoreCase);
					if (!isBulk && (!homeChunk.TryGetValue(packageName, out int home) || id < home))
					{
						homeChunk[packageName] = id;
					}
					if (!anyChunk.TryGetValue(packageName, out int any) || id < any)
					{
						anyChunk[packageName] = id;
					}
					size.TryGetValue(packageName, out long accumulated);
					size[packageName] = accumulated + file.Size;
				}
			}

			var result = new Dictionary<string, PackageAssignment>(size.Count, StringComparer.OrdinalIgnoreCase);
			foreach (KeyValuePair<string, long> entry in size)
			{
				int chunk = homeChunk.TryGetValue(entry.Key, out int home) ? home : anyChunk[entry.Key];
				result[entry.Key] = new PackageAssignment(chunk, entry.Value);
			}
			return result;
		}

		/// <summary>
		/// Builds a chunk id → name map from this layout's containers, keeping only meaningful names (a name
		/// that differs from the default <c>pakchunk&lt;id&gt;</c>), used to label chunk ids in the diff.
		/// </summary>
		private Dictionary<int, string> BuildChunkNameMap()
		{
			var map = new Dictionary<int, string>();
			foreach (ContainerChunk container in ContainerChunks)
			{
				if (string.IsNullOrEmpty(container.Name) || map.ContainsKey(container.ContainerChunkId))
				{
					continue;
				}
				if (!string.Equals(container.Name, $"pakchunk{container.ContainerChunkId}", StringComparison.OrdinalIgnoreCase))
				{
					map[container.ContainerChunkId] = container.Name!;
				}
			}
			return map;
		}
	};

	public static class PackagingFileFlags
	{
		/// <summary>
		/// Picks the keychain that packaging uses: the override when one is set (a DLC build that carries its own module key),
		/// otherwise the one parsed from the project ini. The parse is skipped when the override is used. Both packaging paths
		/// select their keychain here, so they cannot diverge.
		/// </summary>
		public static EncryptionAndSigning.CryptoSettings ResolveKeychain(
			EncryptionAndSigning.CryptoSettings? overrideCryptoSettings,
			Func<EncryptionAndSigning.CryptoSettings> parseProjectCryptoSettings)
		{
			return overrideCryptoSettings ?? parseProjectCryptoSettings();
		}

		/// <summary>
		/// Returns true when <paramref name="value"/> matches any of the supplied wildcards using
		/// the same whole-string semantics as <c>FString::MatchesWildcard</c> ('*' = any run,
		/// '?' = any single char), case-insensitive. Shared by both packaging paths so the
		/// CompressedChunkWildcard / AllowPerChunkCompressionWildcard settings resolve identically.
		/// </summary>
		public static bool MatchesAnyWildcard(string value, IReadOnlyList<string>? wildcards)
		{
			if (wildcards == null)
			{
				return false;
			}
			foreach (string wildcard in wildcards)
			{
				if (string.IsNullOrEmpty(wildcard))
				{
					continue;
				}
				string pattern = "^" + System.Text.RegularExpressions.Regex.Escape(wildcard).Replace("\\*", ".*").Replace("\\?", ".") + "$";
				if (System.Text.RegularExpressions.Regex.IsMatch(value, pattern, System.Text.RegularExpressions.RegexOptions.IgnoreCase))
				{
					return true;
				}
			}
			return false;
		}

		public static void Compute(
			string path,
			bool compressed,
			bool rehydrateAssets,
			EncryptionAndSigning.CryptoSettings? cryptoSettings,
			bool forceFullEncryption,
			HashSet<string>? fileExtensionsToSkipCompression,
			HashSet<string>? fileExtensionsToSkipEncryption,
			out bool compress,
			out bool encrypt,
			out bool rehydrate)
		{
			string extension = Path.GetExtension(path ?? string.Empty);

			// Compression: on unless globally disabled, explicitly skipped by extension, or one of
			// the hardcoded already-compressed/streamed formats.
			bool skipCompression = fileExtensionsToSkipCompression != null && fileExtensionsToSkipCompression.Contains(extension);
			compress = compressed && !skipCompression
				&& !extension.Contains(".mp4")
				&& !extension.Contains("ushaderbytecode")
				&& !extension.Contains("upipelinecache");

			// Rehydrate virtualized package payloads (uasset/umap) when requested.
			rehydrate = rehydrateAssets && (extension.Contains(".uasset") || extension.Contains(".umap"));

			// Encryption: forced when the container/pak carries an encryption key, otherwise driven
			// by the crypto settings flags. Skipped entirely for extensions on the skip list.
			encrypt = false;
			bool skipEncryption = fileExtensionsToSkipEncryption != null && fileExtensionsToSkipEncryption.Contains(extension);
			if (cryptoSettings != null && !skipEncryption)
			{
				bool encryptFile = forceFullEncryption || cryptoSettings.EnablePakFullAssetEncryption;
				encryptFile = encryptFile || (cryptoSettings.EnablePakUAssetEncryption && extension.Contains(".uasset"));
				encryptFile = encryptFile || (cryptoSettings.EnablePakIniEncryption && extension.Contains(".ini"));
				encrypt = encryptFile;
			}
		}
	}
#nullable disable
}

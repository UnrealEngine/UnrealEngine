// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.IoStore;
using EpicGames.Serialization;
using Microsoft.Extensions.Logging;
using System;
using System.Buffers;
using System.Buffers.Binary;
using System.Collections.Generic;
using System.IO;
using System.Net.Http;
using System.Linq;
using System.Threading;
using System.Threading.Tasks;
using UnrealBuildTool;
using static AutomationScripts.Oplog.OplogChunkAssigner;

namespace AutomationScripts.Oplog
{
#nullable enable
	/// <summary>
	/// Used as the base class for all Oplog Entries and their metadata.
	/// Allows for custom game oplog entries or custom metadata on each package op.
	/// 
	/// 
	/// </summary>
	public abstract class OplogEntry
	{
		// The exact op key this OplogEntry (or per-package metadata) parses. A subclass must override EITHER
		// this OR StartsWithKey() (returning non-empty) to be a valid reader.
		public virtual string GetKey() => string.Empty;

		// A non-empty return marks this as a prefix-style entry: instead of an exact GetKey() match, the reader
		// parses every op whose key starts with the returned string.
		// Allows users to have multiple ops that all map to the same type of OplogEntry within one oplog.
		// This works because each complete key is unique.
		public virtual string StartsWithKey() => string.Empty;

		// the CbField read from the oplog. This allows subclass to process the data for their custom interpretation.
		public abstract bool ParseData(CbField entryField, string BaseOplogURL);

		public static CbObject DownloadAttachment(string BaseOplogURL, IoHash Hash)
		{
			CbObject returnObj = CbObject.Empty;
			if (OplogReader.HttpClient is null)
			{
				Log.Logger.LogError("OplogReader HTTP Client was null. Create an OplogReader first");
				return returnObj;
			}

			using (HttpRequestMessage request = new(HttpMethod.Get, $"{BaseOplogURL}/{Hash.ToUtf8String()}"))
			{
				// Request the compressed-buffer form explicitly so the served payload is deterministic
				// across Zen configurations (some default to compressed, some to decompressed CB).
				// DecodeAttachmentPayload decompresses it. Matches the C++ reader
				// (FZenStoreHttpClient::ReadOpLogUri requests EContentType::CompressedBinary).
				request.Headers.Add("Accept", "application/x-ue-comp");
				HttpResponseMessage response;
				try
				{
					response = OplogReader.HttpClient.Send(request);
				}
				catch (HttpRequestException ex)
				{
					throw new AutomationTool.AutomationException($"Failed to send op attachment request to Zen at {BaseOplogURL}: {ex.Message}");
				}

				if (!response.IsSuccessStatusCode)
				{
					throw new AutomationTool.AutomationException(
						$"Failed to read op from Zen at {BaseOplogURL} for attachment {Hash.ToUtf8String()}.\n" +
						$"HTTP {response.StatusCode}.\n" +
						"Ensure that cooking was successful.");
				}

				Task<byte[]> readTask = response.Content.ReadAsByteArrayAsync();
				readTask.Wait();
				byte[] raw = readTask.Result;
				returnObj = DecodeAttachmentPayload(raw);
			}
			return returnObj;
		}

		/// <summary>
		/// Turns the raw bytes of an op attachment into a <see cref="CbObject"/>. Zen serves op payloads as an
		/// Unreal CompressedBuffer (see <c>OplogWriter.BuildCbPackage</c>, which compresses via
		/// <c>CompressedBuffer.CompressContent</c>), so this mirrors the C++ reader
		/// (<c>FZenStoreHttpClient::ReadOpLogUri</c> / <c>FCompressedBuffer::FromCompressed</c>): decompress
		/// when the bytes carry the compressed-buffer magic, otherwise treat them as an already-raw CbObject.
		/// Without the decompress, <c>new CbObject(...)</c> parses the 64-byte compressed-buffer header as CB
		/// fields and every field lookup (e.g. "chunks") comes back empty.
		/// </summary>
		internal static CbObject DecodeAttachmentPayload(ReadOnlyMemory<byte> payload)
		{
			ReadOnlySpan<byte> span = payload.Span;
			if (span.Length >= sizeof(uint) &&
				BinaryPrimitives.ReadUInt32BigEndian(span) == CompressedBufferHeader.ExpectedMagic)
			{
				using var source = new MemoryStream(payload.ToArray(), writable: false);
				using var decompressed = new MemoryStream();
				CompressedBuffer.DecompressContentAsync(source, (ulong)payload.Length, decompressed).GetAwaiter().GetResult();
				return new CbObject(decompressed.ToArray());
			}
			return new CbObject(payload);
		}

		/// <summary>
		/// Async attachment download for the streaming pipeline: awaits the request/read so the
		/// calling thread returns to the pool while the round-trip is in flight
		/// The returned buffer is valid for <c>Length</c> bytes; when <c>Pooled</c> is
		/// true the caller MUST return it to <see cref="ArrayPool{T}.Shared"/> once the parsed
		/// data is no longer referenced.
		/// </summary>
		public static async Task<(byte[] Buffer, int Length, bool Pooled)> RentAttachmentBytesAsync(string BaseOplogURL, IoHash Hash, CancellationToken cancellationToken = default)
		{
			if (OplogReader.HttpClient is null)
			{
				Log.Logger.LogError("OplogReader HTTP Client was null. Create an OplogReader first");
				return (Array.Empty<byte>(), 0, false);
			}

			using HttpRequestMessage request = new(HttpMethod.Get, $"{BaseOplogURL}/{Hash.ToUtf8String()}");
			HttpResponseMessage response;
			try
			{
				response = await OplogReader.HttpClient.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, cancellationToken);
			}
			catch (HttpRequestException ex)
			{
				throw new AutomationTool.AutomationException($"Failed to send op attachment request to Zen at {BaseOplogURL}: {ex.Message}");
			}

			using (response)
			{
				if (!response.IsSuccessStatusCode)
				{
					throw new AutomationTool.AutomationException(
						$"Failed to read op from Zen at {BaseOplogURL} for attachment {Hash.ToUtf8String()}.\n" +
						$"HTTP {response.StatusCode}.\n" +
						"Ensure that cooking was successful.");
				}

				long? contentLength = response.Content.Headers.ContentLength;
				using Stream stream = await response.Content.ReadAsStreamAsync(cancellationToken);

				// Zen serves CAS payloads with a Content-Length, so we can size the buffer exactly
				// and read straight into it with no reallocation. Fall back to a non-pooled read
				// only when the length is unknown.
				if (contentLength is > 0 and <= int.MaxValue)
				{
					int size = (int)contentLength.Value;
					byte[] buffer = ArrayPool<byte>.Shared.Rent(size);
					await stream.ReadExactlyAsync(buffer.AsMemory(0, size), cancellationToken);
					return (buffer, size, true);
				}

				byte[] data = await response.Content.ReadAsByteArrayAsync(cancellationToken);
				return (data, data.Length, false);
			}
		}


		/// <summary>
		/// Creates a <see cref="OplogEntry"/> by reading the ini key
		/// <c>[/Script/UnrealEd.ProjectPackagingSettings] OplogEntry</c>
		/// <c>[/Script/UnrealEd.ProjectPackagingSettings] OplogPackageMetadata</c>
		/// from the supplied game config. 
		/// 
		/// OplogEntry defines the particular ops we'll attempt to read
		/// OplogPackageMetadata defines the additional metadata reader each <see cref="PackageOplogEntry"/> op will read.
		/// 
		/// All classes should be tagged to be a valid reader.
		/// [OplogEntry("MyCustomClass")]
		/// </summary>
		public static OplogEntry? CreateClass(string name)
		{
			if (s_registry == null)
			{
				s_registry = BuildRegistry([typeof(OplogEntry)]);
			}

			if (!s_registry!.TryGetValue(name, out Type? type) || type == null)
			{
				Log.Logger.LogInformation($"Unknown custom oplog package metadata '{name}'. " +
					"Ensure the class is tagged with [OplogEntry(\"{name}\")] " +
					"and is in a loaded script assembly.");
				return null;
			}

			OplogEntry? instance = (OplogEntry?)Activator.CreateInstance(type);
			if (instance == null)
			{
				throw new BuildException($"Could not instantiate custom OplogEntry '{name}'.");
			}

			return instance;
		}

		internal static Dictionary<string, Type>? s_registry;
	}

	/// <summary>
	/// One entry from an oplog op's <c>files</c> array. The same shape appears on
	/// package ops and the EndCook op (each file has an id, a chunkid hash, the
	/// server-side cooked path, and the client-side staged path).
	/// </summary>
	public sealed class OplogFileRecord
	{
		/// <summary>hash of the data.<c>id</c> field.</summary>
		public IoHash IoHash { get; init; }

		/// <summary>CbObjectId which is the IOStoreChunkId <c>id</c> field.</summary>
		public CbObjectId ChunkId { get; init; }

		/// <summary>The path from the <c>serverpath</c> field (cook-server relative).</summary>
		public string ServerPath { get; init; } = string.Empty;

		/// <summary>The path from the <c>clientpath</c> field (with <c>/{engine}/</c> and <c>/{project}/</c> placeholders).</summary>
		public string ClientPath { get; init; } = string.Empty;

		/// <summary>Read a single record from a <c>files</c> array element.</summary>
		public static OplogFileRecord ReadFrom(CbField fileField)
		{
			CbObject obj = fileField.AsObject();
			return new OplogFileRecord
			{
				IoHash     = obj.Find("data").AsHash(),
				ChunkId    = obj.Find("id").AsObjectId(),
				ServerPath = obj.Find("serverpath").AsString(),
				ClientPath = obj.Find("clientpath").AsString(),
			};
		}
	}

	public sealed class NullOplogEntry : OplogEntry
	{
		public List<CbObject> Files { get; private set; } = new List<CbObject>();

		public override string GetKey() { return string.Empty; }

		public override bool ParseData(CbField MetaField, string BaseOplogURL)
		{
			Log.Logger.LogError("Attempting to parse null oplog entry.");
			return false;
		}
	}

	/// <summary>
	/// Attribute used to register a <see cref="OplogEntryAttribute"/> subclass by name.
	/// </summary>
	[AttributeUsage(AttributeTargets.Class)]
	public sealed class OplogEntryAttribute : OplogAttribute
	{
		public OplogEntryAttribute(string name) : base(name)
		{
		}
	}

	/// <summary>
	/// Internal DTO representing a single parsed oplog entry before graph construction.
	/// One instance per package entry read from the Zen server oplog.
	/// </summary>
	[OplogEntry("PackageOplogEntry")]
	public sealed class PackageOplogEntry : OplogEntry
	{
		/// <summary>
		/// When true the package oplog entry will attempt to read an perform the additional download of  meta.cook.artifacts
		/// This will slow the reading of the entries as it adds an additional download per package entry.
		/// </summary>
		public static bool ReadRuntimeDependencies { get; set; } = false;

		public string PackageName { get; private set; } = string.Empty;

		/// <summary> FPackageId value — 64-bit hash of the package name.</summary>
		public ulong PackageId { get; private set; }

		/// <summary> EPackageStoreEntryFlags bits from the oplog.</summary>
		public uint Flags { get; private set; }

		/// <summary> Cooked filename from the oplog packagedata (e.g. "MyGame/Saved/Cooked/.../Foo.uasset"). Empty if absent.</summary>
		public string Filename { get; private set; } = string.Empty;

		/// <summary> Hard dependencies: FPackageId values from importedpackageids.</summary>
		public List<ulong> ImportedPackageIds { get; private set; } = new();

		/// <summary> Soft dependencies: FPackageId values from softpackagereferences.</summary>
		public List<ulong> SoftPackageReferences { get; private set; } = new();

		/// <summary> Optional segment imported package IDs. Additional hard dependencies </summary>
		public List<ulong> OptionalSegmentImportedPackageIds { get; private set; } = new();

		/// <summary> Runtime package dependencies taken from the cook.artifacts </summary>
		public List<string> RuntimeDependencies { get; private set; } = new();

		/// <summary> True if this entry has a cook.artifacts attachment whose download was deferred by ParseData. </summary>
		public bool HasPendingCookArtifacts { get; private set; }

		/// <summary> Attachment hash for the deferred cook.artifacts download. Valid only when HasPendingCookArtifacts. </summary>
		public IoHash PendingCookArtifactsHash { get; private set; }

		/// <summary>All files from the oplog packagedata array for this package (e.g. .uasset).</summary>
		public IReadOnlyList<PackageFileInfo> PackageFiles { get; private set; } = [];

		/// <summary>All files from the oplog bulkdata array for this package (e.g. .ubulk, .uptnl).</summary>
		public IReadOnlyList<PackageFileInfo> BulkDataFiles { get; private set; } = [];
		
		/// <summary>Metadata about each bulkdata payload in the package. </summary>
		public IReadOnlyList<BulkDataPayloadMetaData> BulkDataPayloadMetaData { get; private set; } = [];

		/// <summary>
		/// All files from the oplog top-level <c>files</c> array on this package entry.
		/// These are auxiliary files (fonts, shader caches, etc.) referenced by the package
		/// with id/serverpath/clientpath plus an IoHash chunkid in <c>data</c>.
		/// </summary>
		public IReadOnlyList<OplogFileRecord> Files { get; private set; } = [];

		/// <summary> Additional metadata which knows how to read the custom additional metadata keys that might be in each op. </summary>
		public Dictionary<System.Type, OplogEntry> AdditionalMetadata = new();

		public override string GetKey() { return PackageName; }

		public override bool ParseData(CbField entryField, string BaseOplogURL)
		{
			CbField storeEntry = entryField["packagestoreentry"];
			CbField packageData = entryField["packagedata"];

			CbObject pse = storeEntry.AsObject();
			PackageName = pse["packagename"].AsString();
			Flags = pse["flags"].AsUInt32();

			// Hard dependencies
			ImportedPackageIds.Capacity = pse["importedpackageids"].AsArray().Count;
			foreach (CbField idField in pse["importedpackageids"].AsArray())
			{
				ImportedPackageIds.Add(idField.AsUInt64());
			}

			// Soft references
			SoftPackageReferences.Capacity = pse["softpackagereferences"].AsArray().Count;
			foreach (CbField idField in pse["softpackagereferences"].AsArray())
			{
				SoftPackageReferences.Add(idField.AsUInt64());
			}

			// Optional segment deps
			OptionalSegmentImportedPackageIds.Capacity = pse["optionalsegmentimportedpackageids"].AsArray().Count;
			foreach (CbField idField in pse["optionalsegmentimportedpackageids"].AsArray())
			{
				OptionalSegmentImportedPackageIds.Add(idField.AsUInt64());
			}

			// packagedata — capture all files; set PackageId/Filename from the first entry for backward compat
			ulong id = 0;
			var packageFiles = new List<PackageFileInfo>();
			var bulkDataPayloadMetaData = new List<BulkDataPayloadMetaData>();

			foreach (var item in packageData.AsArray())
			{
				CbObject itemObj = item.AsObject();
				CbField pkgIdField = itemObj.Find("id");
				byte[] idBytes = pkgIdField.AsObjectId().ToByteArray();
				string fileId = Convert.ToHexString(idBytes).ToLowerInvariant();
				long size = (long)itemObj.Find("size").AsUInt64();
				CbField filenameField = itemObj.Find("filename");
				string filename = filenameField.HasValue() ? filenameField.AsString() : string.Empty;
				IoHash ioHash = itemObj.Find("data").AsHash();
				packageFiles.Add(new PackageFileInfo(fileId, size, filename, EPackageFileType.PackageData, ioHash, pkgIdField.AsObjectId()));
				if (packageFiles.Count == 1)
				{
					id = BinaryPrimitives.ReadUInt64LittleEndian(idBytes);
					Filename = filename;
				}

				foreach (CbObject payloadObj in itemObj["bulkdatapayloads"].AsArray().Select(p => p.AsObject()))
				{
					BulkDataPayloadMetaData metaData = new BulkDataPayloadMetaData(payloadObj);
					bulkDataPayloadMetaData.Add(metaData);
				}
			}

			PackageFiles = packageFiles;
			PackageId = id;
			BulkDataPayloadMetaData = bulkDataPayloadMetaData;

			// Runtime Deps — the cook.artifacts payload is an attachment that must be fetched
			// over HTTP. Rather than block this parse thread on that round-trip, record the
			// attachment hash and let the caller (OplogReader.ParseEntries) stream the download
			// asynchronously, then fill us in via ApplyCookArtifacts.
			if (ReadRuntimeDependencies)
			{
				CbField cookArtifactsField = entryField["meta.cook.artifacts"];
				if (cookArtifactsField.HasValue())
				{
					PendingCookArtifactsHash = cookArtifactsField.AsAttachment();
					HasPendingCookArtifacts = true;
				}
			}

			// read all potential metdata blobs
			foreach (KeyValuePair<string, OplogEntry> kvp in _keyToPackageOplogMeta)
			{
				CbField metaData = entryField[kvp.Key];
				if (metaData.HasValue())
				{
					OplogEntry? newOplogPackageMetadata = OplogEntry.CreateClass(kvp.Value.GetType().Name);
					if (newOplogPackageMetadata == null)
					{
						Log.Logger.LogWarning($"Failed to parse metadata for {kvp.Key}");
						continue;
					}
					if (newOplogPackageMetadata.ParseData(metaData, BaseOplogURL))
					{
						AdditionalMetadata.Add(kvp.Value.GetType(), newOplogPackageMetadata);
					}
				}
			}

			// bulkdata — capture all bulk files with their type
			var bulkFiles = new List<PackageFileInfo>();
			foreach (var item in entryField["bulkdata"].AsArray())
			{
				CbObject itemObj = item.AsObject();
				string fileId = Convert.ToHexString(itemObj.Find("id").AsObjectId().ToByteArray()).ToLowerInvariant();
				long size = (long)itemObj.Find("size").AsUInt64();
				CbField filenameField = itemObj.Find("filename");
				string filename = filenameField.HasValue() ? filenameField.AsString() : string.Empty;
				CbField typeField = itemObj.Find("type");
				EPackageFileType fileType = typeField.HasValue() && typeField.AsString() == "Optional"
					? EPackageFileType.BulkOptional
					: EPackageFileType.Bulk;
				IoHash ioHash = itemObj.Find("data").AsHash();
				bulkFiles.Add(new PackageFileInfo(fileId, size, filename, fileType, ioHash, itemObj.Find("id").AsObjectId()));
			}
			BulkDataFiles = bulkFiles;

			// files — auxiliary per-package files (id/data/serverpath/clientpath)
			CbField filesField = entryField["files"];
			if (filesField.HasValue())
			{
				var files = new List<OplogFileRecord>(filesField.AsArray().Count);
				foreach (CbField item in filesField.AsArray())
				{
					files.Add(OplogFileRecord.ReadFrom(item));
				}
				Files = files;
			}

			return true;
		}

		/// <summary>
		/// Completes the deferred cook.artifacts parse using the downloaded attachment payload.
		/// Counterpart to the deferral in <see cref="ParseData"/>; called by the streaming
		/// download pipeline in OplogReader.ParseEntries. Safe no-op for an empty payload.
		/// </summary>
		public void ApplyCookArtifacts(CbObject cookArtifacts)
		{
			if (cookArtifacts == CbObject.Empty)
			{
				return;
			}

			CbArray runtimeDeps = cookArtifacts["RuntimeDependencies"].AsArray();
			RuntimeDependencies.Capacity = runtimeDeps.Count;
			foreach (CbField pkg in runtimeDeps)
			{
				string pkgName = pkg.AsString();
				if (!string.IsNullOrEmpty(pkgName))
				{
					RuntimeDependencies.Add(pkgName);
				}
			}

			// IOStoreChunk ID can be resolved from the Key or obtained from the meta.cook.artifacts.
			if (PackageId == 0 && cookArtifacts["IoStoreChunkId"].HasValue())
			{
				byte[] idBytes = cookArtifacts["IoStoreChunkId"].AsObjectId().ToByteArray();
				PackageId = BinaryPrimitives.ReadUInt64LittleEndian(idBytes);
			}
		}

		static internal readonly Dictionary<string, OplogEntry> _keyToPackageOplogMeta = new Dictionary<string, OplogEntry>();
	}

	[OplogEntry("ReferencedSetOplogEntry")]
	public sealed class ReferencedSetOplogEntry : OplogEntry
	{
		public List<CbObject> Files { get; private set; } = new List<CbObject>();

		public override string GetKey() { return "ReferencedSet"; }

		public override bool ParseData(CbField entryField, string BaseOplogURL)
		{
			Files.Capacity = entryField["files"].AsArray().Count;
			foreach (CbField fileObj in entryField["files"].AsArray())
			{
				Files.Add(fileObj.AsObject());
			}
			return true;
		}
	}

	/// <summary>
	/// Reads the files of the EndCook key. FOplogKeyEndCook in the C++ OplogFormat module
	/// (Engine/Source/Developer/OplogFormat) documents the key's schema; change the two together.
	/// </summary>
	[OplogEntry("EndCookOplogEntry")]
	public sealed class EndCookOplogEntry : OplogEntry
	{
		public List<OplogFileRecord> Files { get; private set; } = new List<OplogFileRecord>();

		/// <summary>
		/// Base oplog URL this op was read from.
		/// retaining the URL lets a later consumer
		/// (e.g. the chunk assigner) fetch a loose file's raw bytes from the same Zen CAS
		/// </summary>
		public string BaseOplogURL { get; private set; } = string.Empty;

		public override string GetKey() { return "EndCook"; }

		public override bool ParseData(CbField entryField, string BaseOplogURL)
		{
			this.BaseOplogURL = BaseOplogURL;
			CbField filesField = entryField["files"];
			Files.Capacity = filesField.AsArray().Count;
			foreach (CbField fileObj in filesField.AsArray())
			{
				Files.Add(OplogFileRecord.ReadFrom(fileObj));
			}
			return true;
		}
	}

	/// <summary>
	/// Files a post-cook step asks staging to stage on top of what the cook staged, keyed <c>AdditionalFilesToStage</c>:
	/// <c>{ key, ufs: [ file ], nonufs: [ file ] }</c>. Each file has the shape of an EndCook <c>files</c> entry
	/// (<c>id</c>, <c>data</c>, <c>serverpath</c>, <c>clientpath</c>), with <c>data</c> a binary attachment of the file's
	/// bytes. The op is posted as a plain object rather than through <see cref="OplogWriter.AppendOp"/> so the attachments
	/// are referenced by the op itself, which keeps them alive in Zen and lets staging fetch them by hash like EndCook files.
	/// </summary>
	[OplogEntry("AdditionalFilesToStageOp")]
	public sealed class AdditionalFilesToStageOp : OplogEntry
	{
		public const string OpKey = "AdditionalFilesToStage";

		public List<OplogFileRecord> UFSFiles { get; private set; } = new List<OplogFileRecord>();

		public List<OplogFileRecord> NonUFSFiles { get; private set; } = new List<OplogFileRecord>();

		public override string GetKey() { return OpKey; }

		public override bool ParseData(CbField entryField, string BaseOplogURL)
		{
			UFSFiles = ReadFiles(entryField["ufs"]);
			NonUFSFiles = ReadFiles(entryField["nonufs"]);
			return true;
		}

		/// <summary>Serializes the op object (including its <c>key</c>) to post to an oplog's <c>/new</c> endpoint.</summary>
		public static CbObject CreateOp(IEnumerable<OplogFileRecord> ufsFiles, IEnumerable<OplogFileRecord> nonUfsFiles)
		{
			var writer = new CbWriter();
			writer.BeginObject();
			writer.WriteString("key", OpKey);
			WriteFiles(writer, "ufs", ufsFiles);
			WriteFiles(writer, "nonufs", nonUfsFiles);
			writer.EndObject();
			return writer.ToObject();
		}

		private static List<OplogFileRecord> ReadFiles(CbField filesField)
		{
			var files = new List<OplogFileRecord>(filesField.AsArray().Count);
			foreach (CbField fileField in filesField.AsArray())
			{
				files.Add(OplogFileRecord.ReadFrom(fileField));
			}
			return files;
		}

		private static void WriteFiles(CbWriter writer, string name, IEnumerable<OplogFileRecord> files)
		{
			writer.BeginArray(name, CbFieldType.Object);
			foreach (OplogFileRecord file in files)
			{
				writer.BeginObject();
				if (file.ChunkId != CbObjectId.Zero)
				{
					writer.WriteObjectId("id", file.ChunkId);
				}
				writer.WriteBinaryAttachment("data", file.IoHash);
				writer.WriteString("serverpath", file.ServerPath);
				writer.WriteString("clientpath", file.ClientPath);
				writer.EndObject();
			}
			writer.EndArray();
		}
	}

	[OplogEntry("CookStartupPackagesOp")]
	public class CookStartupPackagesOp : OplogEntry
	{
		public override string GetKey() { return "Cook.StartupPackages"; }

		public override bool ParseData(CbField entryField, string BaseOplogURL)
		{
			CbField attachmentData = entryField["value"];
			CbObject attachment = DownloadAttachment(BaseOplogURL, attachmentData.AsAttachment());
			if (attachment != CbObject.Empty)
			{
				StartupPackages = new HashSet<string>(capacity: attachment["StartupPackages"].AsArray().Count, StringComparer.OrdinalIgnoreCase);
				foreach (CbField pkg in attachment["StartupPackages"].AsArray())
				{
					string pkgName = pkg.AsString();
					if (!string.IsNullOrEmpty(pkgName))
					{
						StartupPackages.Add(pkgName);
					}
				}
				return true;
			}
			return false;
		}

		public HashSet<string> StartupPackages = new HashSet<string>();
	}
#nullable disable
}

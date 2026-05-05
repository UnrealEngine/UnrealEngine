// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System.Collections.Generic;
using System.Data;
using System.IO;
using System.Text.Json;

namespace AutomationScripts.Oplog
{
#nullable enable
	/// <summary>
	/// Writes the chunk assignment <see cref="DataTable"/> as a JSON file.
	/// <para>
	/// Output: <c>{outputDir}/chunk_assignments.json</c>.  The top-level value is an array of
	/// chunk objects.  Each object has a <c>pakchunk_name</c> string, an optional
	/// <c>encryption_key_guid</c> string, and a <c>files</c> array.  Every element in
	/// <c>files</c> is an object with <c>ufs_path</c> (string), <c>size</c> (bytes, integer),
	/// <c>compressed</c> (bool), <c>encrypted</c> (bool), and a <c>Segments</c> array
	/// (placeholder; schema reserved for future use).
	/// </para>
	/// <para>
	/// This file is consumed by <c>ReadChunkAssignmentJson</c> in
	/// <c>CopyBuildToStagingDirectory.Automation.cs</c>.
	/// </para>
	/// <example>
	/// <code>
	/// [
	///   {
	///     "pakchunk_name": "pakchunk0",
	///     "files": [
	///       {
	///         "ufs_path": "../../../Game/Content/Maps/World.umap",
	///         "size": 12345,
	///         "compressed": false,
	///         "encrypted": false,
	///         "Segments": [
	///           { "ChunkId": "0", "Offset": 0, "Size": 0 }
	///         ]
	///       }
	///     ]
	///   },
	///   {
	///     "pakchunk_name": "pakchunk1",
	///     "encryption_key_guid": "AABBCCDD...",
	///     "files": [
	///       {
	///         "ufs_path": "../../../Game/Content/Foo.uasset",
	///         "size": 67890,
	///         "compressed": false,
	///         "encrypted": false,
	///         "Segments": [
	///           { "ChunkId": "0", "Offset": 0, "Size": 0 }
	///         ]
	///       }
	///     ]
	///   }
	/// ]
	/// </code>
	/// </example>
	/// </summary>
	public sealed class ChunkAssignmentJsonWriter
	{
		/// <summary>
		/// Writes <paramref name="table"/> to <c>chunk_assignments.json</c> inside
		/// <paramref name="outputDir"/>.
		/// </summary>
		public void Write(DataTable table, string outputDir, string inRelativeCookDir)
		{
			Directory.CreateDirectory(outputDir);
			string jsonPath = Path.Combine(outputDir, "chunk_assignments.json");
			string relativeCookDir = inRelativeCookDir.Replace('/', '\\').TrimEnd('\\');

			// Group by numeric pakchunk ID so the output is sorted numerically.
			var chunks = new SortedDictionary<int, (string PakChunkName, string EncGuid, List<(string UfsPath, string CookedPath, long Size, bool Compressed, bool Encrypted)> Files)>();

			foreach (DataRow row in table.Rows)
			{
				int    pakChunkId   = (int)(row[ChunkAssignmentTable.ColPakChunkId] ?? 0);
				string pakChunkName = row[ChunkAssignmentTable.ColPakChunkName]?.ToString()       ?? "";
				string ufsPath      = row[ChunkAssignmentTable.ColFilename]?.ToString()           ?? "";
				long   size         = row[ChunkAssignmentTable.ColSize] is long l ? l : 0L;
				bool   compressed   = row[ChunkAssignmentTable.ColCompressed] is bool c && c;
				bool   encrypted    = row[ChunkAssignmentTable.ColEncrypted]  is bool e && e;
				string encGuid      = row[ChunkAssignmentTable.ColEncryptionKeyGuid]?.ToString()  ?? "";
				bool   isUncooked   = row[ChunkAssignmentTable.ColIsUncooked]  is bool u && u;

				if (!chunks.TryGetValue(pakChunkId, out var entry))
				{
					entry = (pakChunkName, encGuid, new List<(string, string, long, bool, bool)>());
					chunks[pakChunkId] = entry;
				}
				string cookedPath = isUncooked
					? ufsPath.Replace('/', '\\')
					: relativeCookDir + '\\' + ufsPath.Replace('/', '\\');
				entry.Files.Add((ufsPath, cookedPath, size, compressed, encrypted));
			}

			var options = new JsonWriterOptions { Indented = true };
			using var stream = new FileStream(jsonPath, FileMode.Create, FileAccess.Write, FileShare.None);
			using var writer = new Utf8JsonWriter(stream, options);

			writer.WriteStartArray();
			foreach (var (_, (pakChunkName, encGuid, files)) in chunks)
			{
				writer.WriteStartObject();
				writer.WriteString("pakchunk_name", pakChunkName);

				if (!string.IsNullOrEmpty(encGuid))
				{
					writer.WriteString("encryption_key_guid", encGuid);
				}

				writer.WritePropertyName("files");
				writer.WriteStartArray();
				foreach (var (ufsPath, cookedPath, size, compressed, encrypted) in files)
				{
					writer.WriteStartObject();
					writer.WriteString("ufs_path", ufsPath);
					writer.WriteString("cooked_path", cookedPath);
					writer.WriteNumber("size", size);
					writer.WriteBoolean("compressed", compressed);
					writer.WriteBoolean("encrypted", encrypted);

					writer.WritePropertyName("Segments");
					writer.WriteStartArray();
					writer.WriteStartObject();
					writer.WriteString("ChunkId", "0");
					writer.WriteNumber("Offset", 0);
					writer.WriteNumber("Size", 0);
					writer.WriteEndObject();
					writer.WriteEndArray();

					writer.WriteEndObject();
				}
				writer.WriteEndArray();

				writer.WriteEndObject();
			}
			writer.WriteEndArray();

			Log.Logger.LogInformation("ChunkAssignmentJsonWriter: wrote {Count} chunk(s) to {Path}", chunks.Count, jsonPath);
		}
	}
#nullable disable
}

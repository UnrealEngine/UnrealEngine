// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using EpicGames.Core;
using EpicGames.Serialization;
using Microsoft.Extensions.Logging;
using System;
using System.IO;
using System.Text.Json;

namespace AutomationScripts.Oplog
{
#nullable enable
	/// <summary>
	/// Writes the <see cref="ChunkAssignments"/> result both as a debug JSON file and as a
	/// Zen oplog op. The JSON path is a straight reflection-based serialization of the
	/// ContainerChunks list (full shape, every property emitted). The oplog op applies the
	/// "different or no IoChunkId" filtering rule so the on-wire payload only carries
	/// PackageName/FilePath when they can't be derived from the cook oplog by IoChunkId.
	/// </summary>
	public sealed class ChunkAssignmentJsonWriter
	{
		/// <summary>
		/// Writes <paramref name="assignments"/> to <c>chunk_assignments.json</c> inside
		/// <paramref name="outputDir"/>. Streams one <see cref="ContainerChunk"/> at a time
		/// straight to the file via <see cref="Utf8JsonWriter"/>
		/// </summary>
		public void Write(ChunkAssignments assignments, string outputDir)
		{
			Directory.CreateDirectory(outputDir);
			string chunkAssignmentJsonPath = Path.Combine(outputDir, "chunk_assignments.json");

			JsonSerializerOptions jsonOptions = new JsonSerializerOptions { WriteIndented = true };
			JsonWriterOptions writerOptions = new JsonWriterOptions { Indented = true };

			using (FileStream stream = File.Create(chunkAssignmentJsonPath))
			using (Utf8JsonWriter writer = new Utf8JsonWriter(stream, writerOptions))
			{
				writer.WriteStartArray();
				foreach (ContainerChunk chunk in assignments.ContainerChunks)
				{
					JsonSerializer.Serialize(writer, chunk, jsonOptions);
					// Flush after each chunk so the writer's internal buffer doesn't grow with
					// the whole document — peak memory stays ~one chunk regardless of total size.
					writer.Flush();
				}
				writer.WriteEndArray();
			}

			Log.Logger.LogInformation("Wrote chunk assignment JSON: {Path}", chunkAssignmentJsonPath);
		}

		/// <summary>
		/// Reads a <c>chunk_assignments.json</c> (the array produced by <see cref="Write"/>) back into a
		/// <see cref="ChunkAssignments"/>. Parsing is field-driven and lenient (case-insensitive property
		/// lookup, missing fields fall back to defaults) so it tolerates files written by other releases.
		/// <para>
		/// Per-file <see cref="ContainerChunkFile.ChunkId"/> and the bulk-data arrays are not reconstructed —
		/// this reader targets the package→chunk view used for diffing (<see cref="ChunkAssignments.LogDiffAgainst"/>),
		/// which keys on PackageName/UfsPath/Size, not the IO Store chunk id.
		/// </para>
		/// </summary>
		public ChunkAssignments Read(string chunkAssignmentJsonPath)
		{
			var assignments = new ChunkAssignments();

			using (FileStream stream = File.OpenRead(chunkAssignmentJsonPath))
			using (JsonDocument doc = JsonDocument.Parse(stream))
			{
				if (doc.RootElement.ValueKind != JsonValueKind.Array)
				{
					throw new InvalidDataException($"chunk_assignments.json '{chunkAssignmentJsonPath}' is not a JSON array.");
				}

				foreach (JsonElement chunkElement in doc.RootElement.EnumerateArray())
				{
					var chunk = new ContainerChunk
					{
						ContainerChunkId  = (int)GetLong(chunkElement, "ContainerChunkId"),
						Name              = GetString(chunkElement, "Name"),
						EncryptionKeyGuid = GetString(chunkElement, "EncryptionKeyGuid"),
						EncryptionMethod  = GetString(chunkElement, "EncryptionMethod"),
						Path              = GetString(chunkElement, "Path"),
						IsOnDemand        = GetBool(chunkElement, "IsOnDemand"),
						IsSigned          = GetBool(chunkElement, "IsSigned"),
						EncryptIndex      = GetBool(chunkElement, "EncryptIndex"),
						Compress          = GetBool(chunkElement, "Compress"),
					};

					if (TryGetProperty(chunkElement, "Files", out JsonElement files) && files.ValueKind == JsonValueKind.Array)
					{
						foreach (JsonElement fileElement in files.EnumerateArray())
						{
							chunk.Files.Add(new ContainerChunkFile
							{
								PackageName = GetString(fileElement, "PackageName"),
								FilePath    = GetString(fileElement, "FilePath"),
								UfsPath     = GetString(fileElement, "UfsPath"),
								Size        = GetLong(fileElement, "Size"),
								Compress    = GetBool(fileElement, "Compress", defaultValue: true),
								Encrypt     = GetBool(fileElement, "Encrypt"),
								Rehydrate   = GetBool(fileElement, "Rehydrate"),
							});
						}
					}

					assignments.ContainerChunks.Add(chunk);
				}
			}

			Log.Logger.LogInformation("Read chunk assignment JSON: {Path} ({Chunks} containers)",
				chunkAssignmentJsonPath, assignments.ContainerChunks.Count);
			return assignments;
		}

		private static bool TryGetProperty(JsonElement obj, string name, out JsonElement value)
		{
			if (obj.ValueKind == JsonValueKind.Object)
			{
				foreach (JsonProperty property in obj.EnumerateObject())
				{
					if (string.Equals(property.Name, name, StringComparison.OrdinalIgnoreCase))
					{
						value = property.Value;
						return true;
					}
				}
			}
			value = default;
			return false;
		}

		private static string? GetString(JsonElement obj, string name)
			=> TryGetProperty(obj, name, out JsonElement value) && value.ValueKind == JsonValueKind.String
				? value.GetString()
				: null;

		private static long GetLong(JsonElement obj, string name)
			=> TryGetProperty(obj, name, out JsonElement value) && value.ValueKind == JsonValueKind.Number && value.TryGetInt64(out long result)
				? result
				: 0;

		private static bool GetBool(JsonElement obj, string name, bool defaultValue = false)
		{
			if (TryGetProperty(obj, name, out JsonElement value))
			{
				if (value.ValueKind == JsonValueKind.True)  return true;
				if (value.ValueKind == JsonValueKind.False) return false;
			}
			return defaultValue;
		}

		/// <summary>
		/// Appends a single CbObject to the Zen oplog under <paramref name="opKey"/>. The op
		/// payload uses the same omission rules as the JSON output.
		/// </summary>
		public void WriteOp(ChunkAssignments assignments, OplogWriter oplogWriter, string opKey = AutomationTool.ProjectParams.DefaultChunkAssignmentOpKey)
		{
			var w = new CbWriter();
			w.BeginObject();
			w.BeginArray("chunks", CbFieldType.Object);
			foreach (ContainerChunk chunk in assignments.ContainerChunks)
			{
				chunk.WriteToCompactBinary(w);
			}
			w.EndArray();
			w.EndObject();

			CbObject payload = w.ToObject();
			oplogWriter.AppendOp(opKey, payload);
		}
	}
#nullable disable
}

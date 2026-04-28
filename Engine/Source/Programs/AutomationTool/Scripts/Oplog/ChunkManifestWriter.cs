// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using Microsoft.Extensions.Logging;
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;

namespace AutomationScripts.Oplog
{
	/// <summary>
	/// Writes chunk manifest files in the format consumed by <c>CreatePaksUsingChunkManifests</c>
	/// (same format as <c>FAssetRegistryGenerator::GenerateStreamingInstallManifest</c>).
	/// <para>
	/// Output:
	/// <list type="bullet">
	///   <item><c>pakchunkN.txt</c> — one cooked file path per line, workspace-root-relative,
	///         backslash-separated, with extension, alphabetically sorted.</item>
	///   <item><c>pakchunklist.txt</c> — one manifest filename per line (index of all chunks), sorted by chunk ID.</item>
	/// </list>
	/// </para>
	/// </summary>
	public sealed class ChunkManifestWriter
	{
		private readonly string _outputDir;
		private readonly string _relativeCookDir;

		/// <param name="outputDir">Directory where pakchunkN.txt and pakchunklist.txt are written.</param>
		/// <param name="relativeCookDir">Cook output root relative to the workspace root
		/// (e.g. "MyGame\Saved\Cooked\WindowsClient"). Prepended to every oplog filename.</param>
		public ChunkManifestWriter(string outputDir, string relativeCookDir)
		{
			_outputDir = outputDir;
			_relativeCookDir = relativeCookDir.Replace('/', '\\').TrimEnd('\\');
		}

		/// <summary>
		/// Writes the chunk manifests for the given assignment.
		/// </summary>
		/// <param name="chunkAssignment">List of chunk assignment entries, each with a ChunkId, Packages, and optional Parameters.</param>
		/// <param name="logger">Logger for progress output.</param>
		public void Write(IReadOnlyList<ChunkAssignmentEntry> chunkAssignment)
		{
			Directory.CreateDirectory(_outputDir);

			var chunkListEntries = new List<string>();

			foreach (var entry in chunkAssignment
				.OrderBy(e => int.TryParse(e.ChunkId, out int n) ? n : int.MaxValue)
				.ThenBy(e => e.ChunkId, StringComparer.OrdinalIgnoreCase))
			{
				string manifestName = $"pakchunk{entry.ChunkId}.txt";
				string manifestPath = Path.Combine(_outputDir, manifestName);

				using var writer = new StreamWriter(manifestPath, append: false, encoding: new UTF8Encoding(false));
				foreach (string file in entry.CookedPackages.OrderBy(f => f, StringComparer.OrdinalIgnoreCase))
				{
					writer.Write(_relativeCookDir + '\\' + file.Replace('/', '\\'));
					writer.Write("\r\n");
				}

				if (entry.UncookedFiles != null)
				{
					foreach (string file in entry.UncookedFiles.OrderBy(f => f, StringComparer.OrdinalIgnoreCase))
					{
						writer.Write(file.Replace('/', '\\'));
						writer.Write("\r\n");
					}
				}

				chunkListEntries.Add(string.IsNullOrEmpty(entry.Parameters)
					? manifestName
					: $"{manifestName} {entry.Parameters}");
				int uncookedCount = entry.UncookedFiles?.Count ?? 0;
				Log.Logger.LogInformation("Wrote {Count} files to {File}", entry.CookedPackages.Count + uncookedCount, manifestPath);
			}

			// Write pakchunklist.txt
			string chunkListPath = Path.Combine(_outputDir, "pakchunklist.txt");
			using var listWriter = new StreamWriter(chunkListPath, append: false, encoding: new UTF8Encoding(false));
			foreach (string entry in chunkListEntries)
			{
				listWriter.Write(entry);
				listWriter.Write("\r\n");
			}

			Log.Logger.LogInformation("Wrote pakchunklist.txt with {Count} chunks to {Dir}", chunkListEntries.Count, _outputDir);

			// Write pakchunklayers.txt: one line per chunk from 1..maxChunkId, each with layer 0.
			int maxChunkId = chunkAssignment
				.Select(e => int.TryParse(e.ChunkId, out int n) ? n : 0)
				.DefaultIfEmpty(0)
				.Max();

			if (maxChunkId > 0)
			{
				string chunkLayersPath = Path.Combine(_outputDir, "pakchunklayers.txt");
				using var layersWriter = new StreamWriter(chunkLayersPath, append: false, encoding: new UTF8Encoding(false));
				for (int i = 1; i <= maxChunkId; i++)
				{
					layersWriter.Write(i);
					layersWriter.Write('\t');
					layersWriter.Write('0');
					layersWriter.Write("\r\n");
				}
				Log.Logger.LogInformation("Wrote pakchunklayers.txt with {Count} entries to {Dir}", maxChunkId, _outputDir);
			}
		}
	}
}

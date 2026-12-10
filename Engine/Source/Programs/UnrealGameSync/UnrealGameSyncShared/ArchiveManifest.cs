// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync
{
	[DebuggerDisplay("{FileName}")]
	public class ArchiveManifestFile
	{
		public string FileName { get; }
		public long Length { get; }
		public DateTime LastWriteTimeUtc { get; }

		public ArchiveManifestFile(BinaryReader reader)
		{
			FileName = reader.ReadString();
			Length = reader.ReadInt64();
			LastWriteTimeUtc = new DateTime(reader.ReadInt64());
		}

		public ArchiveManifestFile(string fileName, long length, DateTime lastWriteTimeUtc)
		{
			FileName = fileName;
			Length = length;
			LastWriteTimeUtc = lastWriteTimeUtc;
		}

		public void Write(BinaryWriter writer)
		{
			writer.Write(FileName);
			writer.Write(Length);
			writer.Write(LastWriteTimeUtc.Ticks);
		}
	}

	public class ArchiveManifest
	{
		const int Signature = ((int)'U' << 24) | ((int)'A' << 16) | ((int)'M' << 8) | 1;

		public List<ArchiveManifestFile> Files { get; } = new List<ArchiveManifestFile>();

		public ArchiveManifest()
		{
		}

		public ArchiveManifest(FileStream inputStream)
		{
			using BinaryReader reader = new BinaryReader(inputStream, Encoding.UTF8, true);
			if (reader.ReadInt32() != Signature)
			{
				throw new Exception("Archive manifest signature does not match");
			}

			int numFiles = reader.ReadInt32();
			for (int idx = 0; idx < numFiles; idx++)
			{
				Files.Add(new ArchiveManifestFile(reader));
			}
		}

		public void Write(FileStream outputStream)
		{
			using BinaryWriter writer = new BinaryWriter(outputStream, Encoding.UTF8, true);
			writer.Write(Signature);
			writer.Write(Files.Count);
			foreach (ArchiveManifestFile file in Files)
			{
				file.Write(writer);
			}
		}
	}

	public static class ArchiveUtils
	{
		/// <summary>
		/// Extracts an archive. If a progress message is given, the progress shows it with a count of the files extracted so far.
		/// </summary>
		/// <returns>The number of files extracted, and their total size</returns>
		public static (int Files, long Bytes) ExtractFiles(FileReference archiveFileName, DirectoryReference baseDirectoryName, FileReference? manifestFileName, ProgressValue progress, ILogger logger, string? progressMessage = null)
		{
			DateTime timeStamp = DateTime.UtcNow;
			using (ZipArchive zip = new ZipArchive(File.OpenRead(archiveFileName.FullName)))
			{
				if (manifestFileName != null)
				{
					FileReference.Delete(manifestFileName);

					// Create the manifest
					ArchiveManifest manifest = new ArchiveManifest();
					foreach (ZipArchiveEntry entry in zip.Entries)
					{
						if (!entry.FullName.EndsWith("/", StringComparison.Ordinal) && !entry.FullName.EndsWith("\\", StringComparison.Ordinal))
						{
							manifest.Files.Add(new ArchiveManifestFile(entry.FullName, entry.Length, timeStamp));
						}
					}

					// Write it out to a temporary file, then move it into place
					FileReference tempManifestFileName = manifestFileName + ".tmp";
					using (FileStream outputStream = FileReference.Open(tempManifestFileName, FileMode.Create, FileAccess.Write))
					{
						manifest.Write(outputStream);
					}
					FileReference.Move(tempManifestFileName, manifestFileName);
				}

				// Extract all the files
				int entryIdx = 0;
				int extracted = 0;
				long extractedBytes = 0;
				int fileCount = zip.Entries.Count(x => !IsDirectoryEntry(x));
				foreach (ZipArchiveEntry entry in zip.Entries)
				{
					if (!entry.FullName.EndsWith("/", StringComparison.Ordinal) && !entry.FullName.EndsWith("\\", StringComparison.Ordinal))
					{
						FileReference fileName = FileReference.Combine(baseDirectoryName, entry.FullName);
						DirectoryReference.CreateDirectory(fileName.Directory);
						logger.LogInformation("Writing {FileName}", fileName);

						entry.ExtractToFile(fileName.FullName, true);
						FileReference.SetLastWriteTimeUtc(fileName, timeStamp);
						extracted++;
						extractedBytes += entry.Length;
					}
					float fraction = (float)++entryIdx / (float)zip.Entries.Count;
					if (progressMessage != null)
					{
						progress.Set($"{progressMessage} ({extracted:N0}/{fileCount:N0})", fraction);
					}
					else
					{
						progress.Set(fraction);
					}
				}
				EpicGames.Perforce.PerfTrace.Write("zip_extracted", ("files", extracted), ("bytes", extractedBytes), ("entries", zip.Entries.Count));
				return (extracted, extractedBytes);
			}
		}

		static bool IsDirectoryEntry(ZipArchiveEntry entry) => entry.FullName.EndsWith('/') || entry.FullName.EndsWith('\\');

		/// <summary>
		/// Removes the files a previous extraction wrote. If a progress message is given, the progress shows it with a count.
		/// </summary>
		/// <returns>The number of files removed</returns>
		public static int RemoveExtractedFiles(DirectoryReference baseDirectoryName, FileReference manifestFileName, ProgressValue progress, ILogger logWriter, string? progressMessage = null)
		{
			// Read the manifest in
			ArchiveManifest manifest;
			using (FileStream inputStream = FileReference.Open(manifestFileName, FileMode.Open, FileAccess.Read))
			{
				manifest = new ArchiveManifest(inputStream);
			}

			// Remove every file listed in the manifest so we have a clean environment to extract a new archive
			int removed = 0;
			for (int idx = 0; idx < manifest.Files.Count; idx++)
			{
				FileInfo file = FileReference.Combine(baseDirectoryName, manifest.Files[idx].FileName).ToFileInfo();
				if (file.Exists)
				{
					logWriter.LogInformation("Removing {FileName}", file.FullName);

					// ForceDeleteFile clears the read-only flag, retries transient sharing violations from AV scans,
					// and reports which process holds the file if it still can't be removed.
					FileUtils.ForceDeleteFile(file, usePosixFallback: true, logWriter);
					removed++;
				}
				float fraction = (float)(idx + 1) / (float)manifest.Files.Count;
				if (progressMessage != null)
				{
					progress.Set($"{progressMessage} ({idx + 1:N0}/{manifest.Files.Count:N0})", fraction);
				}
				else
				{
					progress.Set(fraction);
				}
			}
			EpicGames.Perforce.PerfTrace.Write("archive_removed", ("files", removed), ("manifest_files", manifest.Files.Count));
			return removed;
		}
	}
}

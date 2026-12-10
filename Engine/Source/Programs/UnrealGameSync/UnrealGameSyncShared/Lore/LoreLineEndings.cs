// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging;

namespace UnrealGameSync.Lore
{
	/// <summary>
	/// Line endings in Lore mode. The depot stores text with LF and the mirror has the depot's bytes, but a client with LineEnd local
	/// writes CRLF on Windows. So in Lore mode the client is set to LineEnd share (Perforce then writes LF, and converts CRLF to LF on
	/// submit), and the text files Perforce wrote are converted to LF in place, keeping their timestamps, before Lore compares them: Lore
	/// then finds them unchanged, so a takeover rewrites nothing and the next build recompiles nothing. Switching back to Perforce mode puts
	/// the client's own setting back and converts those files back to CRLF the same way, so Perforce mode is as it was. Batch files are
	/// never converted to LF, and the ones Lore writes are converted to CRLF: cmd.exe misreads labels in LF batch files.
	/// </summary>
	public static class LoreLineEndings
	{
		/// <summary>
		/// What the workspace's line endings were before Lore mode changed them
		/// </summary>
		sealed class StateFile
		{
			public int Version { get; set; } = 1;
			public string OriginalLineEnd { get; set; } = String.Empty;
		}

		const string StateFileName = "lore-line-endings.json";
		const string ConvertedFileName = "lore-line-endings-crlf.txt.gz";
		const string AlwaysWritableFileName = "lore-line-endings-crlf-w.txt.gz";
		const string StoredCrlfFileName = "lore-line-endings-crlf-stored.txt.gz";
	const string RestoreStartedFileName = "lore-line-endings-restore-started.txt";
	const string TakeoverStoredFileName = "lore-line-endings-crlf-takeover-stored.txt.gz";
		const string CheckedFileName = "lore-line-endings-checked.txt";
		const string CrlfBatchFileName = "lore-crlf-batch.txt";
		const string CrlfBatchSweptFileName = "lore-crlf-batch-swept.txt";
		const string TempSuffix = ".ugs-lineend.tmp";
		const int Threads = 16;

		/// <summary>
		/// Files larger than this aren't read to convert (each is read in full, and converted in memory). Lore rewrites a file left
		/// unconverted, as it did before.
		/// </summary>
		public const long MaxConvertSize = 1024L * 1024 * 1024;

		/// <summary>
		/// Files larger than this are converted one at a time, after the others (16 at a time): a large game workspace can have text files of
		/// 70-270 MB (data exports, test meshes), and converting several at once would hold several copies of them in memory
		/// </summary>
		public const long LargeFileSize = 64L * 1024 * 1024;

		/// <summary>
		/// Files up to this size are rewritten in place (with a journal of the original); larger ones are written to a temp file renamed over
		/// them. Measured on a network disk and a local NVMe drive: in place is up to 2x faster for small files, about even at 256 KB, and
		/// slower above it (the journal writes the whole file a second time). Most text files in a workspace are around 10 KB.
		/// </summary>
		public const long InPlaceMaxSize = 256L * 1024;

		/// <summary>
		/// How much of a file is read first to tell binary content (a NUL byte) from text before reading it in full
		/// </summary>
		const int SniffSize = 8192;

		/// <summary>
		/// Extensions of binary files, skipped without opening them (most of a game workspace's bytes). Not .obj, which text Wavefront meshes
		/// use as well as compiler output (a large game workspace can have about 0.5 GB of them with CRLF from Perforce), so its files are told
		/// apart by their content. A few text files of other listed types (ASCII .fbx, COPYING.LIB) are left for Lore to rewrite: about 10 MB.
		/// </summary>
		static readonly HashSet<string> s_binaryExtensions = new HashSet<string>(StringComparer.OrdinalIgnoreCase)
		{
			".uasset", ".umap", ".ubulk", ".uexp", ".uptnl", ".upk", ".pak", ".utoc", ".ucas", ".ushaderbytecode",
			".dll", ".exe", ".pdb", ".lib", ".so", ".dylib", ".a", ".exp", ".node",
			".png", ".jpg", ".jpeg", ".tga", ".bmp", ".psd", ".exr", ".hdr", ".dds", ".tif", ".tiff", ".ico", ".icns", ".gif", ".webp",
			".wav", ".ogg", ".mp3", ".mp4", ".mov", ".bik", ".bk2", ".bnk", ".wem", ".fbx", ".abc", ".glb",
			".zip", ".7z", ".gz", ".tgz", ".bin", ".ttf", ".otf", ".pfx", ".cer", ".jar", ".nupkg",
		};

		/// <summary>
		/// Whether a client with this LineEnd setting writes text files with CRLF on this machine
		/// </summary>
		public static bool WritesCrlf(ClientLineEndings lineEnd) => lineEnd == ClientLineEndings.Windows || ((lineEnd == ClientLineEndings.Local || lineEnd == ClientLineEndings.Unspecified) && OperatingSystem.IsWindows());

		/// <summary>
		/// Whether a file is a batch file, which keeps CRLF: cmd.exe reads batch files in 512-byte blocks, and with LF line endings it
		/// misses or misplaces labels that straddle a block boundary (Build.bat hangs)
		/// </summary>
		public static bool IsBatchFile(string path) => path.EndsWith(".bat", StringComparison.OrdinalIgnoreCase) || path.EndsWith(".cmd", StringComparison.OrdinalIgnoreCase);

		/// <summary>
		/// Of the given batch files (workspace-relative) that Lore reports modified, the ones that differ from the revision only by the CRLF
		/// line endings they keep. A file Lore can't write out counts as different.
		/// </summary>
		public static async Task<HashSet<string>> GetCrlfOnlyBatchFilesAsync(LoreCli workspace, DirectoryReference root, IEnumerable<string> relativePaths, string revision, CancellationToken cancellationToken)
		{
			HashSet<string> crlfOnly = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (string path in relativePaths.Where(IsBatchFile))
			{
				byte[]? converted = TryConvertCrlfToLf(await FileReference.ReadAllBytesAsync(FileReference.Combine(root, path), cancellationToken));
				if (converted == null)
				{
					continue;
				}
				// A new file each time, outside the workspace (Lore 0.10.0 failed with "invalid path" writing over the previous one in .ugs)
				FileReference tempFile = new FileReference(Path.Combine(Path.GetTempPath(), $"ugs-lore-batch-{Guid.NewGuid():N}.tmp"));
				try
				{
					await workspace.WriteFileAsync(path, revision, tempFile, cancellationToken);
					byte[] expected = await FileReference.ReadAllBytesAsync(tempFile, cancellationToken);
					if (converted.AsSpan().SequenceEqual(expected))
					{
						crlfOnly.Add(path);
					}
				}
				catch (LoreException)
				{
				}
				finally
				{
					FileUtils.ForceDeleteFile(tempFile);
				}
			}
			return crlfOnly;
		}

		/// <summary>
		/// Converts the batch files among the given workspace-relative paths that have LF line endings (as Lore and Perforce on share write
		/// them) to CRLF, keeping their timestamps and attributes, and records their size and timestamp: Lore finds them modified, and
		/// <see cref="GetUnchangedCrlfBatchFiles"/> tells them apart for as long as neither changes. Only for files with the workspace's
		/// revision's content.
		/// </summary>
		public static int ConvertBatchFilesToCrlf(DirectoryReference root, IEnumerable<string> relativePaths, ILogger logger, CancellationToken cancellationToken)
		{
			List<string> candidates = relativePaths.Where(IsBatchFile).Distinct(StringComparer.OrdinalIgnoreCase).Select(x => FileReference.Combine(root, x).FullName).Where(File.Exists).ToList();
			if (candidates.Count == 0)
			{
				return 0;
			}
			DirectoryReference dataFolder = ProjectInfo.GetDataFolder(root);
			List<string> converted = ConvertFiles(candidates, TryConvertLfToCrlf, "Converting batch files to CRLF line endings", null, logger, cancellationToken, dataFolder);
			if (converted.Count > 0)
			{
				string rootPrefix = root.FullName.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
				Dictionary<string, (long Length, long Ticks)> record = ReadCrlfBatchRecord(dataFolder);
				foreach (string file in converted)
				{
					FileInfo info = new FileInfo(file);
					record[file.Substring(rootPrefix.Length).Replace(Path.DirectorySeparatorChar, '/')] = (info.Length, info.LastWriteTimeUtc.Ticks);
				}
				FileReference recordFile = FileReference.Combine(dataFolder, CrlfBatchFileName);
				FileReference temp = new FileReference(recordFile.FullName + ".tmp");
				try
				{
					DirectoryReference.CreateDirectory(dataFolder);
					FileReference.WriteAllLines(temp, record.OrderBy(x => x.Key, StringComparer.OrdinalIgnoreCase).Select(x => $"{x.Key}\t{x.Value.Length}\t{x.Value.Ticks}"));
					FileReference.Move(temp, recordFile, true);
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
					// Unrecorded, they look changed to the next check, which puts them back (LF) and converts them again
					logger.LogWarning("Couldn't record the batch files converted to CRLF ({Message}).", ex.Message);
				}
			}
			return converted.Count;
		}

		/// <summary>
		/// Of the given workspace-relative paths, the batch files <see cref="ConvertBatchFilesToCrlf"/> converted that still have the size and
		/// timestamp it left: they differ from the revision only by their CRLF line endings
		/// </summary>
		public static HashSet<string> GetUnchangedCrlfBatchFiles(DirectoryReference root, IEnumerable<string> relativePaths)
		{
			HashSet<string> unchanged = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			List<string> batchFiles = relativePaths.Where(IsBatchFile).ToList();
			if (batchFiles.Count == 0)
			{
				return unchanged;
			}
			Dictionary<string, (long Length, long Ticks)> record = ReadCrlfBatchRecord(ProjectInfo.GetDataFolder(root));
			foreach (string path in batchFiles)
			{
				FileInfo info = new FileInfo(FileReference.Combine(root, path).FullName);
				if (record.TryGetValue(path, out (long Length, long Ticks) entry) && info.Exists && info.Length == entry.Length && info.LastWriteTimeUtc.Ticks == entry.Ticks)
				{
					unchanged.Add(path);
				}
			}
			return unchanged;
		}

		/// <summary>
		/// The batch files to reset before a sync that Lore refused for local changes: those it named that <see cref="GetUnchangedCrlfBatchFiles"/>
		/// takes for UGS's own CRLF conversion, and those of the sync's planned files that are the same. Lore names a few files per round and the
		/// rounds are limited, so a sync that rewrites many converted batch files would run out of rounds if only the named ones were reset.
		/// </summary>
		/// <param name="root">Root of the workspace</param>
		/// <param name="namedPaths">The files Lore named</param>
		/// <param name="plannedPaths">The files the sync changes</param>
		/// <param name="keepPaths">Planned files to leave out (open in Perforce, or kept aside as the user's)</param>
		public static HashSet<string> GetBatchFilesToReset(DirectoryReference root, IEnumerable<string> namedPaths, IEnumerable<string> plannedPaths, ISet<string> keepPaths)
		{
			HashSet<string> reset = GetUnchangedCrlfBatchFiles(root, namedPaths);
			reset.UnionWith(GetUnchangedCrlfBatchFiles(root, plannedPaths.Where(x => !keepPaths.Contains(x))));
			return reset;
		}

		/// <summary>
		/// The workspace-relative paths of the batch files <see cref="ConvertBatchFilesToCrlf"/> recorded
		/// </summary>
		public static List<string> GetRecordedCrlfBatchFiles(DirectoryReference root) => ReadCrlfBatchRecord(ProjectInfo.GetDataFolder(root)).Keys.ToList();

		/// <summary>
		/// Recorded batch files that changed since, are read-only (not checked out) and have LF line endings: eg. P4V's revert on share
		/// rewrote them
		/// </summary>
		public static List<string> GetRewrittenLfBatchFiles(DirectoryReference root)
		{
			List<string> rewritten = new List<string>();
			foreach ((string path, (long Length, long Ticks) entry) in ReadCrlfBatchRecord(ProjectInfo.GetDataFolder(root)))
			{
				FileInfo info = new FileInfo(FileReference.Combine(root, path).FullName);
				if (!info.Exists || !info.IsReadOnly || (info.Length == entry.Length && info.LastWriteTimeUtc.Ticks == entry.Ticks))
				{
					continue;
				}
				try
				{
					if (TryConvertLfToCrlf(File.ReadAllBytes(info.FullName)) != null)
					{
						rewritten.Add(path);
					}
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
					// Still being written: the next check sees it
				}
			}
			return rewritten;
		}

		/// <summary>
		/// The batch files <see cref="GetRewrittenLfBatchFiles"/> finds that have the Lore instance's content (as Lore confirms: not ones
		/// Perforce wrote at another revision), which <see cref="ConvertBatchFilesToCrlf"/> can convert back
		/// </summary>
		public static async Task<List<string>> GetRestorableBatchFilesAsync(DirectoryReference root, ILogger logger, CancellationToken cancellationToken)
		{
			List<string> rewritten = GetRewrittenLfBatchFiles(root);
			FileReference? executable = LoreCli.FindExecutable();
			if (rewritten.Count == 0 || executable == null)
			{
				return new List<string>();
			}
			LoreCli workspace = new LoreCli(executable, root, logger);
			string revision = (await workspace.GetStateAsync(cancellationToken)).Revision;
			HashSet<string> unmodified = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			foreach (IReadOnlyList<string> batch in LorePerforceSync.SplitIntoBatches(rewritten, LoreCheck.BatchSize))
			{
				unmodified.UnionWith(await workspace.GetUnmodifiedPathsAsync(batch, revision, cancellationToken));
			}
			return rewritten.Where(unmodified.Contains).ToList();
		}

		/// <summary>
		/// Converts the batch files <see cref="GetRestorableBatchFilesAsync"/> finds back to CRLF. Returns the number converted.
		/// </summary>
		public static async Task<int> RestoreRewrittenBatchFilesAsync(DirectoryReference root, ILogger logger, CancellationToken cancellationToken)
		{
			List<string> restorable = await GetRestorableBatchFilesAsync(root, logger, cancellationToken);
			return ConvertBatchFilesToCrlf(root, restorable, logger, cancellationToken);
		}

		/// <summary>
		/// Forgets the batch files converted to CRLF, for a new Lore instance
		/// </summary>
		public static void ForgetCrlfBatchFiles(DirectoryReference root)
		{
			FileUtils.ForceDeleteFile(FileReference.Combine(ProjectInfo.GetDataFolder(root), CrlfBatchFileName));
			FileUtils.ForceDeleteFile(FileReference.Combine(ProjectInfo.GetDataFolder(root), CrlfBatchSweptFileName));
		}

		/// <summary>
		/// Whether every batch file in the workspace was converted once (a takeover, or the first sync of a workspace taken over by a build
		/// from before batch files were converted)
		/// </summary>
		public static bool AllBatchFilesConverted(DirectoryReference root) => FileReference.Exists(FileReference.Combine(ProjectInfo.GetDataFolder(root), CrlfBatchSweptFileName));

		/// <summary>
		/// Notes that every batch file in the workspace was converted once
		/// </summary>
		public static void NoteAllBatchFilesConverted(DirectoryReference root)
		{
			FileReference file = FileReference.Combine(ProjectInfo.GetDataFolder(root), CrlfBatchSweptFileName);
			DirectoryReference.CreateDirectory(file.Directory);
			FileReference.WriteAllText(file, $"Batch files converted to CRLF {DateTime.UtcNow:O}");
		}

		static Dictionary<string, (long Length, long Ticks)> ReadCrlfBatchRecord(DirectoryReference dataFolder)
		{
			Dictionary<string, (long Length, long Ticks)> record = new Dictionary<string, (long Length, long Ticks)>(StringComparer.OrdinalIgnoreCase);
			FileReference file = FileReference.Combine(dataFolder, CrlfBatchFileName);
			if (FileReference.Exists(file))
			{
				foreach (string line in FileReference.ReadAllLines(file))
				{
					string[] fields = line.Split('\t');
					if (fields.Length == 3 && Int64.TryParse(fields[1], out long length) && Int64.TryParse(fields[2], out long ticks))
					{
						record[fields[0]] = (length, ticks);
					}
				}
			}
			return record;
		}

		/// <summary>
		/// The content with CRLF line endings converted to LF, or null if it isn't text with CRLF line endings throughout: files with NUL
		/// bytes (binary) other than UTF-16LE with a byte order mark, files without CRLF, and files with a lone LF are left alone
		/// </summary>
		public static byte[]? TryConvertCrlfToLf(byte[] data)
		{
			if (IsUtf16Le(data))
			{
				return ConvertUtf16(data, toCrlf: false);
			}
			if (Array.IndexOf(data, (byte)0) >= 0)
			{
				return null;
			}
			int crlf = 0;
			for (int idx = 0; idx < data.Length; idx++)
			{
				if (data[idx] == '\n')
				{
					if (idx == 0 || data[idx - 1] != '\r')
					{
						return null;
					}
					crlf++;
				}
			}
			if (crlf == 0)
			{
				return null;
			}
			byte[] result = new byte[data.Length - crlf];
			int outIdx = 0;
			for (int idx = 0; idx < data.Length; idx++)
			{
				if (data[idx] == '\r' && idx + 1 < data.Length && data[idx + 1] == '\n')
				{
					continue;
				}
				result[outIdx++] = data[idx];
			}
			return result;
		}

		/// <summary>
		/// The content with LF line endings converted to CRLF, or null if it isn't text with LF line endings throughout: files with NUL
		/// bytes (binary) other than UTF-16LE with a byte order mark, files without LF, and files with any CR are left alone
		/// </summary>
		public static byte[]? TryConvertLfToCrlf(byte[] data)
		{
			if (IsUtf16Le(data))
			{
				return ConvertUtf16(data, toCrlf: true);
			}
			if (Array.IndexOf(data, (byte)0) >= 0 || Array.IndexOf(data, (byte)'\r') >= 0)
			{
				return null;
			}
			int lf = data.Count(x => x == '\n');
			if (lf == 0)
			{
				return null;
			}
			byte[] result = new byte[data.Length + lf];
			int outIdx = 0;
			foreach (byte value in data)
			{
				if (value == '\n')
				{
					result[outIdx++] = (byte)'\r';
				}
				result[outIdx++] = value;
			}
			return result;
		}

		/// <summary>
		/// The content as a client with CRLF line endings has Perforce write it: every LF preceded by CR, including the LFs of CRLF line
		/// endings stored in the depot (Perforce writes those as CR CR LF). Null for files with NUL bytes, UTF-16 files and files without LF.
		/// </summary>
		public static byte[]? TryConvertEveryLfToCrlf(byte[] data)
		{
			if (IsUtf16Le(data) || Array.IndexOf(data, (byte)0) >= 0)
			{
				return null;
			}
			int lf = data.Count(x => x == '\n');
			if (lf == 0)
			{
				return null;
			}
			byte[] result = new byte[data.Length + lf];
			int outIdx = 0;
			foreach (byte value in data)
			{
				if (value == '\n')
				{
					result[outIdx++] = (byte)'\r';
				}
				result[outIdx++] = value;
			}
			return result;
		}

		static bool IsUtf16Le(byte[] data) => data.Length >= 2 && data[0] == 0xFF && data[1] == 0xFE && (data.Length % 2) == 0;

		static byte[]? ConvertUtf16(byte[] data, bool toCrlf)
		{
			// Code units after the byte order mark; CR is 0x000D, LF 0x000A
			List<byte> result = new List<byte>(data.Length + 64) { data[0], data[1] };
			bool changed = false;
			for (int idx = 2; idx < data.Length; idx += 2)
			{
				bool isLf = data[idx] == '\n' && data[idx + 1] == 0;
				bool isCr = data[idx] == '\r' && data[idx + 1] == 0;
				bool prevCr = idx >= 4 && data[idx - 2] == '\r' && data[idx - 1] == 0;
				bool nextLf = idx + 3 < data.Length && data[idx + 2] == '\n' && data[idx + 3] == 0;
				if (toCrlf)
				{
					if (isCr)
					{
						return null;
					}
					if (isLf)
					{
						result.Add((byte)'\r');
						result.Add(0);
						changed = true;
					}
				}
				else
				{
					if (isLf && !prevCr)
					{
						return null;
					}
					if (isCr && nextLf)
					{
						changed = true;
						continue;
					}
				}
				result.Add(data[idx]);
				result.Add(data[idx + 1]);
			}
			return changed ? result.ToArray() : null;
		}

		/// <summary>
		/// Converts one file in place with <paramref name="convert"/>, keeping its modification time and attributes (read-only stays
		/// read-only). The new content goes to a temporary file next to it, which is then renamed over it, so the file is either converted or
		/// untouched. Returns whether the file was converted.
		/// </summary>
		public static bool ConvertFile(FileReference file, Func<byte[], byte[]?> convert)
		{
			FileInfo info = file.ToFileInfo();
			if (!MightBeText(info))
			{
				return false;
			}
			byte[]? converted = convert(File.ReadAllBytes(info.FullName));
			if (converted == null)
			{
				return false;
			}
			DateTime lastWriteTimeUtc = info.LastWriteTimeUtc;
			FileAttributes attributes = info.Attributes;
			string temp = info.FullName + TempSuffix;
			File.WriteAllBytes(temp, converted);
			File.SetLastWriteTimeUtc(temp, lastWriteTimeUtc);
			File.SetAttributes(temp, attributes);
			if ((attributes & FileAttributes.ReadOnly) != 0)
			{
				File.SetAttributes(info.FullName, attributes & ~FileAttributes.ReadOnly);
			}
			File.Move(temp, info.FullName, true);
			return true;
		}

		const string JournalFolderName = "lore-line-endings-journal";

		/// <summary>
		/// Converts one file like <see cref="ConvertFile"/>, but rewrites it in place, which costs far fewer file operations than a new file
		/// renamed over it (2-3x faster on a network disk). The original content, timestamp and attributes go to <paramref name="journal"/>
		/// first, and the journal is emptied once the file is done, so <see cref="RecoverInterruptedConversions"/> can put a file back that
		/// a killed process left half written.
		/// </summary>
		public static bool ConvertFileInPlace(FileReference file, Func<byte[], byte[]?> convert, FileStream journal)
		{
			FileInfo info = file.ToFileInfo();
			byte[]? original = ReadIfText(info);
			byte[]? converted = (original == null) ? null : convert(original);
			if (original == null || converted == null)
			{
				return false;
			}
			DateTime lastWriteTimeUtc = info.LastWriteTimeUtc;
			FileAttributes attributes = info.Attributes;

			// Opened before the journal is written: a file another program holds open fails here, untouched, with nothing to put back
			using (FileStream stream = OpenForRewrite(info.FullName, attributes))
			{
				WriteJournal(journal, info.FullName, lastWriteTimeUtc, attributes, original);
				stream.Write(converted.AsSpan(0, converted.Length / 2));
				stream.Flush();
				LoreSync.FaultPoint("line_endings_mid_write");
				stream.Write(converted.AsSpan(converted.Length / 2));
				stream.SetLength(converted.Length);
			}
			File.SetLastWriteTimeUtc(info.FullName, lastWriteTimeUtc);
			File.SetAttributes(info.FullName, attributes);
			ClearJournal(journal);
			return true;
		}

		static FileStream OpenForRewrite(string path, FileAttributes attributes)
		{
			bool readOnly = (attributes & FileAttributes.ReadOnly) != 0;
			if (readOnly)
			{
				File.SetAttributes(path, attributes & ~FileAttributes.ReadOnly);
			}
			try
			{
				return new FileStream(path, FileMode.Open, FileAccess.Write, FileShare.Read);
			}
			catch
			{
				if (readOnly)
				{
					File.SetAttributes(path, attributes);
				}
				throw;
			}
		}

		static void WriteInPlace(string path, byte[] data, DateTime lastWriteTimeUtc, FileAttributes attributes)
		{
			using (FileStream stream = OpenForRewrite(path, attributes))
			{
				stream.Write(data);
				stream.SetLength(data.Length);
			}
			File.SetLastWriteTimeUtc(path, lastWriteTimeUtc);
			File.SetAttributes(path, attributes);
		}

		// A journal is a 4-byte length (0: empty) followed by the record: path, last write time, attributes, original content. The length is
		// written after the record, so a process killed while writing it leaves the journal empty. The file's size never shrinks: truncating
		// it for every file cost half of what rewriting in place saves.
		static void WriteJournal(FileStream journal, string path, DateTime lastWriteTimeUtc, FileAttributes attributes, byte[] original)
		{
			journal.Position = 4;
			using (BinaryWriter writer = new BinaryWriter(journal, Encoding.UTF8, leaveOpen: true))
			{
				writer.Write(path);
				writer.Write(lastWriteTimeUtc.Ticks);
				writer.Write((int)attributes);
				writer.Write(original.Length);
				writer.Write(original);
			}
			int length = (int)(journal.Position - 4);
			journal.Flush();
			journal.Position = 0;
			journal.Write(BitConverter.GetBytes(length));
			journal.Flush();
		}

		static void ClearJournal(FileStream journal)
		{
			journal.Position = 0;
			journal.Write(BitConverter.GetBytes(0));
			journal.Flush();
		}

		static byte[]? ReadJournalRecord(byte[] journal)
		{
			int length = (journal.Length >= 4) ? BitConverter.ToInt32(journal, 0) : 0;
			return (length > 0 && journal.Length >= 4 + length) ? journal.AsSpan(4, length).ToArray() : null;
		}

		static bool IsJournalPending(FileStream journal)
		{
			byte[] header = new byte[4];
			journal.Position = 0;
			return journal.Read(header, 0, 4) == 4 && BitConverter.ToInt32(header, 0) != 0;
		}

		/// <summary>
		/// Puts back, from the journals in <paramref name="dataFolder"/>, any file an in-place conversion was rewriting when its process was
		/// killed (content, timestamp and attributes), so it isn't left half written. Converting again then skips files already converted.
		/// </summary>
		public static int RecoverInterruptedConversions(DirectoryReference dataFolder, ILogger logger)
		{
			DirectoryReference journalDir = DirectoryReference.Combine(dataFolder, JournalFolderName);
			if (!DirectoryReference.Exists(journalDir))
			{
				return 0;
			}
			int restored = 0;
			foreach (FileReference journalFile in DirectoryReference.EnumerateFiles(journalDir))
			{
				if (RestoreRecord(ReadJournalRecord(FileReference.ReadAllBytes(journalFile)), logger))
				{
					restored++;
				}
				FileReference.Delete(journalFile);
			}
			FileUtils.ForceDeleteDirectory(journalDir);
			return restored;
		}

		static void RestoreJournal(FileStream journal, ILogger logger)
		{
			try
			{
				byte[] contents = new byte[journal.Length];
				journal.Position = 0;
				journal.ReadExactly(contents);
				RestoreRecord(ReadJournalRecord(contents), logger);
				ClearJournal(journal);
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				logger.LogWarning("Couldn't put back a file the line-ending conversion failed to rewrite ({Message}); the next conversion or sync tries again.", ex.Message);
			}
		}

		// Puts back the file a journal record describes (null: the journal was empty)
		static bool RestoreRecord(byte[]? record, ILogger logger)
		{
			if (record == null)
			{
				return false;
			}
			try
			{
				using BinaryReader reader = new BinaryReader(new MemoryStream(record), Encoding.UTF8);
				string path = reader.ReadString();
				DateTime lastWriteTimeUtc = new DateTime(reader.ReadInt64(), DateTimeKind.Utc);
				FileAttributes attributes = (FileAttributes)reader.ReadInt32();
				int length = reader.ReadInt32();
				byte[] original = reader.ReadBytes(length);
				if (original.Length != length || !File.Exists(path))
				{
					return false;
				}
				WriteInPlace(path, original, lastWriteTimeUtc, attributes);
				logger.LogInformation("Put back {File}, which an interrupted line-ending conversion was rewriting.", path);
				return true;
			}
			catch (EndOfStreamException)
			{
				return false;
			}
		}

		/// <summary>
		/// Whether a file may be text worth reading in full to convert: it exists, isn't a known binary type, isn't larger than
		/// <see cref="MaxConvertSize"/>, and its first bytes look like text: a UTF-16LE byte order mark, or no NUL and at most 1% control
		/// characters. Only the first few KB are
		/// read, so a workspace's binaries cost an open and a small read, not a read of their content.
		/// </summary>
		public static bool MightBeText(FileInfo info)
		{
			if (!IsCandidate(info))
			{
				return false;
			}
			byte[] prefix = new byte[(int)Math.Min(info.Length, SniffSize)];
			int read;
			using (FileStream stream = new FileStream(info.FullName, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete, 1, FileOptions.None))
			{
				read = ReadFully(stream, prefix, 0, prefix.Length);
			}
			return LooksLikeText(prefix.AsSpan(0, read));
		}

		static bool IsCandidate(FileInfo info) => info.Exists && info.Length > 0 && info.Length <= MaxConvertSize && !s_binaryExtensions.Contains(info.Extension);

		static int ReadFully(FileStream stream, byte[] buffer, int offset, int length)
		{
			int read = 0;
			while (read < length)
			{
				int count = stream.Read(buffer, offset + read, length - read);
				if (count == 0)
				{
					break;
				}
				read += count;
			}
			return read;
		}

		/// <summary>
		/// <see cref="MightBeText"/> and the read of the whole file in one open: the content, or null if it doesn't look like text (only its
		/// first few KB are read then) or changed size while it was read
		/// </summary>
		static byte[]? ReadIfText(FileInfo info)
		{
			if (!IsCandidate(info))
			{
				return null;
			}
			using FileStream stream = new FileStream(info.FullName, FileMode.Open, FileAccess.Read, FileShare.ReadWrite | FileShare.Delete, 1, FileOptions.None);
			byte[] data = new byte[stream.Length];
			int prefixLength = ReadFully(stream, data, 0, (int)Math.Min(data.Length, SniffSize));
			if (!LooksLikeText(data.AsSpan(0, prefixLength)))
			{
				return null;
			}
			int rest = ReadFully(stream, data, prefixLength, data.Length - prefixLength);
			if (prefixLength + rest != data.Length || stream.ReadByte() != -1)
			{
				return null;
			}
			return data;
		}

		static bool LooksLikeText(ReadOnlySpan<byte> prefix)
		{
			bool utf16 = prefix.Length >= 2 && prefix[0] == 0xFF && prefix[1] == 0xFE;
			if (utf16)
			{
				return true;
			}
			if (prefix.IndexOf((byte)0) >= 0)
			{
				return false;
			}

			// Small binary files can have no NUL byte (any extension); converting one would change its content, and converting it back on
			// switching to Perforce mode would corrupt it. Text has next to no control characters other than tab, line feed, form feed and
			// carriage return; binary content has about one byte in ten.
			int control = 0;
			foreach (byte value in prefix)
			{
				if (value < 0x20 && value != (byte)'\t' && value != (byte)'\n' && value != (byte)'\r' && value != 0x0C && value != 0x1B)
				{
					control++;
				}
			}
			return control * 100 <= prefix.Length;
		}

		/// <summary>
		/// Converts files in parallel, reporting progress; returns the ones converted (as given). A file that can't be read or written is
		/// logged and left as it is: Lore rewrites a file that still differs, as it did before.
		/// </summary>
		/// <param name="files">Full paths of the files to convert</param>
		/// <param name="convert">Returns the converted content, or null to leave the file as it is</param>
		/// <param name="verb">What the progress text says is being done</param>
		/// <param name="progress">Progress to update, or null</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <param name="dataFolder">The workspace's UGS data folder: files are rewritten in place, with journals there to put back a file
		/// a killed process left half written. Null: each file is written to a temp file renamed over it.</param>
		/// <param name="record">Called with the files converted, also when the conversion is cancelled or fails part-way: the caller records
		/// them there so they can be put back, which a record written only after a complete conversion would miss</param>
		/// <param name="isStoredCrlf">Tells from a file's converted content whether the file was text the depot stores with CRLF (see
		/// <see cref="TakeoverStoredFileName"/>), which the conversion costs nothing extra to notice; null to not look</param>
		/// <param name="recordStoredCrlf">Called, as <paramref name="record"/> is, with the converted files <paramref name="isStoredCrlf"/> found</param>
		public static List<string> ConvertFiles(IReadOnlyCollection<string> files, Func<byte[], byte[]?> convert, string verb, ProgressValue? progress, ILogger logger, CancellationToken cancellationToken, DirectoryReference? dataFolder = null, Action<IReadOnlyCollection<string>>? record = null, Func<byte[], bool>? isStoredCrlf = null, Action<IReadOnlyCollection<string>>? recordStoredCrlf = null)
		{
			Stopwatch timer = Stopwatch.StartNew();
			ConcurrentBag<string> converted = new ConcurrentBag<string>();
			ConcurrentBag<string> storedCrlf = new ConcurrentBag<string>();
			ConcurrentBag<string> large = new ConcurrentBag<string>();
			int done = 0;
			int failed = 0;

			DirectoryReference? journalDir = null;
			ConcurrentBag<FileStream> journals = new ConcurrentBag<FileStream>();
			List<FileStream> allJournals = new List<FileStream>();
			if (dataFolder != null)
			{
				RecoverInterruptedConversions(dataFolder, logger);
				journalDir = DirectoryReference.Combine(dataFolder, JournalFolderName);
				DirectoryReference.CreateDirectory(journalDir);
			}
			FileStream? TakeJournal()
			{
				if (journalDir == null)
				{
					return null;
				}
				if (!journals.TryTake(out FileStream? journal))
				{
					lock (allJournals)
					{
						journal = new FileStream(FileReference.Combine(journalDir, $"journal-{allJournals.Count}.bin").FullName, FileMode.Create, FileAccess.ReadWrite, FileShare.Read);
						ClearJournal(journal);
						allJournals.Add(journal);
					}
				}
				return journal;
			}

			// Files from InPlaceMaxSize up are written to a temp file renamed over them: in place, the journal would write each of them twice
			void Convert(string file, bool inPlace)
			{
				FileStream? journal = inPlace ? TakeJournal() : null;
				bool stored = false;
				Func<byte[], byte[]?> convertFile = convert;
				if (isStoredCrlf != null)
				{
					convertFile = data =>
					{
						byte[]? result = convert(data);
						stored = result != null && isStoredCrlf(result);
						return result;
					};
				}
				try
				{
					if ((journal != null) ? ConvertFileInPlace(new FileReference(file), convertFile, journal) : ConvertFile(new FileReference(file), convertFile))
					{
						converted.Add(file);
						if (stored)
						{
							storedCrlf.Add(file);
						}
					}
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
					if (Interlocked.Increment(ref failed) <= 5)
					{
						logger.LogWarning("Couldn't convert the line endings of {File}: {Message}", file, ex.Message);
					}
					// A rewrite that failed part-way: the original goes back now
					if (journal != null && IsJournalPending(journal))
					{
						RestoreJournal(journal, logger);
					}
				}
				finally
				{
					if (journal != null)
					{
						journals.Add(journal);
					}
				}
				int count = Interlocked.Increment(ref done);
				if ((count % 2000) == 0)
				{
					progress?.Set($"{verb}... ({count:N0}/{files.Count:N0})", (float)count / files.Count);
				}
			}

			try
			{
				// Large files (see LargeFileSize) one at a time, after the others
				Parallel.ForEach(files, new ParallelOptions { MaxDegreeOfParallelism = Threads, CancellationToken = cancellationToken }, file =>
				{
					FileInfo info = new FileInfo(file);
					if (info.Exists && info.Length > LargeFileSize)
					{
						large.Add(file);
					}
					else
					{
						Convert(file, inPlace: !info.Exists || info.Length < InPlaceMaxSize);
					}
				});
				foreach (string file in large)
				{
					cancellationToken.ThrowIfCancellationRequested();
					Convert(file, inPlace: false);
				}
			}
			finally
			{
				// Every journal is empty here unless putting a file back failed, which the next conversion or sync retries
				bool pending = false;
				foreach (FileStream journal in allJournals)
				{
					pending |= IsJournalPending(journal);
					journal.Dispose();
				}
				if (journalDir != null && !pending)
				{
					FileUtils.ForceDeleteDirectory(journalDir);
				}
				if (record != null && !converted.IsEmpty)
				{
					record(converted.ToList());
				}
				if (recordStoredCrlf != null && !storedCrlf.IsEmpty)
				{
					recordStoredCrlf(storedCrlf.ToList());
				}
			}
			logger.LogInformation("{Verb}: {Converted:N0} of {Total:N0} files converted in {Time:n1}s{Failed}.", verb, converted.Count, files.Count, timer.Elapsed.TotalSeconds, (failed > 0) ? $", {failed} couldn't be" : "");
			return converted.ToList();
		}

		/// <summary>
		/// Converts the read-only text files Perforce wrote with CRLF to LF before Lore compares the workspace with its revision, so Lore finds
		/// them unchanged. Writable files (edits, files open in Perforce, +w files) are left alone, and so are batch files; the CRLF batch files
		/// found are recorded with the converted files, to be put back to CRLF when the workspace returns to Perforce mode.
		/// </summary>
		/// <param name="project">Project in the workspace</param>
		/// <param name="readOnlyFiles">Full paths of the read-only files inside the view</param>
		/// <param name="progress">Progress to update, if any</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <param name="nonBinaryPaths">Workspace-relative paths Perforce doesn't type as binary (<see cref="LorePerforceSync.TryGetNonBinaryPathsAsync"/>):
		/// only these are converted. Null if Perforce couldn't say: then any file whose content looks like text is.</param>
		public static int ConvertToLf(ProjectInfo project, IReadOnlyCollection<string> readOnlyFiles, ProgressValue? progress, ILogger logger, CancellationToken cancellationToken, IReadOnlySet<string>? nonBinaryPaths = null)
		{
			RemoveStaleTemps(readOnlyFiles);
			// A new conversion starts a new round: what a restore that never finished left (see BeginRestore) no longer describes the files
			FileUtils.ForceDeleteFile(FileReference.Combine(project.DataFolder, StoredCrlfFileName));
			FileUtils.ForceDeleteFile(FileReference.Combine(project.DataFolder, RestoreStartedFileName));
			FileUtils.ForceDeleteFile(FileReference.Combine(project.DataFolder, TakeoverStoredFileName));
			List<string> candidates = readOnlyFiles.Where(x => !IsBatchFile(x) && !x.EndsWith(TempSuffix, StringComparison.OrdinalIgnoreCase) && IsCandidateType(project, x, nonBinaryPaths)).ToList();
			logger.LogInformation("Converting text files to LF line endings, to match Lore Mirror...");
			progress?.Set("Converting text files to LF line endings, to match Lore Mirror...", 0.0f);
			List<string> converted = ConvertFiles(candidates, TryConvertCrlfToLf, "Converting text files to LF line endings", progress, logger, cancellationToken, project.DataFolder, done => RecordConverted(project, done),
				ContainsCrlf, done => RecordConverted(project, done, TakeoverStoredFileName));
			// Written even when empty: its being there says the conversion looked, which a restore killed in its first pass relies on
			if (!FileReference.Exists(FileReference.Combine(project.DataFolder, TakeoverStoredFileName)))
			{
				RecordConverted(project, Enumerable.Empty<string>(), TakeoverStoredFileName);
			}

			// Batch files keep their CRLF line endings here; Lore writes the mirror's LF version, which the takeover converts back
			List<string> batchFiles = readOnlyFiles.Where(IsBatchFile).Where(x => IsCrlfText(x)).ToList();
			// Batch files the depot stores with CRLF (CR CR LF as Perforce wrote them) are text the restore's second pass converts back too
			RecordConverted(project, batchFiles.Where(IsStoredCrlfText), TakeoverStoredFileName);
			RecordConverted(project, converted.Concat(batchFiles));
			return converted.Count;
		}

		/// <summary>
		/// Converts the text files Perforce keeps writable (+w) to LF before Lore compares the workspace with its revision, so Lore doesn't
		/// download the ones that only differ in line endings, and records them on their own: they're writable, which the read-only files'
		/// record would take for edits, so switching back to Perforce mode puts all of them back to CRLF.
		/// </summary>
		/// <param name="project">Project in the workspace</param>
		/// <param name="files">Full paths of the +w files</param>
		/// <param name="progress">Progress to update, if any</param>
		/// <param name="logger">Logger</param>
		/// <param name="cancellationToken">Cancellation token</param>
		/// <param name="nonBinaryPaths">Workspace-relative paths Perforce doesn't type as binary: only these are converted, as for
		/// <see cref="ConvertToLf"/> (a binary+w file whose bytes look like CRLF text would otherwise be rewritten). Null: any file whose
		/// content looks like text is.</param>
		/// <returns>The files converted</returns>
		public static List<string> ConvertAlwaysWritableToLf(ProjectInfo project, IReadOnlyCollection<string> files, ProgressValue? progress, ILogger logger, CancellationToken cancellationToken, IReadOnlySet<string>? nonBinaryPaths = null)
		{
			return ConvertFiles(files.Where(x => !IsBatchFile(x) && IsCandidateType(project, x, nonBinaryPaths)).ToList(), TryConvertCrlfToLf, "Converting the text files Perforce keeps writable (+w) to LF for Lore's check", progress, logger, cancellationToken, project.DataFolder, done => RecordConverted(project, done, AlwaysWritableFileName));
		}

		/// <summary>
		/// Whether Perforce types the file as something other than binary, so converting its line endings matches how Perforce writes it
		/// </summary>
		static bool IsCandidateType(ProjectInfo project, string file, IReadOnlySet<string>? nonBinaryPaths)
		{
			if (nonBinaryPaths == null)
			{
				return true;
			}
			string rootPrefix = project.LocalRootPath.FullName.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
			return file.StartsWith(rootPrefix, StringComparison.OrdinalIgnoreCase) && nonBinaryPaths.Contains(file.Substring(rootPrefix.Length).Replace(Path.DirectorySeparatorChar, '/'));
		}

		/// <summary>
		/// Whether converted content (CRLF to LF) still has a CR before an LF: the file had CR CR LF, which is how Perforce writes text the
		/// depot stores with CRLF line endings
		/// </summary>
		static bool ContainsCrlf(byte[] data)
		{
			for (int idx = 1; idx < data.Length; idx++)
			{
				if (data[idx] == '\n' && data[idx - 1] == '\r')
				{
					return true;
				}
			}
			return false;
		}

		static bool HasCrlf(string file)
		{
			try
			{
				if (!MightBeText(new FileInfo(file)))
				{
					return false;
				}
				byte[] data = File.ReadAllBytes(file);
				for (int idx = 1; idx < data.Length; idx++)
				{
					if (data[idx] == '\n' && data[idx - 1] == '\r')
					{
						return true;
					}
				}
				return false;
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				return false;
			}
		}

		/// <summary>
		/// Whether the file is text Perforce wrote with CR CR LF line endings: text the depot stores with CRLF
		/// </summary>
		static bool IsStoredCrlfText(string file)
		{
			try
			{
				if (!MightBeText(new FileInfo(file)))
				{
					return false;
				}
				byte[]? converted = TryConvertCrlfToLf(File.ReadAllBytes(file));
				return converted != null && ContainsCrlf(converted);
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				return false;
			}
		}

		static bool IsCrlfText(string file)
		{
			try
			{
				return MightBeText(new FileInfo(file)) && TryConvertCrlfToLf(File.ReadAllBytes(file)) != null;
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				return false;
			}
		}

		static void RemoveStaleTemps(IEnumerable<string> files)
		{
			foreach (string file in files.Where(x => x.EndsWith(TempSuffix, StringComparison.OrdinalIgnoreCase)))
			{
				FileUtils.ForceDeleteFile(new FileReference(file));
			}
		}

		/// <summary>
		/// Paths (relative to the workspace root) of the files converted to LF for Lore mode, plus the CRLF batch files found then: the files
		/// to put back to CRLF when the workspace returns to Perforce mode
		/// </summary>
		public static HashSet<string> ReadConverted(ProjectInfo project) => ReadConverted(project, ConvertedFileName);

		/// <summary>
		/// Paths (relative to the workspace root) of the files Perforce keeps writable (+w) converted to LF for Lore mode
		/// </summary>
		public static HashSet<string> ReadConvertedAlwaysWritable(ProjectInfo project) => ReadConverted(project, AlwaysWritableFileName);

		static HashSet<string> ReadConverted(ProjectInfo project, string fileName)
		{
			HashSet<string> paths = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
			FileReference file = FileReference.Combine(project.DataFolder, fileName);
			if (FileReference.Exists(file))
			{
				using FileStream stream = File.OpenRead(file.FullName);
				using GZipStream gzip = new GZipStream(stream, CompressionMode.Decompress);
				using StreamReader reader = new StreamReader(gzip, Encoding.UTF8);
				for (string? line; (line = reader.ReadLine()) != null;)
				{
					if (line.Length > 0)
					{
						paths.Add(line);
					}
				}
			}
			return paths;
		}

		static void RecordConverted(ProjectInfo project, IEnumerable<string> fullPaths, string fileName = ConvertedFileName)
		{
			string rootPrefix = project.LocalRootPath.FullName.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
			HashSet<string> paths = ReadConverted(project, fileName);
			int count = paths.Count;
			foreach (string fullPath in fullPaths.Where(x => x.StartsWith(rootPrefix, StringComparison.OrdinalIgnoreCase)))
			{
				paths.Add(fullPath.Substring(rootPrefix.Length).Replace(Path.DirectorySeparatorChar, '/'));
			}
			if (paths.Count == count && count > 0)
			{
				return;
			}
			FileReference file = FileReference.Combine(project.DataFolder, fileName);
			FileReference temp = new FileReference(file.FullName + ".tmp");
			DirectoryReference.CreateDirectory(file.Directory);
			using (FileStream stream = File.Create(temp.FullName))
			using (GZipStream gzip = new GZipStream(stream, CompressionLevel.Fastest))
			using (StreamWriter writer = new StreamWriter(gzip, new UTF8Encoding(false)))
			{
				foreach (string path in paths.OrderBy(x => x, StringComparer.OrdinalIgnoreCase))
				{
					writer.WriteLine(path);
				}
			}
			FileReference.Move(temp, file, true);
		}

		/// <summary>
		/// The client's LineEnd setting, as the spec spells it (eg. "local"), or null if the client couldn't be read
		/// </summary>
		public static async Task<string?> GetLineEndAsync(IPerforceConnection perforce, CancellationToken cancellationToken)
		{
			List<KeyValuePair<string, string>>? spec = await GetClientSpecAsync(perforce, cancellationToken);
			return spec?.FirstOrDefault(x => x.Key == "LineEnd").Value;
		}

		static async Task<List<KeyValuePair<string, string>>?> GetClientSpecAsync(IPerforceConnection perforce, CancellationToken cancellationToken)
		{
			List<KeyValuePair<string, string>>? spec = null;
			await perforce.RecordCommandAsync("client", new[] { "-o", perforce.Settings.ClientName! }, null, record =>
			{
				List<KeyValuePair<string, string>> rows = record.Rows.Select(x => new KeyValuePair<string, string>(x.Key.ToString(), x.Value.ToString())).ToList();
				if (rows.Any(x => x.Key == "Client"))
				{
					spec = rows;
				}
			}, cancellationToken);
			return spec;
		}

		/// <summary>
		/// Sets the client's LineEnd, changing nothing else in its spec: the spec is read as it is and written back with only that field
		/// replaced (the typed client record would drop fields it doesn't know, such as AltRoots or ChangeView)
		/// </summary>
		public static async Task SetLineEndAsync(IPerforceConnection perforce, string lineEnd, CancellationToken cancellationToken)
		{
			List<KeyValuePair<string, string>> spec = await GetClientSpecAsync(perforce, cancellationToken) ?? throw new LoreTakeoverException($"Couldn't read the spec of Perforce client {perforce.Settings.ClientName}.");
			List<KeyValuePair<string, object>> fields = spec.Where(x => IsSpecField(spec, x.Key)).Select(x => new KeyValuePair<string, object>(x.Key, (x.Key == "LineEnd") ? lineEnd : x.Value)).ToList();
			if (!fields.Any(x => x.Key == "LineEnd"))
			{
				fields.Add(new KeyValuePair<string, object>("LineEnd", lineEnd));
			}
			List<PerforceResponse> responses = await perforce.CommandAsync("client", new[] { "-i" }, PerforceRecord.Serialize(fields), null, cancellationToken);
			List<PerforceError> errors = responses.Where(x => x.Error != null && x.Error.Severity >= PerforceSeverityCode.Failed).Select(x => x.Error!).ToList();
			if (errors.Count > 0)
			{
				throw new LoreTakeoverException($"Couldn't set the line endings of Perforce client {perforce.Settings.ClientName} to {lineEnd}: {String.Join(" ", errors.Select(x => x.Data.Trim()))}");
			}
		}

		/// <summary>
		/// Whether a field of tagged 'p4 client -o' output belongs in the spec given to 'p4 client -i'. Spec fields are capitalized (Client,
		/// AltRoots0, View0...); the server's own tags aren't (code, specFormatted, extraTag0, and the fields extra tags describe, such as a
		/// stream's writable0, writable1...). Also left out: the fields the server maintains (Update, Access), and a stream client's View,
		/// which the server generates from the stream.
		/// </summary>
		static bool IsSpecField(List<KeyValuePair<string, string>> spec, string key)
		{
			if (key.Length == 0 || !Char.IsUpper(key[0]) || key is "Update" or "Access")
			{
				return false;
			}
			if (key.TrimEnd('0', '1', '2', '3', '4', '5', '6', '7', '8', '9') == "View" && spec.Any(x => x.Key == "Stream"))
			{
				return false;
			}
			return true;
		}

		/// <summary>
		/// For Lore mode: sets the client to LineEnd share if it writes CRLF, recording its own setting first (once: a later call keeps the
		/// first record) so switching back to Perforce mode can put it back. Returns whether it changed the client, ie. whether the files
		/// Perforce wrote have CRLF line endings to convert.
		/// </summary>
		public static async Task<bool> EnsureShareAsync(IPerforceConnection perforce, ProjectInfo project, ILogger logger, CancellationToken cancellationToken)
		{
			ClientRecord client = await perforce.GetClientAsync(perforce.Settings.ClientName, cancellationToken);
			if (!WritesCrlf(client.LineEnd))
			{
				return false;
			}
			string original = await GetLineEndAsync(perforce, cancellationToken) ?? "local";
			if (ReadState(project) == null)
			{
				WriteState(project, new StateFile { OriginalLineEnd = original });
			}
			await SetLineEndAsync(perforce, "share", cancellationToken);
			logger.LogInformation("Set Perforce client {Client}'s line endings from {Original} to share to avoid Perforce diffs on LF line endings (switching back to Perforce mode puts the client back to {Original}).", perforce.Settings.ClientName, original, original);
			return true;
		}

		/// <summary>
		/// Whether Lore mode changed the client's line endings (the record of its own setting exists)
		/// </summary>
		public static bool HasRecord(ProjectInfo project) => ReadState(project) != null;

		/// <summary>
		/// For syncs of a workspace already in Lore mode: <see cref="EnsureShareAsync"/> once. Only workspaces switched to Lore mode by a
		/// build from before line endings were handled still have the client's own setting; checking on every sync would add a Perforce
		/// command to each one (a sync runs only a few). Done once the record of the client's own setting exists, or once checked.
		/// </summary>
		public static async Task EnsureShareOnceAsync(IPerforceConnection perforce, ProjectInfo project, ILogger logger, CancellationToken cancellationToken)
		{
			FileReference checkedFile = FileReference.Combine(project.DataFolder, CheckedFileName);
			if (ReadState(project) != null || FileReference.Exists(checkedFile))
			{
				return;
			}
			await EnsureShareAsync(perforce, project, logger, cancellationToken);
			DirectoryReference.CreateDirectory(checkedFile.Directory);
			await FileReference.WriteAllTextAsync(checkedFile, $"Line endings checked {DateTime.UtcNow:O}", cancellationToken);
		}

		/// <summary>
		/// For Perforce mode: puts back the client's own LineEnd setting, if Lore mode changed it, and converts the recorded files back to
		/// CRLF where they're read-only text with LF line endings (files Lore changed since are converted too; edits are left alone), and the
		/// files Perforce keeps writable (+w) where they're text with LF line endings (Perforce would write them so). Files Lore added since
		/// stay LF, which Perforce's content checks treat as unchanged.
		/// </summary>
		public static async Task RestoreAsync(IPerforceConnection perforce, ProjectInfo project, ProgressValue? progress, ILogger logger, CancellationToken cancellationToken)
		{
			FileUtils.ForceDeleteFile(FileReference.Combine(project.DataFolder, CheckedFileName));
			StateFile? state = ReadState(project);
			if (state == null)
			{
				return;
			}
			ClientRecord client = await perforce.GetClientAsync(perforce.Settings.ClientName, cancellationToken);
			if (client.LineEnd == ClientLineEndings.Share)
			{
				await SetLineEndAsync(perforce, state.OriginalLineEnd, cancellationToken);
				logger.LogInformation("Set Perforce client {Client}'s line endings back to {Original}.", perforce.Settings.ClientName, state.OriginalLineEnd);
			}
			client = await perforce.GetClientAsync(perforce.Settings.ClientName, cancellationToken);
			if (WritesCrlf(client.LineEnd))
			{
				List<string> readOnlyFiles = ReadConverted(project)
					.Select(x => FileReference.Combine(project.LocalRootPath, x).FullName)
					.Where(x => File.Exists(x) && (File.GetAttributes(x) & FileAttributes.ReadOnly) != 0)
					.ToList();
				List<string> files = readOnlyFiles
					.Concat(ReadConvertedAlwaysWritable(project).Select(x => FileReference.Combine(project.LocalRootPath, x).FullName).Where(File.Exists))
					.Distinct(StringComparer.OrdinalIgnoreCase)
					.ToList();
				// Whether an earlier restore was killed before its first pass ended: see GetStoredCrlfPlan
				bool earlierRestoreInterrupted = BeginRestore(project);
				logger.LogInformation("Converting text files back to CRLF line endings, to match how Perforce syncs write them...");
				progress?.Set("Converting text files back to CRLF line endings, to match how Perforce syncs write them...", 0.0f);
				List<string> converted = ConvertFiles(files, TryConvertLfToCrlf, "Converting text files back to CRLF line endings", progress, logger, cancellationToken, project.DataFolder);

				// Text the depot stores with CRLF line endings (eg. .NET's reference .xml docs) is left with CR LF by the takeover's conversion,
				// as Lore has it, and the conversion above leaves files with CR alone. Perforce writes such text with CR CR LF, and the takeover
				// converts that back to Lore's CR LF; left as CR LF, Perforce would find it changed and the next takeover would download it.
				// The read-only ones (as Lore wrote them, so not edits) are converted as Perforce writes them if Perforce types them as text;
				// binary files Perforce writes as they are.
				HashSet<string> convertedSet = new HashSet<string>(converted, StringComparer.OrdinalIgnoreCase);
				HashSet<string> storedCrlfPlan = GetStoredCrlfPlan(project, readOnlyFiles, convertedSet, earlierRestoreInterrupted, logger);
				string restoreRootPrefix = project.LocalRootPath.FullName.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
				List<string> storedCrlf = readOnlyFiles.Where(x => !convertedSet.Contains(x) && x.StartsWith(restoreRootPrefix, StringComparison.OrdinalIgnoreCase) && storedCrlfPlan.Contains(x.Substring(restoreRootPrefix.Length).Replace(Path.DirectorySeparatorChar, '/'))).ToList();
				// Batch files UGS converted to CRLF are stored with LF, and already as Perforce writes them
				HashSet<string> crlfBatchFiles = GetUnchangedCrlfBatchFiles(project.LocalRootPath, storedCrlf.Select(x => x.Substring(restoreRootPrefix.Length).Replace(Path.DirectorySeparatorChar, '/')));
				storedCrlf.RemoveAll(x => crlfBatchFiles.Contains(x.Substring(restoreRootPrefix.Length).Replace(Path.DirectorySeparatorChar, '/')));
				if (storedCrlf.Count > 0)
				{
					string rootPrefix = project.LocalRootPath.FullName.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
					HashSet<string>? text = await LorePerforceSync.TryGetTextPathsAsync(perforce, project, storedCrlf.Select(x => x.Substring(rootPrefix.Length).Replace(Path.DirectorySeparatorChar, '/')).ToList(), logger, cancellationToken);
					if (text != null)
					{
						List<string> textFiles = storedCrlf.Where(x => text.Contains(x.Substring(rootPrefix.Length).Replace(Path.DirectorySeparatorChar, '/'))).ToList();
						ConvertFiles(textFiles, TryConvertEveryLfToCrlfOnce, "Converting text the depot stores with CRLF line endings back as Perforce writes it", progress, logger, cancellationToken, project.DataFolder);
					}
				}
			}
			// The +w files' record stays: switching to Lore mode again converts them as the takeover did (being writable, the workspace check
			// would take them for edits)
			FileUtils.ForceDeleteFile(FileReference.Combine(project.DataFolder, ConvertedFileName));
			FileUtils.ForceDeleteFile(FileReference.Combine(project.DataFolder, StoredCrlfFileName));
			FileUtils.ForceDeleteFile(FileReference.Combine(project.DataFolder, RestoreStartedFileName));
			FileUtils.ForceDeleteFile(FileReference.Combine(project.DataFolder, TakeoverStoredFileName));
			FileUtils.ForceDeleteFile(FileReference.Combine(project.DataFolder, StateFileName));
		}

		/// <summary>
		/// Marks that a restore has started converting files, and says whether an earlier one was killed before its first pass ended (the
		/// marker is there, but not the plan <see cref="GetStoredCrlfPlan"/> writes when that pass is done). Both are removed when a restore ends.
		/// </summary>
		public static bool BeginRestore(ProjectInfo project)
		{
			FileReference marker = FileReference.Combine(project.DataFolder, RestoreStartedFileName);
			bool interrupted = FileReference.Exists(marker) && !FileReference.Exists(FileReference.Combine(project.DataFolder, StoredCrlfFileName));
			if (!FileReference.Exists(marker))
			{
				DirectoryReference.CreateDirectory(marker.Directory);
				FileReference.WriteAllText(marker, $"Restore started {DateTime.UtcNow:O}");
			}
			return interrupted;
		}

		/// <summary>
		/// The read-only files with CRLF line endings that the restore's first pass didn't convert: text the depot stores with CRLF, which
		/// Lore has with CR LF and Perforce writes with CR CR LF. Worked out once, when the first pass is done (those files are the ones left
		/// with CR), and kept until the restore ends: a restore killed in its second pass and run again reads the plan back, because the
		/// files its first run converted have CRLF now too, and would be taken for depot-stored CRLF text and converted a second time (to CR CR LF).
		/// A restore killed in its first pass left no plan, and its converted files can't be told from the depot-stored ones: the second pass
		/// is skipped then, leaving the depot-stored ones as Lore has them (Perforce finds them changed, which the next takeover puts right)
		/// rather than risk corrupting the others.
		/// </summary>
		/// <param name="project">Project in the workspace</param>
		/// <param name="readOnlyFiles">Full paths of the recorded read-only files</param>
		/// <param name="convertedNow">The files the first pass converted</param>
		/// <param name="earlierRestoreInterrupted">Whether <see cref="BeginRestore"/> found an earlier restore killed in its first pass</param>
		/// <param name="logger">Logger</param>
		/// <returns>Workspace-relative paths of the files to convert in the second pass</returns>
		public static HashSet<string> GetStoredCrlfPlan(ProjectInfo project, IReadOnlyCollection<string> readOnlyFiles, IReadOnlySet<string> convertedNow, bool earlierRestoreInterrupted, ILogger logger)
		{
			if (!FileReference.Exists(FileReference.Combine(project.DataFolder, StoredCrlfFileName)))
			{
				List<string> withCrlf = new List<string>();
				if (earlierRestoreInterrupted)
				{
					// The files with CRLF now are the ones the killed run converted and the depot-stored ones, which can't be told apart by
					// looking at them: the takeover's list says which are the depot-stored ones
					if (FileReference.Exists(FileReference.Combine(project.DataFolder, TakeoverStoredFileName)))
					{
						string rootPrefix = project.LocalRootPath.FullName.TrimEnd(Path.DirectorySeparatorChar) + Path.DirectorySeparatorChar;
						HashSet<string> readOnlySet = new HashSet<string>(readOnlyFiles, StringComparer.OrdinalIgnoreCase);
						withCrlf = ReadConverted(project, TakeoverStoredFileName)
							.Select(x => rootPrefix + x.Replace('/', Path.DirectorySeparatorChar))
							.Where(x => readOnlySet.Contains(x) && !convertedNow.Contains(x) && HasCrlf(x))
							.ToList();
					}
					else
					{
						logger.LogWarning("An earlier restore to CRLF line endings was interrupted, and the takeover that converted these files didn't record which text the depot stores with CRLF, so those files can't be told from the ones it converted; they're left as they are.");
					}
				}
				else
				{
					withCrlf = readOnlyFiles.Where(x => !convertedNow.Contains(x) && HasCrlf(x)).ToList();
				}
				RecordConverted(project, withCrlf, StoredCrlfFileName);
			}
			return ReadConverted(project, StoredCrlfFileName);
		}

		/// <summary>
		/// <see cref="TryConvertEveryLfToCrlf"/>, except that it leaves text with a CR CR LF line ending (a file an interrupted restore
		/// converted: a conversion adds a CR to every line ending of a file or none, and the mirror's text has no CR CR LF) as it is, so
		/// running the conversion again doesn't add another CR, also to a file whose line endings are mixed
		/// </summary>
		public static byte[]? TryConvertEveryLfToCrlfOnce(byte[] data)
		{
			if (IsUtf16Le(data) || Array.IndexOf(data, (byte)0) >= 0)
			{
				return null;
			}
			bool hasLf = false;
			for (int idx = 0; idx < data.Length; idx++)
			{
				if (data[idx] == '\n')
				{
					if (idx >= 2 && data[idx - 1] == '\r' && data[idx - 2] == '\r')
					{
						return null;
					}
					hasLf = true;
				}
			}
			return hasLf ? TryConvertEveryLfToCrlf(data) : null;
		}

		static StateFile? ReadState(ProjectInfo project)
		{
			FileReference file = FileReference.Combine(project.DataFolder, StateFileName);
			try
			{
				StateFile? state = FileReference.Exists(file) ? JsonSerializer.Deserialize<StateFile>(FileReference.ReadAllBytes(file)) : null;
				return (state != null && state.OriginalLineEnd.Length > 0) ? state : null;
			}
			catch (JsonException)
			{
				return null;
			}
		}

		static void WriteState(ProjectInfo project, StateFile state)
		{
			FileReference file = FileReference.Combine(project.DataFolder, StateFileName);
			DirectoryReference.CreateDirectory(file.Directory);
			FileReference temp = new FileReference(file.FullName + ".tmp");
			FileReference.WriteAllBytes(temp, JsonSerializer.SerializeToUtf8Bytes(state));
			FileReference.Move(temp, file, true);
		}
	}
}

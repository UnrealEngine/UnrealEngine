// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Threading.Channels;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Win32.SafeHandles;
using UnrealBuildBase;

namespace EpicGames.UHT.Utils
{

	/// <summary>
	/// Interface used to read/write files
	/// </summary>
	public interface IUhtFileManager
	{
		/// <summary>
		/// Return the full file path for a partial path
		/// </summary>
		/// <param name="filePath">The partial file path</param>
		/// <returns>The full file path</returns>
		public string GetFullFilePath(string filePath);

		/// <summary>
		/// Read the given source file
		/// </summary>
		/// <param name="filePath">File path</param>
		/// <param name="output">Contents of the file</param>
		/// <returns>True if the file was read</returns>
		public bool ReadSource(string filePath, out StringView output);

		/// <summary>
		/// Read the given source file
		/// </summary>
		/// <param name="filePath">File path</param>
		/// <param name="output">Read output</param>
		/// <returns>True if the file was read</returns>
		public bool ReadOutput(string filePath, out UhtPoolBuffer<char> output);

		/// <summary>
		/// Write the given contents to the file
		/// </summary>
		/// <param name="filePath">Path to write to</param>
		/// <param name="contents">Contents to write</param>
		/// <returns>True if the source was written</returns>
		public bool WriteOutput(string filePath, ReadOnlySpan<char> contents);

		/// <summary>
		/// Rename the given file
		/// </summary>
		/// <param name="oldFilePath">Old file path name</param>
		/// <param name="newFilePath">New file path name</param>
		/// <returns>True if the file was renamed</returns>
		public bool RenameOutput(string oldFilePath, string newFilePath);

		/// <summary>
		/// Write the given contents to the file if it differs from what is already on disk.
		/// Implementations may compare using cached hashes of the existing outputs so unchanged
		/// files are skipped without being read back.
		/// </summary>
		/// <param name="filePath">Path to write to</param>
		/// <param name="contents">Contents to write</param>
		/// <param name="written">Set to true if the file was written to disk</param>
		/// <returns>True if the file on disk is up to date (unchanged or successfully written)</returns>
		public bool WriteIfChanged(string filePath, StringView contents, out bool written);

		/// <summary>
		/// Return the names of the files known to exist in the given output directory (from the directory
		/// enumeration plus any files written this run), avoiding another enumeration of the directory.
		/// </summary>
		/// <param name="directory">Output directory</param>
		/// <returns>File names in the directory, or null if the directory isn't tracked</returns>
		public IReadOnlyCollection<string>? GetKnownOutputFiles(string directory);
	}

	/// <summary>
	/// Implementation of a file manager that reads/writes from disk
	/// </summary>
	public class UhtStdFileManager : IUhtFileManager
	{
		/// <summary>
		/// Construct a new file manager
		/// </summary>
		public UhtStdFileManager()
		{
		}

		/// <inheritdoc/>
		public string GetFullFilePath(string filePath)
		{
			return filePath;
		}

		/// <inheritdoc/>
		public bool ReadSource(string filePath, out StringView output)
		{
			string? dirName = Path.GetDirectoryName(filePath);
			if (!String.IsNullOrEmpty(dirName))
			{
				DirectoryMeta? dirMeta = GetParsedDirectory(dirName, FileDirection.Source);
				if (dirMeta != null && dirMeta.Files.TryGetValue(Path.GetFileName(filePath), out FileMeta? fileMeta))
				{
					EnsureParsedFile(filePath, fileMeta, FileDirection.Source);
					if (!fileMeta.Failed)
					{
						output = fileMeta.Contents;
						return true;
					}
				}
			}

			if (ReadFile(filePath, out StringView data))
			{
				output = data;
				return true;
			}
			output = new();
			return false;
		}

		/// <inheritdoc/>
		public bool ReadOutput(string filePath, out UhtPoolBuffer<char> output)
		{
			try
			{
				using FileStream? fs = TryOpenRead(filePath);
				if (fs == null)
				{
					output = default;
					return false;
				}

				int length = (int)fs.Length;
				using UhtRentedPoolBuffer<byte> byteBuffer = new(length);
				Span<byte> byteSpan = byteBuffer.Buffer.Memory.Span[..length];
				fs.ReadExactly(byteSpan);

				Encoding encoding = FileUtils.GetEncoding(byteSpan, out int skipBytes);
				byteSpan = byteSpan[skipBytes..];

				int charCount = encoding.GetCharCount(byteSpan);
				output = UhtPoolBuffers.Rent<char>(charCount);
				encoding.GetChars(byteSpan, output.Memory.Span);
				return true;
			}
			catch (IOException)
			{
				output = default;
				return false;
			}
		}

		private static readonly UTF8Encoding s_utf8NoBomStrict = new(encoderShouldEmitUTF8Identifier: false, throwOnInvalidBytes: true);

		/// <inheritdoc/>
		public bool WriteOutput(string filePath, ReadOnlySpan<char> contents)
		{
			try
			{
				string? fileDirectory = Path.GetDirectoryName(filePath);
				if (!String.IsNullOrEmpty(fileDirectory) && !_createdDirectories.ContainsKey(fileDirectory))
				{
					Directory.CreateDirectory(fileDirectory);
					_createdDirectories.TryAdd(fileDirectory, 0);
				}

				int byteCount = s_utf8NoBomStrict.GetByteCount(contents);
				using UhtRentedPoolBuffer<byte> byteBuffer = new(byteCount);
				Span<byte> byteSpan = byteBuffer.Buffer.Memory.Span[..byteCount];
				s_utf8NoBomStrict.GetBytes(contents, byteSpan);

				using FileStream fs = new(filePath, FileMode.Create, FileAccess.Write, FileShare.Read);
				fs.Write(byteSpan);
				return true;
			}
			catch (Exception)
			{
				return false;
			}
		}

		/// <inheritdoc/>
		public bool RenameOutput(string oldFilePath, string newFilePath)
		{
			try
			{
				File.Move(oldFilePath, newFilePath, true);
				return true;
			}
			catch (Exception)
			{
				return false;
			}
		}

		/// <inheritdoc/>
		public bool WriteIfChanged(string filePath, StringView contents, out bool written)
		{
			written = false;

			string? dirName = Path.GetDirectoryName(filePath);
			DirectoryMeta? dirMeta = String.IsNullOrEmpty(dirName) ? null : GetParsedDirectory(dirName, FileDirection.Output);
			if (dirMeta == null)
			{
				// The directory isn't one of the registered output directories, compare by reading the existing file
				if (ReadFile(filePath, out StringView existing) && existing.Span.CompareTo(contents.Span, StringComparison.Ordinal) == 0)
				{
					return true;
				}
				written = WriteOutput(filePath, contents.Span);
				return written;
			}

			IoHash newHash = IoHash.Compute(contents.Span);
			string fileName = Path.GetFileName(filePath);
			FileMeta? fileMeta;
			bool existedOnDisk;
			lock (dirMeta.Files)
			{
				existedOnDisk = dirMeta.Files.TryGetValue(fileName, out fileMeta);
				if (fileMeta == null)
				{
					// The file did not exist when the directory was enumerated, there is nothing to compare against
					fileMeta = new FileMeta { Handled = true };
					dirMeta.Files.Add(fileName, fileMeta);
				}
			}

			if (existedOnDisk)
			{
				EnsureParsedFile(filePath, fileMeta, FileDirection.Output);
				if (fileMeta.Hash == newHash)
				{
					fileMeta.Used = true;
					Interlocked.Increment(ref _outputsUnchanged);
					return true;
				}
			}

			if (!WriteOutput(filePath, contents.Span))
			{
				return false;
			}

			// Size and timestamp are backfilled by a single directory enumeration in SaveCache
			// instead of paying a stat call per written file
			lock (fileMeta)
			{
				fileMeta.Hash = newHash;
				fileMeta.Length = -1;
				fileMeta.Handled = true;
				fileMeta.Used = true;
			}
			written = true;
			return true;
		}

		/// <inheritdoc/>
		public IReadOnlyCollection<string>? GetKnownOutputFiles(string directory)
		{
			if (!_outputDirectories.TryGetValue(directory, out DirectoryMeta? dirMeta))
			{
				return null;
			}
			EnsureParsedDirectory(directory, dirMeta, FileDirection.Output);
			lock (dirMeta.Files)
			{
				return [.. dirMeta.Files.Keys];
			}
		}

		#region Source and output file cache
		private enum FileDirection { Source, Output }

		private sealed class FileMeta
		{
			public IoHash Hash { get; set; }
			public long Length { get; set; }
			public DateTime LastWriteTimeUtc { get; set; }
			public StringView Contents { get; set; }
			public bool Handled { get; set; }
			public bool Used { get; set; }
			public bool Failed { get; set; }
		}

		private sealed class DirectoryMeta
		{
			public Dictionary<string, FileMeta> Files { get; } = new(StringComparer.OrdinalIgnoreCase);
			public ReaderWriterLockSlim Lock { get; } = new();
			public bool Parsed { get; set; }
		}

		private const ushort CacheFileVersion = 1;

		private readonly ConcurrentDictionary<string, byte> _createdDirectories = new(StringComparer.OrdinalIgnoreCase);
		private int _outputsUnchanged;
		private int _outputFilesHashed;

		/// <summary>
		/// Number of output files skipped because their contents were unchanged
		/// </summary>
		public int OutputsUnchanged => _outputsUnchanged;

		/// <summary>
		/// Number of existing output files that had to be read to compute their hash (files validated
		/// against the output cache are never read)
		/// </summary>
		public int OutputFilesHashed => _outputFilesHashed;
		private readonly Dictionary<string, FileMeta> _cachedOutputHashes = new(StringComparer.OrdinalIgnoreCase);
		private readonly Dictionary<string, DirectoryMeta> _sourceDirectories = new(StringComparer.OrdinalIgnoreCase);
		private readonly Dictionary<string, DirectoryMeta> _outputDirectories = new(StringComparer.OrdinalIgnoreCase);
		private Channel<(string FilePath, object Meta, FileDirection Direction)>? _channel;
		private int _activeProducers;

		/// <summary>
		/// Register the source files and output directories for the run and start background tasks
		/// that pre-read the source files and hash the existing output files.  Output file hashes
		/// from a previous run are validated by size and timestamp so unchanged output files never
		/// need to be read back for comparison.  LoadCache must have completed before this is
		/// called; the session starts it as a background task while the manifest is parsed.
		/// </summary>
		/// <param name="sourceFiles">All source files that will be parsed</param>
		/// <param name="outputDirectories">All directories that generated files are written to</param>
		public void RegisterSourceAndOutputs(IEnumerable<string> sourceFiles, IEnumerable<string> outputDirectories)
		{
			// AllowSynchronousContinuations must stay false: with it enabled, TryWrite from the
			// registering thread runs a parked worker's WaitToReadAsync continuation inline, and the
			// entire pre-read/hash workload executes serially on that thread instead of the pool.
			_channel = Channel.CreateUnbounded<(string, object, FileDirection)>(new UnboundedChannelOptions { SingleReader = false, SingleWriter = false });
			_activeProducers = 1;

			// The workers are I/O latency bound rather than CPU bound (decode + hash is cheap), so
			// keep a healthy number of requests in flight even on machines with few cores
			int workerCount = Math.Clamp(Environment.ProcessorCount, 8, 32);
			for (int i = 0; i < workerCount; i++)
			{
				_ = Task.Run(WorkerAsync);
			}

			foreach (string file in sourceFiles)
			{
				string? dirName = Path.GetDirectoryName(file);
				if (String.IsNullOrEmpty(dirName))
				{
					continue;
				}
				if (!_sourceDirectories.TryGetValue(dirName, out DirectoryMeta? dirMeta))
				{
					dirMeta = new DirectoryMeta();
					_sourceDirectories.Add(dirName, dirMeta);
				}
				dirMeta.Files.TryAdd(Path.GetFileName(file), new FileMeta());
			}

			foreach (KeyValuePair<string, DirectoryMeta> kvp in _sourceDirectories)
			{
				Interlocked.Increment(ref _activeProducers);
				_channel.Writer.TryWrite((kvp.Key, kvp.Value, FileDirection.Source));
			}

			foreach (string dir in outputDirectories)
			{
				if (_outputDirectories.TryAdd(dir, new DirectoryMeta()))
				{
					Interlocked.Increment(ref _activeProducers);
					_channel.Writer.TryWrite((dir, _outputDirectories[dir], FileDirection.Output));
				}
			}

			DecrementProducer();
		}

		/// <summary>
		/// Save the hashes of all output files touched this run so the next run can skip reading them
		/// </summary>
		/// <param name="cacheFile">Path of the output hash cache file</param>
		public void SaveCache(string cacheFile)
		{
			RefreshWrittenFileMetadata();

			try
			{
				using FileStream fs = File.Create(cacheFile);
				using BinaryWriter bw = new(fs);

				bw.Write(CacheFileVersion);
				foreach (KeyValuePair<string, DirectoryMeta> dirKvp in _outputDirectories)
				{
					bw.Write(dirKvp.Key);
					foreach (KeyValuePair<string, FileMeta> fileKvp in dirKvp.Value.Files)
					{
						FileMeta fileMeta = fileKvp.Value;
						// Persist every successfully hashed file, not just the ones the exporters touched, so
						// stray files in the output directories only ever get hashed once
						if (fileMeta.Handled && !fileMeta.Failed && fileMeta.Length >= 0)
						{
							bw.Write(fileKvp.Key);
							bw.Write(fileMeta.Hash.ToByteArray());
							bw.Write7BitEncodedInt64(fileMeta.Length);
							bw.Write(fileMeta.LastWriteTimeUtc.ToBinary());
						}
					}
					bw.Write("");
				}
				bw.Write("");
			}
			catch (IOException)
			{
			}
		}

		/// <summary>
		/// Fill in the size and timestamp of the files written this run with one directory
		/// enumeration per touched directory instead of a stat call per file
		/// </summary>
		private void RefreshWrittenFileMetadata()
		{
			foreach (KeyValuePair<string, DirectoryMeta> dirKvp in _outputDirectories)
			{
				bool anyPending = false;
				foreach (FileMeta fileMeta in dirKvp.Value.Files.Values)
				{
					if (fileMeta.Used && fileMeta.Length < 0)
					{
						anyPending = true;
						break;
					}
				}
				if (!anyPending)
				{
					continue;
				}

				List<DirectoryEnumerator.Entry>? entries = DirectoryEnumerator.Enumerate(dirKvp.Key);
				if (entries == null)
				{
					continue;
				}
				foreach (DirectoryEnumerator.Entry entry in entries)
				{
					if ((entry.Attributes & FileAttributes.Directory) == 0 &&
						dirKvp.Value.Files.TryGetValue(entry.Name, out FileMeta? fileMeta) &&
						fileMeta.Used && fileMeta.Length < 0)
					{
						fileMeta.Length = entry.Size;
						fileMeta.LastWriteTimeUtc = entry.LastWriteTimeUtc;
					}
				}
			}
		}

		/// <summary>
		/// Load the output hash cache from a previous run.  Called on a background task while the
		/// manifest is parsed; must complete before RegisterSourceAndOutputs.
		/// </summary>
		/// <param name="cacheFile">Path of the output hash cache file</param>
		public void LoadCache(string cacheFile)
		{
			try
			{
				if (!File.Exists(cacheFile))
				{
					return;
				}

				using FileStream fs = File.OpenRead(cacheFile);
				using BinaryReader br = new(fs);

				if (br.ReadUInt16() != CacheFileVersion)
				{
					return;
				}

				while (true)
				{
					string dirName = br.ReadString();
					if (dirName.Length == 0)
					{
						break;
					}
					while (true)
					{
						string fileName = br.ReadString();
						if (fileName.Length == 0)
						{
							break;
						}
						FileMeta fileMeta = new()
						{
							Hash = new IoHash(br.ReadBytes(IoHash.NumBytes)),
							Length = br.Read7BitEncodedInt64(),
							LastWriteTimeUtc = DateTime.FromBinary(br.ReadInt64()),
						};
						_cachedOutputHashes.TryAdd(Path.Combine(dirName, fileName), fileMeta);
					}
				}
			}
			catch (Exception)
			{
				// A corrupt or truncated cache only costs re-hashing the output files
				_cachedOutputHashes.Clear();
			}
		}

		private async Task WorkerAsync()
		{
			ChannelReader<(string FilePath, object Meta, FileDirection Direction)> reader = _channel!.Reader;
			while (await reader.WaitToReadAsync())
			{
				while (reader.TryRead(out (string FilePath, object Meta, FileDirection Direction) job))
				{
					if (job.Meta is DirectoryMeta dirMeta)
					{
						EnsureParsedDirectory(job.FilePath, dirMeta, job.Direction);
						DecrementProducer();
					}
					else if (job.Meta is FileMeta fileMeta)
					{
						EnsureParsedFile(job.FilePath, fileMeta, job.Direction);
					}
				}
			}
		}

		private void DecrementProducer()
		{
			if (Interlocked.Decrement(ref _activeProducers) == 0)
			{
				_channel!.Writer.Complete();
			}
		}

		private DirectoryMeta? GetParsedDirectory(string dirName, FileDirection direction)
		{
			Dictionary<string, DirectoryMeta> directories = direction == FileDirection.Source ? _sourceDirectories : _outputDirectories;
			if (!directories.TryGetValue(dirName, out DirectoryMeta? dirMeta))
			{
				return null;
			}
			EnsureParsedDirectory(dirName, dirMeta, direction);
			return dirMeta;
		}

		private void EnsureParsedDirectory(string dirName, DirectoryMeta dirMeta, FileDirection direction)
		{
			dirMeta.Lock.EnterUpgradeableReadLock();
			try
			{
				if (dirMeta.Parsed)
				{
					return;
				}
				dirMeta.Lock.EnterWriteLock();
				try
				{
					if (dirMeta.Parsed)
					{
						return;
					}

					if (direction == FileDirection.Source)
					{
						// Source directories only track the registered files, queue a background read for each.
						// DirectoryItem/FileItem share their cache with UBT when UHT runs in-process, so this
						// usually costs no additional file system access at all.
						DirectoryItem dirItem = DirectoryItem.GetItemByPath(dirName);
						if (dirItem.Exists)
						{
							foreach (FileItem file in dirItem.EnumerateFiles())
							{
								if (dirMeta.Files.TryGetValue(file.Name, out FileMeta? fileMeta))
								{
									fileMeta.Length = file.Length;
									fileMeta.LastWriteTimeUtc = file.LastWriteTimeUtc;
									_channel?.Writer.TryWrite((file.FullName, fileMeta, direction));
								}
							}
						}
					}
					else
					{
						List<DirectoryEnumerator.Entry>? entries = DirectoryEnumerator.Enumerate(dirName);
						if (entries != null)
						{
							// The directory exists, writes to it can skip Directory.CreateDirectory
							_createdDirectories.TryAdd(dirName, 0);
							foreach (DirectoryEnumerator.Entry entry in entries)
							{
								if ((entry.Attributes & FileAttributes.Directory) != 0)
								{
									continue;
								}

								// Output directories track every existing file.  When the size and timestamp match the
								// cache from the previous run, the hash is already known and the file never gets read.
								string fullName = Path.Combine(dirName, entry.Name);
								if (_cachedOutputHashes.TryGetValue(fullName, out FileMeta? fileMeta))
								{
									if (entry.Size == fileMeta.Length && entry.LastWriteTimeUtc == fileMeta.LastWriteTimeUtc)
									{
										fileMeta.Handled = true;
										dirMeta.Files.Add(entry.Name, fileMeta);
										continue;
									}
									fileMeta.Hash = new IoHash();
								}
								else
								{
									fileMeta = new FileMeta();
								}

								fileMeta.Length = entry.Size;
								fileMeta.LastWriteTimeUtc = entry.LastWriteTimeUtc;
								dirMeta.Files.Add(entry.Name, fileMeta);
								_channel?.Writer.TryWrite((fullName, fileMeta, direction));
							}
						}
					}
					dirMeta.Parsed = true;
				}
				finally
				{
					dirMeta.Lock.ExitWriteLock();
				}
			}
			finally
			{
				dirMeta.Lock.ExitUpgradeableReadLock();
			}
		}

		private void EnsureParsedFile(string filePath, FileMeta fileMeta, FileDirection direction)
		{
			lock (fileMeta)
			{
				if (fileMeta.Handled)
				{
					return;
				}

				if (direction == FileDirection.Output)
				{
					Interlocked.Increment(ref _outputFilesHashed);
				}

				try
				{
					using FileStream fs = new(filePath, FileMode.Open, FileAccess.Read, FileShare.Read, 1, FileOptions.SequentialScan);
					using UhtRentedPoolBuffer<byte> byteBuffer = new((int)fs.Length);
					Span<byte> byteSpan = byteBuffer.Buffer.Memory.Span[..(int)fs.Length];
					fs.ReadExactly(byteSpan);

					Encoding encoding = FileUtils.GetEncoding(byteSpan, out int skipBytes);
					byteSpan = byteSpan[skipBytes..];

					int charCount = encoding.GetCharCount(byteSpan);
					char[] buffer = new char[charCount];
					encoding.GetChars(byteSpan, buffer);

					if (direction == FileDirection.Output)
					{
						fileMeta.Hash = IoHash.Compute<char>(buffer);
					}
					else
					{
						fileMeta.Contents = new StringView(new ReadOnlyMemory<char>(buffer, 0, charCount));
					}
				}
				catch (IOException)
				{
					fileMeta.Failed = true;
				}
				fileMeta.Handled = true;
			}
		}
		#endregion

		/// <summary>
		/// Read the given source file
		/// </summary>
		/// <param name="filePath">Full file path</param>
		/// <param name="contents">Contents of the file</param>
		/// <returns>True if the file was read, false if not</returns>
		private static bool ReadFile(string filePath, out StringView contents)
		{
			try
			{
				using FileStream? fs = TryOpenRead(filePath);
				if (fs == null)
				{
					contents = new StringView();
					return false;
				}

				int length = (int)fs.Length;
				using UhtRentedPoolBuffer<byte> byteBuffer = new(length);
				Span<byte> byteSpan = byteBuffer.Buffer.Memory.Span[..length];
				fs.ReadExactly(byteSpan);

				Encoding encoding = FileUtils.GetEncoding(byteSpan, out int skipBytes);
				byteSpan = byteSpan[skipBytes..];

				int charCount = encoding.GetCharCount(byteSpan);
				char[] initialBuffer = new char[charCount];
				encoding.GetChars(byteSpan, initialBuffer);
				contents = new StringView(new ReadOnlyMemory<char>(initialBuffer, 0, charCount));
				return true;
			}
			catch (IOException)
			{
				contents = new StringView();
				return false;
			}
		}

		/// <summary>
		/// Open a file for sequential reading without paying a separate File.Exists kernel round-trip
		/// or throwing FileNotFoundException when the file is missing.
		/// </summary>
		private static FileStream? TryOpenRead(string filePath)
		{
			if (String.IsNullOrEmpty(filePath))
			{
				return null;
			}

			if (OperatingSystem.IsWindows())
			{
				string openPath = filePath;
				if (openPath.Length >= 248 && !openPath.StartsWith(@"\\?\", StringComparison.Ordinal))
				{
					string fullPath = Path.GetFullPath(openPath);
					openPath = fullPath.StartsWith(@"\\", StringComparison.Ordinal)
						? @"\\?\UNC\" + fullPath[2..]
						: @"\\?\" + fullPath;
				}

				SafeFileHandle? handle = null;
				try
				{
					handle = CreateFileW(
						openPath,
						GenericRead,
						FileShareRead,
						IntPtr.Zero,
						OpenExisting,
						FileFlagSequentialScan,
						IntPtr.Zero);

					if (handle.IsInvalid)
					{
						int error = Marshal.GetLastWin32Error();
						if (error == ErrorAccessDenied && File.Exists(filePath))
						{
							throw new UnauthorizedAccessException($"Access to the path '{filePath}' is denied.");
						}
						return null;
					}

					FileStream stream = new(handle, FileAccess.Read, 1);
					handle = null;
					return stream;
				}
				finally
				{
					handle?.Dispose();
				}
			}

			// Exceptions are very expensive.  Don't bother trying to open the file if it doesn't exist
			if (!File.Exists(filePath))
			{
				return null;
			}

			return new FileStream(filePath, FileMode.Open, FileAccess.Read, FileShare.Read, 1, FileOptions.SequentialScan);
		}

		private const uint GenericRead = 0x80000000;
		private const uint FileShareRead = 0x00000001;
		private const uint OpenExisting = 3;
		private const uint FileFlagSequentialScan = 0x08000000;
		private const int ErrorAccessDenied = 5;

		[DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true, ExactSpelling = true)]
		private static extern SafeFileHandle CreateFileW(
			string fileName,
			uint desiredAccess,
			uint shareMode,
			IntPtr securityAttributes,
			uint creationDisposition,
			uint flagsAndAttributes,
			IntPtr templateFile);
	}
}

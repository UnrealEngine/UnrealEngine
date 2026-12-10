// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers;
using System.Formats.Tar;
using System.IO;
using System.IO.Pipelines;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;
using ZstdCompressionStream = ZstdSharp.CompressionStream;
using ZstdParameter = ZstdSharp.Unsafe.ZSTD_cParameter;

namespace EpicGames.Horde.Storage.Nodes
{
	/// <summary>
	/// Stream which writes a directory node tree as a zstd-compressed tar archive, generated dynamically
	/// </summary>
	class DirectoryNodeTarZstdStream : Stream
	{
		// Permissions matching those written by <see cref="DirectoryNodeZipStream"/>, so that both archive
		// formats extract with identical file modes.
		const UnixFileMode ExecutableMode = UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute
			| UnixFileMode.GroupRead | UnixFileMode.GroupWrite | UnixFileMode.GroupExecute
			| UnixFileMode.OtherRead | UnixFileMode.OtherExecute; // rwx rwx r-x

		const UnixFileMode DefaultMode = UnixFileMode.UserRead | UnixFileMode.UserWrite
			| UnixFileMode.GroupRead | UnixFileMode.GroupWrite
			| UnixFileMode.OtherRead; // rw- rw- r--

		readonly Pipe _pipe;
		readonly ILogger? _logger;
		readonly BackgroundTask _backgroundTask;

		long _position;
		ReadOnlySequence<byte> _current = ReadOnlySequence<byte>.Empty;
		bool _disposed;

		/// <inheritdoc/>
		public override bool CanRead => true;

		/// <inheritdoc/>
		public override bool CanSeek => false;

		/// <inheritdoc/>
		public override bool CanWrite => false;

		/// <inheritdoc/>
		public override long Length => throw new NotImplementedException();

		/// <inheritdoc/>
		public override long Position { get => _position; set => throw new NotImplementedException(); }

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="node">Root node to copy from</param>
		/// <param name="compressionLevel">Zstd compression level to use</param>
		/// <param name="windowLog">Base-2 log of the zstd match window size</param>
		/// <param name="workers">Number of zstd worker threads to use. Zero compresses on the calling thread.</param>
		/// <param name="filter">Filter for files to include in the archive</param>
		/// <param name="logger">Optional logger for debug tracing</param>
		public DirectoryNodeTarZstdStream(IBlobRef<DirectoryNode> node, int compressionLevel, int windowLog, int workers, FileFilter? filter, ILogger? logger)
		{
			_pipe = new Pipe();
			_backgroundTask = BackgroundTask.StartNew(ctx => CopyToPipeAsync(node, compressionLevel, windowLog, workers, filter, _pipe.Writer, logger, ctx));
			_logger = logger;
		}

		/// <inheritdoc/>
		protected override void Dispose(bool disposing)
		{
#pragma warning disable VSTHRD002
			if (disposing && !_disposed)
			{
				_disposed = true;
				try
				{
					// Release any unconsumed buffers before waiting for the producer. Otherwise a producer blocked
					// on pipe backpressure can never observe cancellation and disposal deadlocks.
					_pipe.Reader.Complete();
				}
				finally
				{
					_backgroundTask.DisposeAsync().AsTask().Wait();
				}
			}
#pragma warning restore VSTHRD002

			base.Dispose(disposing);
		}

		/// <inheritdoc/>
		public override async ValueTask DisposeAsync()
		{
			if (!_disposed)
			{
				_disposed = true;
				try
				{
					await _pipe.Reader.CompleteAsync();
				}
				finally
				{
					await _backgroundTask.DisposeAsync();
				}
			}

			await base.DisposeAsync();
		}

		/// <inheritdoc/>
		public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
		{
			ObjectDisposedException.ThrowIf(_disposed, this);

			while (_current.Length == 0)
			{
				ReadResult result = await _pipe.Reader.ReadAsync(cancellationToken);
				_current = result.Buffer;

				if (result.IsCompleted && _current.Length == 0)
				{
					// End the pipe read even though nothing was consumed. A pipe only allows one read to be
					// outstanding at a time, so without this a second read past the end of the stream would throw
					// rather than returning zero as the stream contract requires.
					_pipe.Reader.AdvanceTo(_current.Start);

					// Wait for the background thread to finish; it may error/have errored, and we want to re-throw on this thread before completing the read.
					await _backgroundTask.StopAsync(cancellationToken);

					// Observe a failure explicitly rather than relying on StopAsync, which only awaits the task
					// when it has not already completed. By the time the pipe reports completion the writer has
					// almost always finished, so a fault would otherwise be discarded and the caller would see a
					// cleanly truncated archive: disposing the tar writer and the compression stream on the way
					// out of the failure emits valid trailing blocks and a valid frame, so nothing downstream can
					// tell that files are missing.
					Task? writerTask = _backgroundTask.Task;
					if (writerTask != null && writerTask.IsFaulted)
					{
						await writerTask;
					}

					_logger?.LogDebug("Tar.zst file pipe was read to end");
					return 0;
				}
			}

			int initialSize = buffer.Length;
			while (buffer.Length > 0 && _current.Length > 0)
			{
				int copy = Math.Min(buffer.Length, _current.First.Length);
				_current.First.Slice(0, copy).CopyTo(buffer);
				_current = _current.Slice(copy);
				buffer = buffer.Slice(copy);
			}

			if (_current.Length == 0)
			{
				_pipe.Reader.AdvanceTo(_current.End);
			}

			int length = initialSize - buffer.Length;
			_position += length;
			return length;
		}

		static async Task CopyToPipeAsync(IBlobRef<DirectoryNode> node, int compressionLevel, int windowLog, int workers, FileFilter? filter, PipeWriter writer, ILogger? logger, CancellationToken cancellationToken)
		{
			// Disposal order below is significant. The tar writer has to emit its trailing blocks into the
			// compression stream, and the compression stream has to finalize its frame into the output stream,
			// before the pipe is completed. Getting this wrong produces a truncated archive which only fails
			// when a client tries to extract it.
			using Stream outputStream = writer.AsStream();

			await using (ZstdCompressionStream compressionStream = new(outputStream, compressionLevel, leaveOpen: true))
			{
				// All parameters have to be set before the first byte is written, otherwise zstd rejects them.
				compressionStream.SetParameter(ZstdParameter.ZSTD_c_enableLongDistanceMatching, 1);
				compressionStream.SetParameter(ZstdParameter.ZSTD_c_windowLog, windowLog);
				compressionStream.SetParameter(ZstdParameter.ZSTD_c_checksumFlag, 1);

				if (workers > 0)
				{
					compressionStream.SetParameter(ZstdParameter.ZSTD_c_nbWorkers, workers);
				}

				await using (TarWriter tarWriter = new(compressionStream, TarEntryFormat.Pax, leaveOpen: true))
				{
					await CopyFilesAsync(node, "", filter, tarWriter, logger, cancellationToken);
				}
			}
		}

		static async Task CopyFilesAsync(IBlobRef<DirectoryNode> directoryRef, string prefix, FileFilter? filter, TarWriter tarWriter, ILogger? logger, CancellationToken cancellationToken)
		{
			DirectoryNode directory = await directoryRef.ReadBlobAsync(cancellationToken);

			int numDirs = directory.Directories.Count;
			int numFiles = directory.Files.Count;

			int numCopiedDirs = 0;
			foreach (DirectoryEntry directoryEntry in directory.Directories)
			{
				string directoryPath = $"{prefix}{directoryEntry.Name}/";
				if (filter == null || filter.PossiblyMatches(directoryPath))
				{
					await CopyFilesAsync(directoryEntry.Handle, directoryPath, filter, tarWriter, logger, cancellationToken);
					numCopiedDirs++;
				}
			}

			int numCopiedFiles = 0;
			foreach (FileEntry fileEntry in directory.Files)
			{
				string filePath = $"{prefix}{fileEntry}";
				if (filter == null || filter.Matches(filePath))
				{
					PaxTarEntry entry = new(TarEntryType.RegularFile, filePath);
					entry.Mode = ((fileEntry.Flags & FileEntryFlags.Executable) != 0) ? ExecutableMode : DefaultMode;

					if ((fileEntry.Flags & FileEntryFlags.HasModTime) != 0)
					{
						entry.ModificationTime = new DateTimeOffset(DateTime.SpecifyKind(fileEntry.ModTime, DateTimeKind.Utc));
					}
					else
					{
						// Use a fixed timestamp rather than the current time, so that archives produced from the
						// same tree are deterministic.
						entry.ModificationTime = DateTimeOffset.UnixEpoch;
					}

					// The tar writer refuses an unseekable data stream when the archive stream is itself
					// unseekable, which the compression stream always is. The file length is known up front,
					// so wrap the forward-only content stream to satisfy that requirement.
					using (KnownLengthStream dataStream = new(fileEntry.OpenAsStream(), fileEntry.Length))
					{
						entry.DataStream = dataStream;
						await tarWriter.WriteEntryAsync(entry, cancellationToken);
					}

					numCopiedFiles++;
				}
			}

			logger?.LogDebug("Tar.zst file path {Prefix} has {NumCopiedDirectories}/{NumDirectories} directories, {NumCopiedFiles}/{NumFiles} files", prefix, numCopiedDirs, numDirs, numCopiedFiles, numFiles);
		}

		/// <inheritdoc/>
		public override void Flush()
		{
		}

#pragma warning disable VSTHRD002
		/// <inheritdoc/>
		public override int Read(byte[] buffer, int offset, int count) => ReadAsync(buffer.AsMemory(offset, count)).AsTask().Result;
#pragma warning restore VSTHRD002

		/// <inheritdoc/>
		public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();

		/// <inheritdoc/>
		public override void SetLength(long value) => throw new NotSupportedException();

		/// <inheritdoc/>
		public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();

		/// <summary>
		/// Adapter which presents a forward-only stream of known length as a seekable stream.
		/// </summary>
		/// <remarks>
		/// <see cref="TarWriter"/> requires <see cref="Stream.CanSeek"/> on an entry's data stream whenever the
		/// archive stream cannot seek, because it otherwise has no way to go back and patch the entry header.
		/// It does not actually reposition the data stream; it only queries <see cref="Stream.Length"/> and
		/// <see cref="Stream.Position"/> and then reads forwards. Only no-op seeks are therefore supported here.
		/// </remarks>
		sealed class KnownLengthStream : Stream
		{
			readonly Stream _inner;
			readonly long _length;
			long _position;

			/// <inheritdoc/>
			public override bool CanRead => true;

			/// <inheritdoc/>
			public override bool CanSeek => true;

			/// <inheritdoc/>
			public override bool CanWrite => false;

			/// <inheritdoc/>
			public override long Length => _length;

			/// <inheritdoc/>
			public override long Position
			{
				get => _position;
				set
				{
					if (value != _position)
					{
						throw new NotSupportedException($"Cannot seek within a forward-only stream (position {_position}, requested {value})");
					}
				}
			}

			public KnownLengthStream(Stream inner, long length)
			{
				_inner = inner;
				_length = length;
			}

			/// <inheritdoc/>
			public override int Read(byte[] buffer, int offset, int count)
				=> Read(new Span<byte>(buffer, offset, count));

			/// <inheritdoc/>
			public override int Read(Span<byte> buffer)
			{
				buffer = Clamp(buffer);
				if (buffer.Length == 0)
				{
					return 0;
				}

				int length = _inner.Read(buffer);
				Advance(length);
				return length;
			}

			/// <inheritdoc/>
			public override Task<int> ReadAsync(byte[] buffer, int offset, int count, CancellationToken cancellationToken)
				=> ReadAsync(buffer.AsMemory(offset, count), cancellationToken).AsTask();

			/// <inheritdoc/>
			public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
			{
				buffer = Clamp(buffer);
				if (buffer.Length == 0)
				{
					return 0;
				}

				int length = await _inner.ReadAsync(buffer, cancellationToken);
				Advance(length);
				return length;
			}

			// Never hand out more than the declared length, so that a source which turns out to be longer than
			// expected cannot desynchronize the archive from the entry header that was already written.
			Span<byte> Clamp(Span<byte> buffer)
			{
				long remaining = _length - _position;
				return (buffer.Length <= remaining) ? buffer : buffer.Slice(0, (int)remaining);
			}

			Memory<byte> Clamp(Memory<byte> buffer)
			{
				long remaining = _length - _position;
				return (buffer.Length <= remaining) ? buffer : buffer.Slice(0, (int)remaining);
			}

			void Advance(int length)
			{
				if (length == 0)
				{
					// The header for this entry has already been written with the declared length, so a short
					// source would produce a structurally invalid archive. Fail loudly instead.
					throw new EndOfStreamException($"Expected {_length} bytes from the source stream, but it ended after {_position}");
				}
				_position += length;
			}

			/// <inheritdoc/>
			public override void Flush()
			{
			}

			/// <inheritdoc/>
			public override long Seek(long offset, SeekOrigin origin)
			{
				long target = origin switch
				{
					SeekOrigin.Begin => offset,
					SeekOrigin.Current => _position + offset,
					SeekOrigin.End => _length + offset,
					_ => throw new ArgumentOutOfRangeException(nameof(origin))
				};

				if (target != _position)
				{
					throw new NotSupportedException($"Cannot seek within a forward-only stream (position {_position}, requested {target})");
				}
				return _position;
			}

			/// <inheritdoc/>
			public override void SetLength(long value) => throw new NotSupportedException();

			/// <inheritdoc/>
			public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();

			/// <inheritdoc/>
			protected override void Dispose(bool disposing)
			{
				if (disposing)
				{
					_inner.Dispose();
				}

				base.Dispose(disposing);
			}
		}
	}

	/// <summary>
	/// Extension methods for <see cref="DirectoryNodeTarZstdStream"/>
	/// </summary>
	public static class DirectoryNodeTarZstdStreamExtensions
	{
		/// <summary>
		/// Default zstd compression level used for tool archives. Level 12 combined with long-distance matching
		/// gives a substantially better ratio than deflate on trees containing several near-identical binaries,
		/// at a compression cost which is acceptable for a one-off.
		/// </summary>
		public const int DefaultCompressionLevel = 12;

		/// <summary>
		/// Default base-2 log of the zstd match window, giving a 128MB window.
		/// </summary>
		/// <remarks>
		/// This is also the largest window that standard zstd decoders accept without being passed an explicit
		/// memory limit, so archives written with a larger window cannot be extracted with a plain
		/// 'tar --zstd -xf'. Do not exceed it.
		/// </remarks>
		public const int DefaultWindowLog = 27;

		/// <summary>
		/// Maximum permitted value for the window log. See <see cref="DefaultWindowLog"/>.
		/// </summary>
		public const int MaxWindowLog = 27;

		/// <summary>
		/// Returns a stream containing the contents of this directory as a zstd-compressed tar archive
		/// </summary>
		/// <param name="directoryRef">The directory to archive</param>
		/// <param name="compressionLevel">Zstd compression level to use</param>
		/// <param name="windowLog">Base-2 log of the zstd match window size. May not exceed <see cref="MaxWindowLog"/>.</param>
		/// <param name="workers">Number of zstd worker threads to use. Zero compresses on the calling thread.</param>
		/// <param name="filter">Filter for files to include in the archive</param>
		/// <param name="logger">Logger for diagnostic output</param>
		/// <returns>Stream containing the archive data</returns>
		public static Stream AsTarZstdStream(this IBlobRef<DirectoryNode> directoryRef, int compressionLevel = DefaultCompressionLevel, int windowLog = DefaultWindowLog, int workers = 0, FileFilter? filter = null, ILogger? logger = null)
		{
			ArgumentOutOfRangeException.ThrowIfGreaterThan(windowLog, MaxWindowLog);
			ArgumentOutOfRangeException.ThrowIfNegative(workers);
			return new DirectoryNodeTarZstdStream(directoryRef, compressionLevel, windowLog, workers, filter, logger);
		}
	}
}

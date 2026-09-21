// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;

namespace Jupiter.DataStore;

/// <summary>Disposable replay payload storage. A spool has one writer, then one reader; it is never shared.</summary>
internal sealed class PartitionReplaySpool : IDisposable
{
	private static readonly Lock s_budgetLock = new();
	private static long s_reservedBytes;
	private static readonly HashSet<PartitionReplaySpool> s_activeSpools = new();
	private static List<AbandonedSpool> s_abandonedSpools = new();
	private readonly record struct AbandonedSpool(FileStream File, string Path, long ReservedBytes);
	private readonly long _maxBytes;
	private readonly long _processMaxBytes;
	private readonly ILogger _logger;
	private readonly string _path;
	private readonly FileStream _file;
	private readonly Stream _stream;
	private long _reservedBytes;
	private bool _disposed;

	public long BytesWritten { get; private set; }

	public static string GetDirectory(string tempPayloadRoot) => Path.GetFullPath(Path.Combine(tempPayloadRoot, "partition-rebuilds"));

	// The decorator is a test seam for partial reads and I/O faults; production uses the undecorated file adapter.
	internal PartitionReplaySpool(DiskBackedRebuildSettings settings, string tempPayloadRoot, ILogger logger, Func<Stream, Stream>? decorate = null)
	{
		if (!settings.HasValidLimits())
		{
			throw new InvalidOperationException("Disk-backed rebuilds require positive per-rebuild and process byte limits.");
		}
		_maxBytes = settings.MaxSpoolBytes;
		_processMaxBytes = settings.MaxConcurrentSpoolBytes;
		_logger = logger;
		RetryAbandonedCleanup(logger);
		string directory = GetDirectory(tempPayloadRoot);
		Directory.CreateDirectory(directory);
		_path = Path.Combine(directory, $"replay-{Guid.NewGuid():N}.spool");
		FileStreamOptions options = new()
		{
			Mode = FileMode.CreateNew,
			Access = FileAccess.ReadWrite,
			Share = FileShare.None,
			BufferSize = 64 * 1024,
			Options = FileOptions.Asynchronous | FileOptions.DeleteOnClose,
		};
		if (!OperatingSystem.IsWindows())
		{
			options.UnixCreateMode = UnixFileMode.UserRead | UnixFileMode.UserWrite;
		}
		_file = new FileStream(_path, options);
		try
		{
			_stream = new PositionalReadStream(_file);
			_stream = decorate?.Invoke(_stream) ?? _stream;
			lock (s_budgetLock)
			{
				s_activeSpools.Add(this);
			}
		}
		catch
		{
			try
			{
				_file.Dispose();
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to close replay spool {SpoolPath}", _path);
			}
			throw;
		}
	}

	public async ValueTask<long> AppendAsync(ReadOnlyMemory<byte> payload, CancellationToken token)
	{
		token.ThrowIfCancellationRequested();
		lock (s_budgetLock)
		{
			ObjectDisposedException.ThrowIf(_disposed, this);
			// A settings reload may leave attempts with different ceilings. Honor the smallest active one.
			long processLimit = _processMaxBytes;
			foreach (PartitionReplaySpool active in s_activeSpools)
			{
				processLimit = Math.Min(processLimit, active._processMaxBytes);
			}
			// Charge before issuing I/O, including bytes of a failed/partial append until disposal.
			if (payload.Length > _maxBytes - _reservedBytes || payload.Length > processLimit - s_reservedBytes)
			{
				throw new IOException("Partition replay spool byte budget exhausted.");
			}
			_reservedBytes += payload.Length;
			s_reservedBytes += payload.Length;
		}
		long offset = BytesWritten;
		await _stream.WriteAsync(payload, token);
		BytesWritten = checked(offset + payload.Length);
		return offset;
	}

	public Task FinishWritesAsync(CancellationToken token) => _stream.FlushAsync(token);

	/// <summary>Reads directly into the final snapshot slice; Stream.ReadExactlyAsync handles short reads and EOF.</summary>
	public async ValueTask ReadExactlyAsync(long offset, Memory<byte> destination, CancellationToken token)
	{
		token.ThrowIfCancellationRequested();
		_stream.Position = offset;
		await _stream.ReadExactlyAsync(destination, token);
	}

	public void Dispose()
	{
		lock (s_budgetLock)
		{
			if (_disposed)
			{
				return;
			}
			_disposed = true;
		}
		// Cleanup must not replace a replay/read failure or turn a completed private snapshot into a failed load.
		try
		{
			_stream.Dispose();
		}
		catch (Exception ex)
		{
			_logger.LogWarning(ex, "Failed to close replay spool {SpoolPath}", _path);
		}
		finally
		{
			bool cleanedUp = false;
			try
			{
				_file.Dispose();
				File.Delete(_path); // also covers platforms that defer DeleteOnClose unlinking
				cleanedUp = true;
			}
			catch (Exception ex)
			{
				_logger.LogWarning(ex, "Failed to delete replay spool {SpoolPath}", _path);
			}
			finally
			{
				lock (s_budgetLock)
				{
					// Keep unreclaimed bytes charged so repeated cleanup failures cannot overrun the disk allowance.
					if (cleanedUp)
					{
						s_reservedBytes -= _reservedBytes;
					}
					else
					{
						s_abandonedSpools.Add(new AbandonedSpool(_file, _path, _reservedBytes));
					}
					s_activeSpools.Remove(this);
				}
			}
		}
	}

	private static void RetryAbandonedCleanup(ILogger logger)
	{
		List<AbandonedSpool> abandoned;
		lock (s_budgetLock)
		{
			if (s_abandonedSpools.Count == 0)
			{
				return;
			}
			// Each retry has one owner; reservations stay charged while cleanup runs outside the lock.
			abandoned = s_abandonedSpools;
			s_abandonedSpools = new();
		}
		foreach (AbandonedSpool spool in abandoned)
		{
			try
			{
				spool.File.Dispose();
				File.Delete(spool.Path); // succeeds if normal temp cleanup already removed the file
			}
			catch (Exception ex)
			{
				lock (s_budgetLock)
				{
					s_abandonedSpools.Add(spool);
				}
				logger.LogWarning(ex, "Failed to reclaim abandoned replay spool {SpoolPath}", spool.Path);
				continue;
			}
			lock (s_budgetLock)
			{
				s_reservedBytes -= spool.ReservedBytes;
			}
		}
	}

	/// <summary>Buffered sequential appends followed by exact positional reads without read-ahead amplification.</summary>
	private sealed class PositionalReadStream(FileStream file) : Stream
	{
		private readonly FileStream _file = file;
		private long _position;
		public override bool CanRead => _file.CanRead;
		public override bool CanWrite => _file.CanWrite;
		public override bool CanSeek => _file.CanSeek;
		public override long Length => _file.Length;
		public override long Position
		{
			get => _position;
			set
			{
				ArgumentOutOfRangeException.ThrowIfNegative(value);
				_position = value;
			}
		}
		public override void Flush() => _file.Flush();
		public override Task FlushAsync(CancellationToken cancellationToken) => _file.FlushAsync(cancellationToken);
		public override void SetLength(long value)
		{
			_file.SetLength(value);
			Position = Math.Min(Position, value);
		}
		public override long Seek(long offset, SeekOrigin origin)
		{
			long position = origin switch
			{
				SeekOrigin.Begin => offset,
				SeekOrigin.Current => checked(Position + offset),
				SeekOrigin.End => checked(Length + offset),
				_ => throw new ArgumentOutOfRangeException(nameof(origin)),
			};
			if (position < 0)
			{
				throw new IOException("Cannot seek before the beginning of the replay spool.");
			}
			return Position = position;
		}
		public override int Read(byte[] buffer, int offset, int count)
		{
			ValidateBufferArguments(buffer, offset, count);
			int read = RandomAccess.Read(_file.SafeFileHandle, buffer.AsSpan(offset, count), Position);
			Position += read;
			return read;
		}
		public override void Write(byte[] buffer, int offset, int count)
		{
			if (_file.Position != Position)
			{
				_file.Position = Position;
			}
			_file.Write(buffer, offset, count);
			Position = _file.Position;
		}
		public override async ValueTask WriteAsync(ReadOnlyMemory<byte> buffer, CancellationToken cancellationToken = default)
		{
			if (_file.Position != Position)
			{
				_file.Position = Position;
			}
			await _file.WriteAsync(buffer, cancellationToken);
			Position = _file.Position;
		}
		public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
		{
			int read = await RandomAccess.ReadAsync(_file.SafeFileHandle, buffer, Position, cancellationToken);
			Position += read;
			return read;
		}
		protected override void Dispose(bool disposing)
		{
			if (disposing)
			{
				_file.Dispose();
			}
			base.Dispose(disposing);
		}
	}
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Extensions.Logging;

namespace Jupiter.DataStore;

/// <summary>Disposable replay payload storage. Reads and writes are serialized by its single owner; it is never shared.</summary>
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
	private readonly PositionalReadStream _adapter;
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
			BufferSize = 1, // The adapter batches small writes without FileStream's per-write synchronization.
			Options = FileOptions.Asynchronous | FileOptions.DeleteOnClose,
		};
		if (!OperatingSystem.IsWindows())
		{
			options.UnixCreateMode = UnixFileMode.UserRead | UnixFileMode.UserWrite;
		}
		_file = new FileStream(_path, options);
		try
		{
			_adapter = new PositionalReadStream(_file);
			_stream = _adapter;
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
				_adapter?.Dispose();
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
		// Reads and metadata updates may have moved the position since the last append.
		_stream.Position = offset;
		await _stream.WriteAsync(payload, token);
		BytesWritten = checked(offset + payload.Length);
		return offset;
	}

	/// <summary>Replaces bytes in the private spool without growing its charged extent.</summary>
	public async ValueTask OverwriteAsync(long offset, ReadOnlyMemory<byte> payload, CancellationToken token)
	{
		token.ThrowIfCancellationRequested();
		ObjectDisposedException.ThrowIf(_disposed, this);
		ArgumentOutOfRangeException.ThrowIfNegative(offset);
		if (offset > BytesWritten || payload.Length > BytesWritten - offset)
		{
			throw new ArgumentOutOfRangeException(nameof(payload), "Replacement must fit inside the staged bytes.");
		}
		_stream.Position = offset;
		await _stream.WriteAsync(payload, token);
	}

	public async Task FinishWritesAsync(CancellationToken token)
	{
		await _stream.FlushAsync(token);
		// Packing only needs the file; do not retain a write buffer throughout readback.
		_adapter.DiscardWriteBuffer();
	}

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
				// A fault-injecting decorator may throw before disposing the adapter.
				_adapter.Dispose();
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

	/// <summary>Buffered appends and exact positional reads without read-ahead amplification; reads flush pending writes.</summary>
	private sealed class PositionalReadStream(FileStream file) : Stream
	{
		private const int WriteBufferSize = 1024 * 1024;
		private const int DirectWriteThreshold = 64 * 1024;
		private readonly FileStream _file = file;
		private byte[]? _writeBuffer;
		private int _bufferedBytes;
		private long _bufferOffset;
		private long _position;
		public override bool CanRead => _file.CanRead;
		public override bool CanWrite => _file.CanWrite;
		public override bool CanSeek => _file.CanSeek;
		public override long Length => _bufferedBytes == 0 ? _file.Length : Math.Max(_file.Length, _bufferOffset + _bufferedBytes);
		public override long Position
		{
			get => _position;
			set
			{
				ArgumentOutOfRangeException.ThrowIfNegative(value);
				_position = value;
			}
		}
		public override void Flush()
		{
			ObjectDisposedException.ThrowIf(!_file.CanWrite, this);
			if (_bufferedBytes > 0)
			{
				RandomAccess.Write(_file.SafeFileHandle, _writeBuffer.AsSpan(0, _bufferedBytes), _bufferOffset);
				_bufferedBytes = 0;
			}
		}
		public override Task FlushAsync(CancellationToken cancellationToken) => FlushBufferAsync(cancellationToken).AsTask();
		private async ValueTask FlushBufferAsync(CancellationToken cancellationToken)
		{
			cancellationToken.ThrowIfCancellationRequested();
			ObjectDisposedException.ThrowIf(!_file.CanWrite, this);
			if (_bufferedBytes > 0)
			{
				await RandomAccess.WriteAsync(_file.SafeFileHandle, _writeBuffer.AsMemory(0, _bufferedBytes), _bufferOffset, cancellationToken);
				_bufferedBytes = 0;
			}
		}
		public override void SetLength(long value)
		{
			ArgumentOutOfRangeException.ThrowIfNegative(value);
			Flush();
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
			Flush();
			int read = RandomAccess.Read(_file.SafeFileHandle, buffer.AsSpan(offset, count), Position);
			Position += read;
			return read;
		}
		public override void Write(byte[] buffer, int offset, int count)
		{
			ValidateBufferArguments(buffer, offset, count);
			ObjectDisposedException.ThrowIf(!_file.CanWrite, this);
			if (count >= DirectWriteThreshold)
			{
				Flush();
				RandomAccess.Write(_file.SafeFileHandle, buffer.AsSpan(offset, count), Position);
				Position += count;
				return;
			}
			while (count > 0)
			{
				if (Position != _bufferOffset + _bufferedBytes)
				{
					Flush();
				}
				if (_bufferedBytes == 0)
				{
					_bufferOffset = Position;
				}
				_writeBuffer ??= ArrayPool<byte>.Shared.Rent(WriteBufferSize);
				int size = Math.Min(count, WriteBufferSize - _bufferedBytes);
				buffer.AsSpan(offset, size).CopyTo(_writeBuffer.AsSpan(_bufferedBytes));
				_bufferedBytes += size;
				Position += size;
				offset += size;
				count -= size;
				if (_bufferedBytes == WriteBufferSize)
				{
					Flush();
				}
			}
		}
		public override async ValueTask WriteAsync(ReadOnlyMemory<byte> buffer, CancellationToken cancellationToken = default)
		{
			cancellationToken.ThrowIfCancellationRequested();
			ObjectDisposedException.ThrowIf(!_file.CanWrite, this);
			// Preserve the old direct-write threshold, avoiding copies of large records into the larger buffer.
			if (buffer.Length >= DirectWriteThreshold)
			{
				await FlushBufferAsync(cancellationToken);
				await RandomAccess.WriteAsync(_file.SafeFileHandle, buffer, Position, cancellationToken);
				Position += buffer.Length;
				return;
			}
			while (!buffer.IsEmpty)
			{
				if (Position != _bufferOffset + _bufferedBytes)
				{
					await FlushBufferAsync(cancellationToken);
				}
				if (_bufferedBytes == 0)
				{
					_bufferOffset = Position;
				}
				_writeBuffer ??= ArrayPool<byte>.Shared.Rent(WriteBufferSize);
				int size = Math.Min(buffer.Length, WriteBufferSize - _bufferedBytes);
				buffer.Span[..size].CopyTo(_writeBuffer.AsSpan(_bufferedBytes));
				_bufferedBytes += size;
				Position += size;
				buffer = buffer[size..];
				if (_bufferedBytes == WriteBufferSize)
				{
					await FlushBufferAsync(cancellationToken);
				}
			}
		}
		public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
		{
			await FlushBufferAsync(cancellationToken);
			int read = await RandomAccess.ReadAsync(_file.SafeFileHandle, buffer, Position, cancellationToken);
			Position += read;
			return read;
		}
		public void DiscardWriteBuffer()
		{
			byte[]? buffer = _writeBuffer;
			_writeBuffer = null;
			_bufferedBytes = 0;
			if (buffer != null)
			{
				ArrayPool<byte>.Shared.Return(buffer);
			}
		}
		protected override void Dispose(bool disposing)
		{
			if (disposing)
			{
				// The spool is private and DeleteOnClose; failed builds can discard unflushed bytes.
				DiscardWriteBuffer();
				_file.Dispose();
			}
			base.Dispose(disposing);
		}
	}
}

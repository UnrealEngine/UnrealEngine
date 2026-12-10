// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;

namespace Jupiter.Implementation;

/// <summary>
/// Seekable download whose part buffers remain rented until the stream is disposed.
/// </summary>
internal sealed class PooledDownloadStream : Stream
{
	private readonly ArrayPool<byte> _pool;
	private byte[][]? _parts;
	private ReadOnlySequence<byte> _source;
	private ReadOnlySequence<byte> _remaining;
	private long _position;

	/// <summary>Ownership transfers only when construction succeeds.</summary>
	public PooledDownloadStream(byte[][] parts, int[] lengths, ArrayPool<byte> pool)
	{
		ReadOnlySequenceBuilder<byte> builder = new ReadOnlySequenceBuilder<byte>();
		for (int i = 0; i < parts.Length; i++)
		{
			builder.Append(parts[i].AsMemory(0, lengths[i]));
		}
		_source = builder.Construct();
		_remaining = _source;
		_pool = pool;
		_parts = parts;
	}

	public override bool CanRead => _parts != null;
	public override bool CanSeek => _parts != null;
	public override bool CanWrite => false;
	public override long Length
	{
		get
		{
			ObjectDisposedException.ThrowIf(_parts == null, this);
			return _source.Length;
		}
	}

	public override long Position
	{
		get
		{
			ObjectDisposedException.ThrowIf(_parts == null, this);
			return _position;
		}
		set
		{
			ObjectDisposedException.ThrowIf(_parts == null, this);
			ArgumentOutOfRangeException.ThrowIfNegative(value);
			_remaining = _source.Slice(Math.Min(value, _source.Length));
			_position = value;
		}
	}

	public override int Read(Span<byte> buffer)
	{
		ObjectDisposedException.ThrowIf(_parts == null, this);
		int count = (int)Math.Min(buffer.Length, _remaining.Length);
		_remaining.Slice(0, count).CopyTo(buffer);
		_remaining = _remaining.Slice(count);
		_position += count;
		return count;
	}

	public override int Read(byte[] buffer, int offset, int count)
	{
		ValidateBufferArguments(buffer, offset, count);
		return Read(buffer.AsSpan(offset, count));
	}

	public override int ReadByte()
	{
		Span<byte> buffer = stackalloc byte[1];
		return Read(buffer) == 0 ? -1 : buffer[0];
	}

	public override ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
	{
		return cancellationToken.IsCancellationRequested
			? ValueTask.FromCanceled<int>(cancellationToken)
			: ValueTask.FromResult(Read(buffer.Span));
	}

	public override Task<int> ReadAsync(byte[] buffer, int offset, int count, CancellationToken cancellationToken)
	{
		ValidateBufferArguments(buffer, offset, count);
		return ReadAsync(buffer.AsMemory(offset, count), cancellationToken).AsTask();
	}

	public override long Seek(long offset, SeekOrigin origin)
	{
		long position = origin switch
		{
			SeekOrigin.Begin => offset,
			SeekOrigin.Current => checked(Position + offset),
			SeekOrigin.End => checked(Length + offset),
			_ => throw new ArgumentOutOfRangeException(nameof(origin))
		};
		if (position < 0)
		{
			throw new IOException("Cannot seek before the beginning of the download.");
		}
		Position = position;
		return position;
	}

	protected override void Dispose(bool disposing)
	{
		if (disposing)
		{
			byte[][]? parts = Interlocked.Exchange(ref _parts, null);
			_source = default;
			_remaining = default;
			if (parts != null)
			{
				foreach (byte[] part in parts)
				{
					_pool.Return(part);
				}
			}
		}
		base.Dispose(disposing);
	}

	public override void Flush() => ObjectDisposedException.ThrowIf(_parts == null, this);
	public override void SetLength(long value) => throw new NotSupportedException();
	public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
}

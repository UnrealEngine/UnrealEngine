// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Win32.SafeHandles;

namespace EpicGames.ParallelZip;

/// <summary>
/// Appends to the output file, batching the small writes and letting the large ones through untouched.
/// </summary>
/// <remarks>
/// Every entry costs at least three writes: its local header, its data, and the patch that fills in the header's CRC and
/// compressed size once they are known. Issued straight to the file those are three syscalls per entry, which is nothing
/// against a four megabyte block but dominates an archive of small files; at 350,000 entries it measured 31us each.
/// Batching them into one buffer brought that to 13us.
///
/// Block payloads are written straight through rather than copied, because for those the syscall is already amortised
/// over megabytes and the extra copy would cost more than it saves. A header patch usually lands in bytes that are still
/// in the buffer, in which case it costs nothing at all.
/// </remarks>
internal sealed class ZipOutputBuffer : IAsyncDisposable
{
	public ZipOutputBuffer(SafeFileHandle handle, int capacity = 4 * 1024 * 1024)
	{
		ArgumentOutOfRangeException.ThrowIfLessThan(capacity, 64);

		_handle = handle;
		_buffer = new byte[capacity];
		_passThroughSize = capacity / 4;
	}

	/// <summary>
	/// Offset in the file that the next byte written will land at.
	/// </summary>
	public long Position => _bufferStart + _length;

	/// <param name="data">Bytes to append</param>
	/// <param name="cancellationToken">Cancellation token for the operation</param>
	public async ValueTask WriteAsync(ReadOnlyMemory<byte> data, CancellationToken cancellationToken)
	{
		if (data.Length >= _passThroughSize)
		{
			await FlushAsync(cancellationToken);
			await RandomAccess.WriteAsync(_handle, data, _bufferStart, cancellationToken);
			_bufferStart += data.Length;
			return;
		}

		if (data.Length > _buffer.Length - _length)
		{
			await FlushAsync(cancellationToken);
		}

		data.Span.CopyTo(_buffer.AsSpan(_length));
		_length += data.Length;
	}

	/// <summary>
	/// Overwrites bytes that have already been appended.
	/// </summary>
	/// <remarks>
	/// Because <see cref="WriteAsync"/> never splits a single call across a flush, and a local header is written by one call,
	/// the range being patched is always either wholly still in the buffer or wholly on disk.
	/// </remarks>
	/// <param name="offset">Offset in the file to patch</param>
	/// <param name="data">Replacement bytes</param>
	/// <param name="cancellationToken">Cancellation token for the operation</param>
	public ValueTask PatchAsync(long offset, ReadOnlyMemory<byte> data, CancellationToken cancellationToken)
	{
		if (offset >= _bufferStart)
		{
			if (offset + data.Length > Position)
			{
				throw new ArgumentOutOfRangeException(nameof(offset), offset, "Cannot patch past the end of the output");
			}

			// Still resident, so this is a memcpy and completes without ever touching the file.
			data.Span.CopyTo(_buffer.AsSpan((int)(offset - _bufferStart)));
			return ValueTask.CompletedTask;
		}

		if (offset + data.Length > _bufferStart)
		{
			throw new ArgumentOutOfRangeException(nameof(offset), offset, "Cannot patch a range that straddles the buffered region");
		}

		return RandomAccess.WriteAsync(_handle, data, offset, cancellationToken);
	}

	/// <param name="cancellationToken">Cancellation token for the operation</param>
	public async ValueTask FlushAsync(CancellationToken cancellationToken)
	{
		if (_length > 0)
		{
			await RandomAccess.WriteAsync(_handle, _buffer.AsMemory(0, _length), _bufferStart, cancellationToken);
			_bufferStart += _length;
			_length = 0;
		}
	}

	/// <summary>
	/// Drops anything still buffered without writing it. Committing is <see cref="FlushAsync"/>'s job, and callers must
	/// call it.
	/// </summary>
	/// <remarks>
	/// Disposal deliberately does not flush. Because the writer flushes explicitly once the archive is complete, a buffer
	/// that still holds data at disposal is one whose archive is being abandoned, and the file is about to be deleted. So
	/// flushing here could only write megabytes to a doomed file, and worse, it would do so while an exception is
	/// propagating: a failure from that write would surface in place of the one that stopped the archive. That matters
	/// most in exactly the case it is most likely, a volume that has run out of space, where the abandoning failure was a
	/// failed write on this same handle and the flush would fail the same way.
	/// </remarks>
	public ValueTask DisposeAsync()
	{
		_length = 0;
		return ValueTask.CompletedTask;
	}

	private readonly SafeFileHandle _handle;
	private readonly byte[] _buffer;

	private readonly int _passThroughSize;

	/// <summary>Offset in the file that the first byte of the buffer corresponds to.</summary>
	private long _bufferStart;

	private int _length;
}

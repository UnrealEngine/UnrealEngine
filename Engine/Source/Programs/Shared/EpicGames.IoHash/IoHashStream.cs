// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;

namespace EpicGames.Core
{
	/// <summary>
	/// Read-through stream which computes the <see cref="IoHash"/> and length of the data passing through it.
	/// </summary>
	/// <remarks>
	/// Useful when data has to be handed to a consumer that reads it exactly once (uploading to a storage backend,
	/// for example) but the hash and length of that data are also required. Wrapping the source stream in this class
	/// avoids having to buffer the data or read it a second time.
	/// </remarks>
	public sealed class IoHashStream : Stream
	{
		const int MultiThreadedSize = 1024 * 1024;

		readonly Stream _inner;
		readonly bool _leaveOpen;

		Blake3.Hasher _hasher;
		long _position;
		IoHash? _hash;
		bool _disposed;

		/// <summary>
		/// Number of bytes that have been read from the inner stream so far.
		/// </summary>
		public long BytesRead => _position;

		/// <summary>
		/// Hash of the data read from the inner stream so far. Reading further data after querying this property
		/// will change the value returned by subsequent calls. Remains available after disposal, since the hash is
		/// finalized on the way out.
		/// </summary>
		public IoHash Hash
		{
			get
			{
				if (_hash == null)
				{
					ObjectDisposedException.ThrowIf(_disposed, this);
					_hash = IoHash.FromBlake3(_hasher);
				}
				return _hash.Value;
			}
		}

		/// <inheritdoc/>
		public override bool CanRead => true;

		/// <inheritdoc/>
		public override bool CanSeek => false;

		/// <inheritdoc/>
		public override bool CanWrite => false;

		/// <inheritdoc/>
		public override long Length => throw new NotSupportedException();

		/// <inheritdoc/>
		public override long Position { get => _position; set => throw new NotSupportedException(); }

		/// <summary>
		/// Constructor
		/// </summary>
		/// <param name="inner">Stream to read data from</param>
		/// <param name="leaveOpen">Whether to leave the inner stream open when this stream is disposed</param>
		public IoHashStream(Stream inner, bool leaveOpen = false)
		{
			ArgumentNullException.ThrowIfNull(inner);

			_inner = inner;
			_leaveOpen = leaveOpen;
			_hasher = Blake3.Hasher.New();
		}

		/// <inheritdoc/>
		public override int Read(byte[] buffer, int offset, int count)
		{
			int length = _inner.Read(buffer, offset, count);
			Update(new ReadOnlySpan<byte>(buffer, offset, length));
			return length;
		}

		/// <inheritdoc/>
		public override int Read(Span<byte> buffer)
		{
			int length = _inner.Read(buffer);
			Update(buffer.Slice(0, length));
			return length;
		}

		/// <inheritdoc/>
		public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
		{
			int length = await _inner.ReadAsync(buffer, cancellationToken);
			Update(buffer.Span.Slice(0, length));
			return length;
		}

		/// <inheritdoc/>
		public override async Task<int> ReadAsync(byte[] buffer, int offset, int count, CancellationToken cancellationToken)
		{
			int length = await _inner.ReadAsync(buffer.AsMemory(offset, count), cancellationToken);
			Update(new ReadOnlySpan<byte>(buffer, offset, length));
			return length;
		}

		void Update(ReadOnlySpan<byte> data)
		{
			if (data.Length == 0)
			{
				return;
			}

			// Any previously computed hash no longer covers all of the data that has been read
			_hash = null;

			if (data.Length < MultiThreadedSize)
			{
				_hasher.Update(data);
			}
			else
			{
				_hasher.UpdateWithJoin(data);
			}

			_position += data.Length;
		}

		/// <inheritdoc/>
		public override void Flush()
		{
		}

		/// <inheritdoc/>
		public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();

		/// <inheritdoc/>
		public override void SetLength(long value) => throw new NotSupportedException();

		/// <inheritdoc/>
		public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();

		/// <inheritdoc/>
		protected override void Dispose(bool disposing)
		{
			if (disposing && !_disposed)
			{
				// Finalize the hash before releasing the hasher, so it stays available after disposal of the source
				_hash ??= IoHash.FromBlake3(_hasher);
				_hasher.Dispose();
				_disposed = true;

				if (!_leaveOpen)
				{
					_inner.Dispose();
				}
			}

			base.Dispose(disposing);
		}

		/// <inheritdoc/>
		public override async ValueTask DisposeAsync()
		{
			if (!_disposed)
			{
				_hash ??= IoHash.FromBlake3(_hasher);
				_hasher.Dispose();
				_disposed = true;

				if (!_leaveOpen)
				{
					await _inner.DisposeAsync();
				}
			}

			await base.DisposeAsync();
		}
	}
}

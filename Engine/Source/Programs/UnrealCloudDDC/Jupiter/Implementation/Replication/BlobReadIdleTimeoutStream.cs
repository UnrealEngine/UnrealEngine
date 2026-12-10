// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Threading;
using System.Threading.Tasks;

namespace Jupiter.Implementation;

/// <summary>Owns a response body stream and bounds each pending read.</summary>
internal sealed class BlobReadIdleTimeoutStream : Stream
{
	private readonly Stream _inner;
	private readonly TimeSpan _timeout;
	private readonly CancellationToken _operationToken;
	private readonly TimeProvider _timeProvider;
	private bool _timedOut;
	private bool _disposed;

	public long BytesRead { get; private set; }

	public BlobReadIdleTimeoutStream(Stream inner, TimeSpan timeout, CancellationToken cancellationToken)
		: this(inner, timeout, TimeProvider.System, cancellationToken)
	{
	}

	internal BlobReadIdleTimeoutStream(Stream inner, TimeSpan timeout, TimeProvider timeProvider, CancellationToken cancellationToken)
	{
		_inner = inner;
		_timeout = timeout;
		_operationToken = cancellationToken;
		_timeProvider = timeProvider;
	}

	public override async ValueTask<int> ReadAsync(Memory<byte> buffer, CancellationToken cancellationToken = default)
	{
		_operationToken.ThrowIfCancellationRequested();
		cancellationToken.ThrowIfCancellationRequested();
		if (_timedOut)
		{
			throw new BlobReadIdleTimeoutException(_timeout, BytesRead);
		}
		if (buffer.IsEmpty)
		{
			return 0;
		}

		// A queued timeout callback must only cancel the read that armed it.
		using CancellationTokenSource readCancellation = new(_timeout, _timeProvider);
		await using CancellationTokenRegistration operationRegistration = _operationToken.Register(static state => ((CancellationTokenSource)state!).Cancel(), readCancellation);
		await using CancellationTokenRegistration readRegistration = cancellationToken.Register(static state => ((CancellationTokenSource)state!).Cancel(), readCancellation);
		int count;
		try
		{
			// Await the actual read even if cancellation is ignored; its buffer must remain owned until it settles.
			count = await _inner.ReadAsync(buffer, readCancellation.Token);
			BytesRead += count;
		}
		catch (Exception exception) when (readCancellation.IsCancellationRequested)
		{
			_operationToken.ThrowIfCancellationRequested();
			cancellationToken.ThrowIfCancellationRequested();
			_timedOut = true;
			throw new BlobReadIdleTimeoutException(_timeout, BytesRead, exception);
		}

		_operationToken.ThrowIfCancellationRequested();
		cancellationToken.ThrowIfCancellationRequested();
		if (readCancellation.IsCancellationRequested)
		{
			_timedOut = true;
			throw new BlobReadIdleTimeoutException(_timeout, BytesRead);
		}
		return count;
	}

	public override Task<int> ReadAsync(byte[] buffer, int offset, int count, CancellationToken cancellationToken)
		=> ReadAsync(buffer.AsMemory(offset, count), cancellationToken).AsTask();

	protected override void Dispose(bool disposing)
	{
		if (disposing && !_disposed)
		{
			_disposed = true;
			_inner.Dispose();
		}
		base.Dispose(disposing);
	}

	public override async ValueTask DisposeAsync()
	{
		if (!_disposed)
		{
			_disposed = true;
			await _inner.DisposeAsync();
		}
		await base.DisposeAsync();
	}

	// Stream.CopyToAsync uses the monitored ReadAsync overload above.
	public override bool CanRead => true;
	public override bool CanSeek => false;
	public override bool CanWrite => false;
	public override long Length => throw new NotSupportedException();
	public override long Position { get => throw new NotSupportedException(); set => throw new NotSupportedException(); }
	public override int Read(byte[] buffer, int offset, int count) => throw new NotSupportedException();
	public override void Flush() => throw new NotSupportedException();
	public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();
	public override void SetLength(long value) => throw new NotSupportedException();
	public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
}

internal sealed class BlobReadIdleTimeoutException(TimeSpan timeout, long bytesRead, Exception? innerException = null)
	: TimeoutException($"Blob response body read was idle for {timeout} after receiving {bytesRead} bytes.", innerException);

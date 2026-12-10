// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;

namespace EpicGames.ParallelZip.Tests;

/// <summary>
/// A read-only pass through that hands out a single byte at a time and counts what was taken.
/// Allows measuring how long a compressed stream actually was.
/// </summary>
/// <param name="inner">Stream to read from</param>
internal sealed class CountingStream(Stream inner) : Stream
{
	public long BytesRead { get; private set; }

	public override bool CanRead => true;

	public override bool CanSeek => false;

	public override bool CanWrite => false;

	public override long Length => inner.Length;

	public override long Position { get => inner.Position; set => throw new NotSupportedException(); }

	public override int Read(byte[] buffer, int offset, int count)
	{
		int read = inner.Read(buffer, offset, Math.Min(count, 1));
		BytesRead += read;
		return read;
	}

	public override void Flush()
	{
	}

	public override long Seek(long offset, SeekOrigin origin) => throw new NotSupportedException();

	public override void SetLength(long value) => throw new NotSupportedException();

	public override void Write(byte[] buffer, int offset, int count) => throw new NotSupportedException();
}

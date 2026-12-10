// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.ParallelZip.Tests;

/// <summary>
/// Pins the behaviour of <see cref="DeflateStream"/> that the zip writer relies on but which the framework does not
/// document. These test the runtime rather than our own code.
/// </summary>
[TestClass]
public class DeflateStreamAssumptionsTests
{
	/// <summary>
	/// The writer compresses each block separately and relies on Flush performing a sync flush, which byte aligns the
	/// deflate stream without terminating it, so that blocks concatenate into one valid stream. Nothing in the framework's
	/// contract promises this. If a future runtime made Flush a no-op, every multi-block entry would silently become
	/// corrupt; the end to end tests would catch that, but this says why.
	/// </summary>
	[TestMethod]
	public void FlushByteAlignsWithoutTerminatingTheStream()
	{
		byte[] first = Encoding.UTF8.GetBytes(String.Concat(Enumerable.Repeat("the quick brown fox ", 500)));
		byte[] second = Encoding.UTF8.GetBytes(String.Concat(Enumerable.Repeat("jumps over the lazy dog ", 500)));

		using MemoryStream combined = new();

		// A non-final block: flush to byte align, record the length, then discard whatever disposing appends.
		using (MemoryStream block = new())
		{
			DeflateStream stream = new(block, CompressionLevel.Fastest, leaveOpen: true);
			stream.Write(first);
			stream.Flush();
			long length = block.Length;
			stream.Dispose();
			combined.Write(block.GetBuffer(), 0, (int)length);
		}

		// The final block ends the stream.
		using (MemoryStream block = new())
		{
			using (DeflateStream stream = new(block, CompressionLevel.Fastest, leaveOpen: true))
			{
				stream.Write(second);
			}
			combined.Write(block.GetBuffer(), 0, (int)block.Length);
		}

		combined.Position = 0;
		using MemoryStream inflated = new();
		using (DeflateStream stream = new(combined, CompressionMode.Decompress))
		{
			stream.CopyTo(inflated);
		}

		CollectionAssert.AreEqual(first.Concat(second).ToArray(), inflated.ToArray());
	}
}

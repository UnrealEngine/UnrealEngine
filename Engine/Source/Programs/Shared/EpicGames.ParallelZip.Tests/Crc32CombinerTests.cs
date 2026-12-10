// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO.Hashing;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.ParallelZip.Tests;

[TestClass]
public class Crc32CombinerTests
{
	[TestMethod]
	public void CombineAcrossManyBlocksMatchesWholeBufferHash()
	{
		byte[] data = new byte[40_009];
		new Random().NextBytes(data);

		uint expected = Crc32.HashToUInt32(data);

		foreach (int blockSize in new[] { 1, 2, 3, 7, 97, 1000, 1024, 4096, 40_008, 40_009, 65_536 })
		{
			int blocks = (data.Length + blockSize - 1) / blockSize;
			Assert.AreEqual(expected, FoldInBlocks(data, blockSize), $"Fold over {blocks} blocks of {blockSize} bytes disagreed with the whole buffer");
		}
	}

	[TestMethod]
	public void CombineAcrossRandomlySizedBlocksMatchesWholeBufferHash()
	{
		byte[] data = new byte[100_000];
		Random random = new();
		random.NextBytes(data);

		uint expected = Crc32.HashToUInt32(data);

		for (int attempt = 0; attempt < 20; attempt++)
		{
			uint crc = 0;
			int offset = 0;
			int blocks = 0;

			while (offset < data.Length)
			{
				int length = Math.Min(random.Next(1, 8192), data.Length - offset);
				uint blockCrc = Crc32.HashToUInt32(data.AsSpan(offset, length));
				crc = offset == 0 ? blockCrc : Crc32Combiner.Combine(crc, blockCrc, length);
				offset += length;
				blocks++;
			}

			Assert.AreEqual(expected, crc, $"Fold over {blocks} irregular blocks disagreed with the whole buffer on attempt {attempt}");
		}
	}

	[TestMethod]
	public void CombineTwoBlocksMatchesWholeBufferHash()
	{
		byte[] data = new byte[100_000];
		new Random().NextBytes(data);

		// Check for off-by-one in the values.
		foreach (int split in new[] { 1, 2, 999, 50_000, 99_998, 99_999 })
		{
			uint first = Crc32.HashToUInt32(data.AsSpan(0, split));
			uint second = Crc32.HashToUInt32(data.AsSpan(split));
			uint combined = Crc32Combiner.Combine(first, second, data.Length - split);

			Assert.AreEqual(Crc32.HashToUInt32(data), combined, $"Combine failed at split {split}");
		}
	}

	[TestMethod]
	public void CombineWithEmptySecondBlockIsIdentity()
	{
		byte[] data = new byte[4096];
		new Random().NextBytes(data);

		uint crc = Crc32.HashToUInt32(data);
		Assert.AreEqual(crc, Crc32Combiner.Combine(crc, 0, 0));
	}

	private static uint FoldInBlocks(ReadOnlySpan<byte> data, int blockSize)
	{
		uint crc = 0;
		for (int offset = 0; offset < data.Length; offset += blockSize)
		{
			int length = Math.Min(blockSize, data.Length - offset);
			uint blockCrc = Crc32.HashToUInt32(data.Slice(offset, length));
			crc = offset == 0 ? blockCrc : Crc32Combiner.Combine(crc, blockCrc, length);
		}
		return crc;
	}
}

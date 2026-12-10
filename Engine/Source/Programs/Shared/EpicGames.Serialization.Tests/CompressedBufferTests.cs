// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Buffers.Binary;
using System.IO;
using System.Threading.Tasks;
using EpicGames.Compression;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Serialization.Tests
{
	[TestClass]
	public class CompressedBufferTests
	{
		[TestMethod]
		public async Task MixedCompressedAndStoredBlocksAsync()
		{
			const int BlockSize = 256 * 1024;
			byte[] input = new byte[2 * BlockSize + 255];
			new Random(12345).NextBytes(input.AsSpan(BlockSize));
			using MemoryStream encoded = new();
			IoHash hash = CompressedBuffer.CompressContent(encoded, OodleCompressorType.Mermaid, OodleCompressionLevel.Normal, input);
			Assert.AreEqual(IoHash.Compute(input), hash);
			byte[] bytes = encoded.ToArray();
			Assert.AreEqual(3u, BinaryPrimitives.ReadUInt32BigEndian(bytes.AsSpan(12)));
			Assert.AreEqual((ulong)input.Length, BinaryPrimitives.ReadUInt64BigEndian(bytes.AsSpan(16)));
			Assert.AreEqual((ulong)bytes.Length, BinaryPrimitives.ReadUInt64BigEndian(bytes.AsSpan(24)));

			uint firstSize = BinaryPrimitives.ReadUInt32BigEndian(bytes.AsSpan(64));
			Assert.IsTrue(firstSize > 0 && firstSize < BlockSize);
			Assert.AreEqual((uint)BlockSize, BinaryPrimitives.ReadUInt32BigEndian(bytes.AsSpan(68)));
			Assert.AreEqual(255u, BinaryPrimitives.ReadUInt32BigEndian(bytes.AsSpan(72)));
			Assert.IsTrue(bytes.AsSpan(76 + (int)firstSize).SequenceEqual(input.AsSpan(BlockSize)));

			encoded.Position = 0;
			using MemoryStream decoded = new();
			await CompressedBuffer.DecompressContentAsync(encoded, (ulong)encoded.Length, decoded);
			CollectionAssert.AreEqual(input, decoded.ToArray());
		}
	}
}

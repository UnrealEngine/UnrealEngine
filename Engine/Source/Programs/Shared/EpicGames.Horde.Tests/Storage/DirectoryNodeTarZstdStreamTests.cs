// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Formats.Tar;
using System.IO;
using System.Text;
using System.Threading.Tasks;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Nodes;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using ZstdSharp;

namespace EpicGames.Horde.Tests.Storage
{
	[TestClass]
	public class DirectoryNodeTarZstdStreamTests
	{
		[TestMethod]
		public async Task WritesReadableArchiveAsync()
		{
			await using MemoryBlobWriter blobWriter = new(new BlobSerializerOptions());

			DirectoryNode rootDir = new();
			rootDir.AddFile("hello.txt", FileEntryFlags.None, await ChunkedData.CreateAsync(blobWriter, Encoding.UTF8.GetBytes("hello")));
			rootDir.AddFile("run.sh", FileEntryFlags.Executable, await ChunkedData.CreateAsync(blobWriter, Encoding.UTF8.GetBytes("#!/bin/sh")));
			IHashedBlobRef<DirectoryNode> handle = await blobWriter.WriteBlobAsync(rootDir);

			Dictionary<string, string> entries = await ReadArchiveAsync(handle);

			Assert.AreEqual(2, entries.Count);
			Assert.AreEqual("hello", entries["hello.txt"]);
			Assert.AreEqual("#!/bin/sh", entries["run.sh"]);
		}

		[TestMethod]
		public async Task FailureMidArchiveIsReportedToReaderAsync()
		{
			await using MemoryBlobWriter blobWriter = new(new BlobSerializerOptions());

			ChunkedData data = await ChunkedData.CreateAsync(blobWriter, Encoding.UTF8.GetBytes("hello"));

			DirectoryNode rootDir = new();
			rootDir.AddFile("first.txt", FileEntryFlags.None, data);

			// Claims more content than the chunked data actually holds, so writing this entry fails part way
			// through the archive. The point of the test is that the reader must observe that failure: on the way
			// out, disposing the tar writer and the compression stream emits valid trailing blocks and a valid
			// zstd frame, so a swallowed error would hand the caller a perfectly well formed archive that is
			// silently missing content.
			rootDir.AddFile(new FileEntry("truncated.txt", FileEntryFlags.None, data.Root.Length + 4096, data.StreamHash, data.Root));

			IHashedBlobRef<DirectoryNode> handle = await blobWriter.WriteBlobAsync(rootDir);

			await Assert.ThrowsExactlyAsync<EndOfStreamException>(async () =>
			{
				await using Stream stream = handle.AsTarZstdStream();
				using MemoryStream target = new();
				await stream.CopyToAsync(target);
			});
		}

		[TestMethod]
		public async Task ReadingPastTheEndKeepsReturningZeroAsync()
		{
			await using MemoryBlobWriter blobWriter = new(new BlobSerializerOptions());

			DirectoryNode rootDir = new();
			rootDir.AddFile("hello.txt", FileEntryFlags.None, await ChunkedData.CreateAsync(blobWriter, Encoding.UTF8.GetBytes("hello")));
			IHashedBlobRef<DirectoryNode> handle = await blobWriter.WriteBlobAsync(rootDir);

			await using Stream stream = handle.AsTarZstdStream();
			using MemoryStream target = new();
			await stream.CopyToAsync(target);

			// A stream has to keep reporting the end of the stream once it has been reached, rather than failing
			byte[] buffer = new byte[16];
			Assert.AreEqual(0, await stream.ReadAsync(buffer));
			Assert.AreEqual(0, await stream.ReadAsync(buffer));
		}

		[TestMethod]
		public async Task DisposingPartiallyReadArchiveDoesNotHangAsync()
		{
			await using MemoryBlobWriter blobWriter = new(new BlobSerializerOptions());

			byte[] data = new byte[1024 * 1024];
			new Random(1234).NextBytes(data);

			DirectoryNode rootDir = new();
			rootDir.AddFile("large.bin", FileEntryFlags.None, await ChunkedData.CreateAsync(blobWriter, data));
			IHashedBlobRef<DirectoryNode> handle = await blobWriter.WriteBlobAsync(rootDir);

			Stream stream = handle.AsTarZstdStream();
			byte[] buffer = new byte[1];
			await stream.ReadExactlyAsync(buffer);

			// An HTTP client can disconnect after consuming only part of the response. Disposing the stream must
			// cancel a producer which may be blocked on pipe backpressure rather than waiting for it forever.
			await stream.DisposeAsync().AsTask().WaitAsync(TimeSpan.FromSeconds(5.0));

			Stream syncStream = handle.AsTarZstdStream();
			await syncStream.ReadExactlyAsync(buffer);
			await Task.Run(syncStream.Dispose).WaitAsync(TimeSpan.FromSeconds(5.0));
		}

		[TestMethod]
		public async Task RejectsWindowLogAboveDecodableLimitAsync()
		{
			await using MemoryBlobWriter blobWriter = new(new BlobSerializerOptions());

			DirectoryNode rootDir = new();
			rootDir.AddFile("hello.txt", FileEntryFlags.None, await ChunkedData.CreateAsync(blobWriter, Encoding.UTF8.GetBytes("hello")));
			IHashedBlobRef<DirectoryNode> handle = await blobWriter.WriteBlobAsync(rootDir);

			// A larger window produces frames that standard zstd decoders refuse without an explicit memory
			// limit, which would break extraction with a plain 'tar --zstd -xf'
			Assert.ThrowsExactly<ArgumentOutOfRangeException>(() => handle.AsTarZstdStream(windowLog: DirectoryNodeTarZstdStreamExtensions.MaxWindowLog + 1));
		}

		[TestMethod]
		public async Task ArchiveDecodesWithinStandardWindowLimitAsync()
		{
			await using MemoryBlobWriter blobWriter = new(new BlobSerializerOptions());

			DirectoryNode rootDir = new();
			rootDir.AddFile("hello.txt", FileEntryFlags.None, await ChunkedData.CreateAsync(blobWriter, Encoding.UTF8.GetBytes(new String('a', 200000))));
			IHashedBlobRef<DirectoryNode> handle = await blobWriter.WriteBlobAsync(rootDir);

			byte[] archiveData;
			await using (Stream stream = handle.AsTarZstdStream())
			{
				using MemoryStream target = new();
				await stream.CopyToAsync(target);
				archiveData = target.ToArray();
			}

			using MemoryStream input = new(archiveData);
			await using DecompressionStream decompressionStream = new(input);
			decompressionStream.SetParameter(ZstdSharp.Unsafe.ZSTD_dParameter.ZSTD_d_windowLogMax, DirectoryNodeTarZstdStreamExtensions.MaxWindowLog);

			using MemoryStream output = new();
			await decompressionStream.CopyToAsync(output);
			Assert.IsTrue(output.Length > 0);
		}

		static async Task<Dictionary<string, string>> ReadArchiveAsync(IHashedBlobRef<DirectoryNode> handle)
		{
			Dictionary<string, string> entries = new(StringComparer.Ordinal);

			await using Stream stream = handle.AsTarZstdStream();
			await using DecompressionStream decompressionStream = new(stream);
			await using TarReader reader = new(decompressionStream);

			for (TarEntry? entry = await reader.GetNextEntryAsync(); entry != null; entry = await reader.GetNextEntryAsync())
			{
				using MemoryStream data = new();
				if (entry.DataStream != null)
				{
					await entry.DataStream.CopyToAsync(data);
				}
				entries[entry.Name] = Encoding.UTF8.GetString(data.ToArray());
			}

			return entries;
		}
	}
}

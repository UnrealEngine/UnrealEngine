// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Text;
using System.Threading.Tasks;
using EpicGames.Horde.Storage;
using EpicGames.Horde.Storage.Nodes;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.Horde.Tests.Storage
{
	[TestClass]
	public class DirectoryNodeZipStreamTests
	{
		static readonly DateTime s_modTime = new(2024, 5, 6, 7, 8, 10, DateTimeKind.Utc);

		[TestMethod]
		public async Task EntriesCarryFileModTimeAsync()
		{
			await using MemoryBlobWriter blobWriter = new(new BlobSerializerOptions());
			IHashedBlobRef<DirectoryNode> handle = await CreateTreeAsync(blobWriter);

			using ZipArchive archive = new(new MemoryStream(await ReadZipAsync(handle)), ZipArchiveMode.Read);

			// Read back as the wall clock time stored in the archive, which is the UTC time it was written with
			Assert.AreEqual(s_modTime, DateTime.SpecifyKind(archive.GetEntry("dated.txt")!.LastWriteTime.DateTime, DateTimeKind.Utc));
			Assert.AreEqual(new DateTime(1980, 1, 1, 0, 0, 0, DateTimeKind.Utc), DateTime.SpecifyKind(archive.GetEntry("undated.txt")!.LastWriteTime.DateTime, DateTimeKind.Utc));
			Assert.AreEqual(new DateTime(1980, 1, 1, 0, 0, 0, DateTimeKind.Utc), DateTime.SpecifyKind(archive.GetEntry("old.txt")!.LastWriteTime.DateTime, DateTimeKind.Utc));
		}

		[TestMethod]
		public async Task IdenticalTreesProduceIdenticalBytesAsync()
		{
			await using MemoryBlobWriter blobWriter = new(new BlobSerializerOptions());
			IHashedBlobRef<DirectoryNode> handle = await CreateTreeAsync(blobWriter);

			byte[] first = await ReadZipAsync(handle);

			// Zip timestamps have a resolution of two seconds, so wait long enough that the current time would differ
			await Task.Delay(TimeSpan.FromSeconds(2.1));
			byte[] second = await ReadZipAsync(handle);

			Assert.IsTrue(first.AsSpan().SequenceEqual(second));
		}

		[TestMethod]
		public async Task EntriesKeepNamesContentAndModesAsync()
		{
			await using MemoryBlobWriter blobWriter = new(new BlobSerializerOptions());
			IHashedBlobRef<DirectoryNode> handle = await CreateTreeAsync(blobWriter);

			using ZipArchive archive = new(new MemoryStream(await ReadZipAsync(handle)), ZipArchiveMode.Read);
			CollectionAssert.AreEquivalent(new[] { "dated.txt", "undated.txt", "old.txt", "bin/run.sh" }, archive.Entries.Select(x => x.FullName).ToArray());

			Assert.AreEqual(0b_111_111_101, (archive.GetEntry("bin/run.sh")!.ExternalAttributes >> 16) & 0x1ff);
			Assert.AreEqual(0b_110_110_100, (archive.GetEntry("dated.txt")!.ExternalAttributes >> 16) & 0x1ff);

			using StreamReader reader = new(await archive.GetEntry("bin/run.sh")!.OpenAsync());
			Assert.AreEqual("#!/bin/sh", await reader.ReadToEndAsync());
		}

		static async Task<IHashedBlobRef<DirectoryNode>> CreateTreeAsync(MemoryBlobWriter blobWriter)
		{
			DirectoryNode binDir = new();
			binDir.AddFile(new FileEntry("run.sh", FileEntryFlags.Executable, await ChunkedData.CreateAsync(blobWriter, Encoding.UTF8.GetBytes("#!/bin/sh")), s_modTime));
			IHashedBlobRef<DirectoryNode> binHandle = await blobWriter.WriteBlobAsync(binDir);

			DirectoryNode rootDir = new();
			rootDir.AddFile(new FileEntry("dated.txt", FileEntryFlags.None, await ChunkedData.CreateAsync(blobWriter, Encoding.UTF8.GetBytes("dated")), s_modTime));
			rootDir.AddFile(new FileEntry("undated.txt", FileEntryFlags.None, await ChunkedData.CreateAsync(blobWriter, Encoding.UTF8.GetBytes("undated"))));
			rootDir.AddFile(new FileEntry("old.txt", FileEntryFlags.None, await ChunkedData.CreateAsync(blobWriter, Encoding.UTF8.GetBytes("old")), new DateTime(1970, 1, 2, 0, 0, 0, DateTimeKind.Utc)));
			rootDir.AddDirectory(new DirectoryEntry("bin", binDir.Length, binHandle));
			return await blobWriter.WriteBlobAsync(rootDir);
		}

		static async Task<byte[]> ReadZipAsync(IHashedBlobRef<DirectoryNode> handle)
		{
			await using Stream stream = handle.AsZipStream();
			using MemoryStream target = new();
			await stream.CopyToAsync(target);
			return target.ToArray();
		}
	}
}

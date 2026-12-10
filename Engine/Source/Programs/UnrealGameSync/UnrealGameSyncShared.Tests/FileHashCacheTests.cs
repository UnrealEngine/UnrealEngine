// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using EpicGames.Core;
using UnrealGameSync;
using Xunit;

namespace UnrealGameSync.Tests
{
	public class FileHashCacheTests : IDisposable
	{
		readonly DirectoryReference _rootDir;

		public FileHashCacheTests()
		{
			_rootDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), "UGSFileHashCacheTests_" + Guid.NewGuid().ToString("N")));
			DirectoryReference.CreateDirectory(_rootDir);
		}

		public void Dispose()
		{
			try
			{
				DirectoryReference.Delete(_rootDir, true);
			}
			catch (IOException)
			{
			}
		}

		static Md5Hash MakeDigest(byte value) => Md5Hash.Compute(new byte[] { value });

		[Fact]
		public void LoadingMissingCache_ReturnsEmpty()
		{
			FileHashCache cache = FileHashCache.Load(_rootDir);
			Assert.Empty(cache.GetCandidatesForDigest(MakeDigest(1)));
		}

		[Fact]
		public void LoadingCorruptCache_ReturnsEmptyWithoutThrowing()
		{
			DirectoryReference configDir = UserSettings.GetConfigDir(_rootDir);
			UserSettings.CreateConfigDir(configDir);
			FileReference.WriteAllBytes(FileHashCache.GetFileReference(_rootDir), new byte[] { 1, 2, 3, 4, 5 });

			FileHashCache cache = FileHashCache.Load(_rootDir);
			Assert.Empty(cache.GetCandidatesForDigest(MakeDigest(1)));
		}

		[Fact]
		public void UpdateAndSave_RoundTripsThroughDisk()
		{
			Md5Hash digest = MakeDigest(42);

			FileHashCache cache = FileHashCache.Load(_rootDir);
			cache.Update("Engine/Content/Foo.uasset", digest, 17, 12345, DateTime.UtcNow);
			cache.Save();

			FileHashCache reloaded = FileHashCache.Load(_rootDir);
			(FileReference Path, long Length) candidate = Assert.Single(reloaded.GetCandidatesForDigest(digest));
			Assert.Equal(12345, candidate.Length);
			Assert.Equal(FileReference.Combine(_rootDir, "Engine/Content/Foo.uasset"), candidate.Path);
		}

		[Fact]
		public void Update_OnExistingPath_ReplacesDigestIndexEntry()
		{
			Md5Hash firstDigest = MakeDigest(1);
			Md5Hash secondDigest = MakeDigest(2);

			FileHashCache cache = FileHashCache.Load(_rootDir);
			cache.Update("Some/File.bin", firstDigest, 1, 100, DateTime.UtcNow);
			cache.Update("Some/File.bin", secondDigest, 2, 200, DateTime.UtcNow);

			Assert.Empty(cache.GetCandidatesForDigest(firstDigest));
			(FileReference Path, long Length) candidate = Assert.Single(cache.GetCandidatesForDigest(secondDigest));
			Assert.Equal(200, candidate.Length);
		}

		[Fact]
		public void SaveWithoutUpdate_DoesNotCreateFile()
		{
			FileHashCache cache = FileHashCache.Load(_rootDir);
			cache.Save();

			Assert.False(FileReference.Exists(FileHashCache.GetFileReference(_rootDir)));
		}

		[Fact]
		public void LoadingTruncatedCache_KeepsEntriesReadBeforeTheCutAndDoesNotThrow()
		{
			Md5Hash digestA = MakeDigest(8);
			Md5Hash digestB = MakeDigest(9);

			FileHashCache cache = FileHashCache.Load(_rootDir);
			// Two entries: whichever lands last in the serialized file gets corrupted below, and the
			// other -- read intact before hitting the corruption -- must survive. Deliberately does
			// NOT assume which of the two that is: Save() serializes in _entriesByPath.Values order,
			// and Dictionary<TKey,TValue> enumeration order is unspecified, so a test that hardcoded
			// "A survives, B doesn't" could fail on a dictionary implementation change even though
			// Load()'s actual behavior (keep whatever was read before the corruption) is unchanged.
			cache.Update("A.bin", digestA, 1, 111, DateTime.UtcNow);
			cache.Update("B.bin", digestB, 1, 999, DateTime.UtcNow);
			cache.Save();

			// Simulate a process being killed mid-write. Every entry ends with a fixed 36-byte tail
			// (16-byte Md5Hash + 4-byte Revision + 8-byte Length + 8-byte LastWriteTimeUtc ticks).
			// Cutting 28 of those 36 bytes leaves only 8 bytes of the Md5Hash, so the *first* thing
			// to fail is BinaryReader.ReadBytes(16) returning a short array -- which the Md5Hash
			// constructor rejects with ArgumentException, not the IOException a plain EOF would
			// raise from the trailing Int32/Int64 reads. Load() must swallow this without throwing.
			byte[] validBytes = FileReference.ReadAllBytes(FileHashCache.GetFileReference(_rootDir));
			byte[] truncated = validBytes.Take(validBytes.Length - 28).ToArray();
			FileReference.WriteAllBytes(FileHashCache.GetFileReference(_rootDir), truncated);

			FileHashCache reloaded = FileHashCache.Load(_rootDir);
			int survivingCount = reloaded.GetCandidatesForDigest(digestA).Count() + reloaded.GetCandidatesForDigest(digestB).Count();
			Assert.Equal(1, survivingCount);
		}

		[Fact]
		public void PruneMissingOrChanged_RemovesEntry_WhenFileNoLongerExists()
		{
			Md5Hash digest = MakeDigest(11);
			FileHashCache cache = FileHashCache.Load(_rootDir);
			// No file actually written at this relative path -- simulates a file that's since
			// been deleted, moved, or filtered out since the entry was recorded.
			cache.Update("Deleted/Gone.uasset", digest, 1, 12345, DateTime.UtcNow);

			int prunedCount = cache.PruneMissingOrChanged();

			Assert.Equal(1, prunedCount);
			Assert.Empty(cache.GetCandidatesForDigest(digest));
		}

		[Fact]
		public void PruneMissingOrChanged_RemovesEntry_WhenSizeNoLongerMatches()
		{
			Md5Hash digest = MakeDigest(12);
			FileReference file = FileReference.Combine(_rootDir, "Changed.bin");
			FileReference.WriteAllBytes(file, new byte[10]);

			FileHashCache cache = FileHashCache.Load(_rootDir);
			// Recorded length (999) deliberately doesn't match the real on-disk file (10 bytes) --
			// simulates the file having been overwritten by something outside this cache's knowledge.
			cache.Update("Changed.bin", digest, 1, 999, DateTime.UtcNow);

			int prunedCount = cache.PruneMissingOrChanged();

			Assert.Equal(1, prunedCount);
			Assert.Empty(cache.GetCandidatesForDigest(digest));
		}

		[Fact]
		public void PruneMissingOrChanged_KeepsEntry_WhenFileStillMatches()
		{
			byte[] contents = { 1, 2, 3, 4 };
			Md5Hash digest = Md5Hash.Compute(contents);
			FileReference file = FileReference.Combine(_rootDir, "StillHere.bin");
			FileReference.WriteAllBytes(file, contents);

			FileHashCache cache = FileHashCache.Load(_rootDir);
			cache.Update("StillHere.bin", digest, 1, contents.Length, DateTime.UtcNow);

			int prunedCount = cache.PruneMissingOrChanged();

			Assert.Equal(0, prunedCount);
			Assert.Single(cache.GetCandidatesForDigest(digest));
		}

		[Fact]
		public void PruneMissingOrChanged_PersistsAcrossReload()
		{
			Md5Hash digest = MakeDigest(13);
			FileHashCache cache = FileHashCache.Load(_rootDir);
			cache.Update("StillMissing.uasset", digest, 1, 42, DateTime.UtcNow);
			cache.Save();

			cache.PruneMissingOrChanged();
			cache.Save();

			FileHashCache reloaded = FileHashCache.Load(_rootDir);
			Assert.Empty(reloaded.GetCandidatesForDigest(digest));
		}

		[Fact]
		public void MultipleEntries_CanShareTheSameDigest()
		{
			Md5Hash digest = MakeDigest(7);

			FileHashCache cache = FileHashCache.Load(_rootDir);
			cache.Update("A.bin", digest, 1, 500, DateTime.UtcNow);
			cache.Update("B.bin", digest, 1, 500, DateTime.UtcNow);
			cache.Save();

			FileHashCache reloaded = FileHashCache.Load(_rootDir);
			Assert.Equal(2, reloaded.GetCandidatesForDigest(digest).Count());
		}

		[Fact]
		public void DepotInfo_RoundTripsThroughDisk()
		{
			ulong depotFileHash = FileHashCache.HashDepotFile("ServerA|perforce:1666", "//Depot/Stream/Some/File.bin");
			Assert.NotEqual(0UL, depotFileHash);
			Assert.Equal(depotFileHash, FileHashCache.HashDepotFile("ServerA|perforce:1666", "//Depot/Stream/Some/File.bin"));
			Assert.NotEqual(depotFileHash, FileHashCache.HashDepotFile("ServerA|perforce:1666", "//Depot/Other/Some/File.bin"));
			Assert.NotEqual(depotFileHash, FileHashCache.HashDepotFile("ServerB|other:1666", "//Depot/Stream/Some/File.bin"));

			FileHashCache cache = FileHashCache.Load(_rootDir);
			cache.Update("Some/File.bin", MakeDigest(1), 3, 100, DateTime.UtcNow, depotFileHash, 0x8);
			cache.Update("Some/NoInfo.bin", MakeDigest(2), 4, 200, DateTime.UtcNow);
			cache.Save();

			FileHashCache reloaded = FileHashCache.Load(_rootDir);
			FileHashCacheEntry? entry = reloaded.TryGetEntry("Some/File.bin");
			Assert.NotNull(entry);
			Assert.Equal(depotFileHash, entry.DepotFileHash);
			Assert.Equal(0x8, entry.TypeModifiers);
			Assert.Equal(3, entry.Revision);

			FileHashCacheEntry? noInfo = reloaded.TryGetEntry("Some/NoInfo.bin");
			Assert.NotNull(noInfo);
			Assert.Equal(0UL, noInfo.DepotFileHash);
			Assert.Equal(-1, noInfo.TypeModifiers);

			Assert.Null(reloaded.TryGetEntry("Some/Missing.bin"));
		}

		[Fact]
		public void LoadingVersion1Cache_KeepsEntriesWithoutDepotInfo()
		{
			Md5Hash digest = MakeDigest(7);
			FileReference file = FileHashCache.GetFileReference(_rootDir);
			DirectoryReference.CreateDirectory(file.Directory);
			using (FileStream stream = FileReference.Open(file, FileMode.Create, FileAccess.Write))
			using (BinaryWriter writer = new BinaryWriter(stream))
			{
				writer.Write(((int)'U' << 24) | ((int)'F' << 16) | ((int)'H' << 8) | 1);
				writer.Write(1);
				writer.Write("Old/Entry.bin");
				writer.Write(digest.Span);
				writer.Write(9);
				writer.Write(4321L);
				writer.Write(DateTime.UtcNow.Ticks);
			}

			FileHashCache cache = FileHashCache.Load(_rootDir);
			FileHashCacheEntry? entry = cache.TryGetEntry("Old/Entry.bin");
			Assert.NotNull(entry);
			Assert.Equal(digest, entry.Digest);
			Assert.Equal(9, entry.Revision);
			Assert.Equal(4321L, entry.Length);
			Assert.Equal(0UL, entry.DepotFileHash);
			Assert.Equal(-1, entry.TypeModifiers);
		}
	}
}

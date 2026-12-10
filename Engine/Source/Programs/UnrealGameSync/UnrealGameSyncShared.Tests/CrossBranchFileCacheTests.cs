// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using UnrealGameSync;
using Xunit;

namespace UnrealGameSync.Tests
{
	public class CrossBranchFileCacheTests : IDisposable
	{
		readonly DirectoryReference _siblingRootDir;
		readonly DirectoryReference _targetRootDir;

		public CrossBranchFileCacheTests()
		{
			string testDirName = "UGSCrossBranchTests_" + Guid.NewGuid().ToString("N");
			_siblingRootDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), testDirName, "Sibling"));
			_targetRootDir = new DirectoryReference(Path.Combine(Path.GetTempPath(), testDirName, "Target"));
			DirectoryReference.CreateDirectory(_siblingRootDir);
			DirectoryReference.CreateDirectory(_targetRootDir);
		}

		public void Dispose()
		{
			// Clear read-only attributes (TryCopyAndVerifyAsync tests deliberately create some)
			// before recursively deleting, since Directory.Delete can't remove read-only files.
			// AllDirectories: TargetFile lives under a "Sub" subdirectory -- a top-level-only
			// enumeration would miss it, leaving it read-only for the recursive delete below to trip
			// over.
			foreach (DirectoryReference dir in new[] { _siblingRootDir, _targetRootDir })
			{
				try
				{
					foreach (FileReference file in DirectoryReference.EnumerateFiles(dir, "*", SearchOption.AllDirectories))
					{
						FileReference.SetAttributes(file, FileAttributes.Normal);
					}
				}
				catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
				{
				}
			}

			try
			{
				DirectoryReference.Delete(_siblingRootDir.ParentDirectory!, true);
			}
			catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
			{
				// Best-effort cleanup: an exception escaping Dispose() would fail the test with a
				// cleanup error that masks whatever the real assertion failure was (e.g. if the
				// copy/verify path under test regressed and left a read-only file the loop above
				// somehow still didn't reach).
			}
		}

		[Fact]
		public void TryFindCandidate_ReturnsPath_WhenFileExistsWithMatchingSize()
		{
			byte[] contents = new byte[1024];
			FileReference file = FileReference.Combine(_siblingRootDir, "Content", "Texture.uasset");
			DirectoryReference.CreateDirectory(file.Directory);
			FileReference.WriteAllBytes(file, contents);

			Md5Hash digest = Md5Hash.Compute(contents);

			FileHashCache siblingCache = FileHashCache.Load(_siblingRootDir);
			siblingCache.Update("Content/Texture.uasset", digest, 5, contents.Length, DateTime.UtcNow);

			FileReference? found = CrossBranchFileCache.TryFindCandidate(new List<FileHashCache> { siblingCache }, digest, contents.Length);

			Assert.Equal(file, found);
		}

		[Fact]
		public void TryFindCandidate_ReturnsNull_WhenSizeDoesNotMatch()
		{
			byte[] contents = new byte[1024];
			FileReference file = FileReference.Combine(_siblingRootDir, "Texture.uasset");
			FileReference.WriteAllBytes(file, contents);

			Md5Hash digest = Md5Hash.Compute(contents);

			FileHashCache siblingCache = FileHashCache.Load(_siblingRootDir);
			siblingCache.Update("Texture.uasset", digest, 5, contents.Length, DateTime.UtcNow);

			FileReference? found = CrossBranchFileCache.TryFindCandidate(new List<FileHashCache> { siblingCache }, digest, contents.Length + 1);

			Assert.Null(found);
		}

		[Fact]
		public void TryFindCandidate_ReturnsNull_WhenFileNoLongerExistsOnDisk()
		{
			Md5Hash digest = Md5Hash.Compute(new byte[] { 1, 2, 3 });

			FileHashCache siblingCache = FileHashCache.Load(_siblingRootDir);
			siblingCache.Update("Deleted.uasset", digest, 5, 3, DateTime.UtcNow);

			FileReference? found = CrossBranchFileCache.TryFindCandidate(new List<FileHashCache> { siblingCache }, digest, 3);

			Assert.Null(found);
		}

		[Fact]
		public void TryFindCandidate_ReturnsNull_WhenDigestUnknown()
		{
			FileHashCache siblingCache = FileHashCache.Load(_siblingRootDir);

			FileReference? found = CrossBranchFileCache.TryFindCandidate(new List<FileHashCache> { siblingCache }, Md5Hash.Compute(new byte[] { 9 }), 100);

			Assert.Null(found);
		}

		FileReference MakeSourceFile(byte[] contents)
		{
			FileReference source = FileReference.Combine(_siblingRootDir, "Source.bin");
			FileReference.WriteAllBytes(source, contents);
			return source;
		}

		FileReference TargetFile => FileReference.Combine(_targetRootDir, "Sub", "Target.bin");

		[Fact]
		public async Task TryCopyAndVerifyAsync_CopiesAndReturnsTrue_WhenDigestMatches()
		{
			byte[] contents = { 1, 2, 3, 4, 5 };
			FileReference source = MakeSourceFile(contents);
			FileReference target = TargetFile;

			bool result = await CrossBranchSyncSession.TryCopyAndVerifyAsync(source, target, Md5Hash.Compute(contents), CancellationToken.None);

			Assert.True(result);
			Assert.Equal(contents, FileReference.ReadAllBytes(target));
		}

		[Theory]
		[InlineData(0)]
		[InlineData(1)]
		[InlineData(4095)]
		[InlineData(4096)]
		[InlineData(4097)]
		[InlineData(1024 * 1024 - 1)]
		[InlineData(1024 * 1024)]
		[InlineData(1024 * 1024 + 1)]
		[InlineData(3 * 1024 * 1024 + 12345)]
		public async Task TryCopyAndVerifyAsync_CopiesExactBytes_AtBufferAndSectorBoundaries(int size)
		{
			byte[] contents = new byte[size];
			new Random(size).NextBytes(contents);
			FileReference source = FileReference.Combine(_siblingRootDir, $"Sized_{size}.bin");
			FileReference.WriteAllBytes(source, contents);
			FileReference target = FileReference.Combine(_targetRootDir, $"Sized_{size}.bin");

			bool result = await CrossBranchSyncSession.TryCopyAndVerifyAsync(source, target, Md5Hash.Compute(contents), CancellationToken.None);

			Assert.True(result);
			Assert.Equal(contents, FileReference.ReadAllBytes(target));
			Assert.False(FileReference.Exists(new FileReference(target.FullName + ".ugstmp")));
		}

		[Theory]
		[InlineData(5)]
		[InlineData(4096)]
		[InlineData(65535)]
		[InlineData(65536)]
		[InlineData(200000)]
		public void TryCopyAndVerify_WithSizeHint_InstallsReadOnlyCopy(int size)
		{
			byte[] contents = new byte[size];
			new Random(size).NextBytes(contents);
			FileReference source = FileReference.Combine(_siblingRootDir, $"Hinted_{size}.bin");
			FileReference.WriteAllBytes(source, contents);
			FileReference target = FileReference.Combine(_targetRootDir, "NewDir", $"Hinted_{size}.bin");
			System.Collections.Concurrent.ConcurrentDictionary<string, bool> knownDirectories = new System.Collections.Concurrent.ConcurrentDictionary<string, bool>();

			bool result = CrossBranchSyncSession.TryCopyAndVerify(source, target, Md5Hash.Compute(contents), null, CancellationToken.None, size, true, knownDirectories);

			Assert.True(result);
			Assert.Equal(contents, FileReference.ReadAllBytes(target));
			Assert.True(FileReference.GetAttributes(target).HasFlag(FileAttributes.ReadOnly));
			Assert.False(FileReference.Exists(new FileReference(target.FullName + ".ugstmp")));
			Assert.True(knownDirectories.ContainsKey(target.Directory.FullName));
		}

		[Fact]
		public void TryCopyAndVerify_DoesNotReportInstalling_WhenSourceIsMissing()
		{
			FileReference source = FileReference.Combine(_siblingRootDir, "Gone.bin");
			FileReference target = FileReference.Combine(_targetRootDir, "Gone.bin");
			int reported = 0;

			bool result = CrossBranchSyncSession.TryCopyAndVerify(source, target, Md5Hash.Compute([1]), _ => reported++, CancellationToken.None, 1, true, null);

			Assert.False(result);
			Assert.Equal(0, reported);
			Assert.False(FileReference.Exists(target));
		}

		[Fact]
		public void TryCopyAndVerify_LeavesAnExistingReadOnlyFileAtTheTempPathAlone()
		{
			byte[] otherContents = [7, 7, 7];
			byte[] newContents = [4, 5, 6];
			FileReference source = FileReference.Combine(_siblingRootDir, "Neighbor.bin");
			FileReference.WriteAllBytes(source, newContents);
			FileReference target = FileReference.Combine(_targetRootDir, "Neighbor.bin");
			FileReference other = new FileReference(target.FullName + ".ugstmp");
			FileReference.WriteAllBytes(other, otherContents);
			FileReference.SetAttributes(other, FileAttributes.ReadOnly);

			bool result = CrossBranchSyncSession.TryCopyAndVerify(source, target, Md5Hash.Compute(newContents), null, CancellationToken.None, newContents.Length, true, null);

			Assert.False(result);
			Assert.False(FileReference.Exists(target));
			Assert.Equal(otherContents, FileReference.ReadAllBytes(other));
			Assert.True(FileReference.GetAttributes(other).HasFlag(FileAttributes.ReadOnly));
		}

		[Fact]
		public void TryCopyAndVerify_ReadOnlyRequested_LeavesNothingBehind_WhenDigestDoesNotMatch()
		{
			byte[] contents = [1, 2, 3];
			FileReference source = FileReference.Combine(_siblingRootDir, "Mismatch.bin");
			FileReference.WriteAllBytes(source, contents);
			FileReference target = FileReference.Combine(_targetRootDir, "Mismatch.bin");

			bool result = CrossBranchSyncSession.TryCopyAndVerify(source, target, Md5Hash.Compute([9]), null, CancellationToken.None, contents.Length, true, null);

			Assert.False(result);
			Assert.False(FileReference.Exists(target));
			Assert.False(FileReference.Exists(new FileReference(target.FullName + ".ugstmp")));
		}

		[Fact]
		public async Task TryCopyAndVerifyAsync_CleansUpTempFileAndReturnsFalse_WhenDigestDoesNotMatch()
		{
			// Target is never created here, so what actually gets written and needs cleanup on a
			// mismatch is the ".ugstmp" temp file (see TryCopyAndVerifyAsync's hardlink-safety comment
			// for why it copies into a temp file rather than the target directly) -- check that
			// explicitly rather than just asserting the target doesn't exist, which would pass
			// trivially regardless of whether the temp file was cleaned up.
			byte[] contents = { 1, 2, 3, 4, 5 };
			FileReference source = MakeSourceFile(contents);
			FileReference target = TargetFile;
			FileReference tempFile = new FileReference(target.FullName + ".ugstmp");

			bool result = await CrossBranchSyncSession.TryCopyAndVerifyAsync(source, target, Md5Hash.Compute(new byte[] { 9, 9, 9 }), CancellationToken.None);

			Assert.False(result);
			Assert.False(FileReference.Exists(target));
			Assert.False(FileReference.Exists(tempFile));
		}

		[Fact]
		public async Task TryCopyAndVerifyAsync_LeavesExistingTargetUntouched_WhenDigestDoesNotMatch()
		{
			// The whole point of copying into a temp file first is that a failed copy never touches
			// the real target at all (see TryCopyAndVerifyAsync's hardlink-safety comment) -- verify
			// that directly, not just that a cleanup step ran.
			byte[] oldContents = { 0, 0, 0 };
			byte[] newContents = { 1, 2, 3, 4, 5 };
			FileReference source = MakeSourceFile(newContents);
			FileReference target = TargetFile;

			DirectoryReference.CreateDirectory(target.Directory);
			FileReference.WriteAllBytes(target, oldContents);
			FileReference.SetAttributes(target, FileAttributes.ReadOnly);

			bool result = await CrossBranchSyncSession.TryCopyAndVerifyAsync(source, target, Md5Hash.Compute(new byte[] { 9, 9, 9 }), CancellationToken.None);

			Assert.False(result);
			Assert.Equal(oldContents, FileReference.ReadAllBytes(target));
			Assert.True(FileReference.GetAttributes(target).HasFlag(FileAttributes.ReadOnly));
		}

		[Fact]
		public async Task TryCopyAndVerifyAsync_OverwritesReadOnlyExistingTarget()
		{
			byte[] oldContents = { 0, 0, 0 };
			byte[] newContents = { 1, 2, 3, 4, 5 };
			FileReference source = MakeSourceFile(newContents);
			FileReference target = TargetFile;

			DirectoryReference.CreateDirectory(target.Directory);
			FileReference.WriteAllBytes(target, oldContents);
			FileReference.SetAttributes(target, FileAttributes.ReadOnly);

			bool result = await CrossBranchSyncSession.TryCopyAndVerifyAsync(source, target, Md5Hash.Compute(newContents), CancellationToken.None);

			Assert.True(result);
			Assert.Equal(newContents, FileReference.ReadAllBytes(target));
		}

		[Fact]
		public async Task TryCopyAndVerifyAsync_DoesNotClobberWritableExistingTarget()
		{
			// A writable target is either open for edit or was modified outside of Perforce --
			// either way, this must never silently overwrite it (UGS's normal sync path has its
			// own clobber-detection/prompt flow for exactly this case).
			byte[] userContents = { 42, 42, 42 };
			byte[] newContents = { 1, 2, 3, 4, 5 };
			FileReference source = MakeSourceFile(newContents);
			FileReference target = TargetFile;

			DirectoryReference.CreateDirectory(target.Directory);
			FileReference.WriteAllBytes(target, userContents);
			// No ReadOnly attribute set -- simulates a writable/locally-modified file.

			bool result = await CrossBranchSyncSession.TryCopyAndVerifyAsync(source, target, Md5Hash.Compute(newContents), CancellationToken.None);

			Assert.False(result);
			Assert.Equal(userContents, FileReference.ReadAllBytes(target));
		}

		static UserSelectedProjectSettings MakeProject(UserSelectedProjectType type, FileReference uprojectFile)
		{
			return new UserSelectedProjectSettings(null, null, type, $"//some-client{uprojectFile.FullName}", uprojectFile.FullName);
		}

		[Fact]
		public void GetCandidateSiblingRoots_FindsSibling_WhenProjectTypeIsClient()
		{
			// Regression test: real-world RecentProjects/OpenProjects entries opened via a Perforce
			// client are Type=Client (with LocalPath still populated) -- an earlier version of this
			// method only matched Type=Local, which never matches how projects are normally opened
			// and made sibling discovery silently find nothing.
			DirectoryReference enlistmentRoot = _siblingRootDir;
			DirectoryReference.CreateDirectory(DirectoryReference.Combine(enlistmentRoot, ".ugs"));
			FileReference uprojectFile = FileReference.Combine(enlistmentRoot, "FortniteGame", "FortniteGame.uproject");

			UserSelectedProjectSettings project = MakeProject(UserSelectedProjectType.Client, uprojectFile);

			IReadOnlyList<DirectoryReference> roots = CrossBranchFileCache.GetCandidateSiblingRoots(
				new[] { project }, Array.Empty<string>(), _targetRootDir);

			Assert.Contains(enlistmentRoot, roots);
		}

		[Fact]
		public void GetCandidateSiblingRoots_FindsSibling_WhenProjectTypeIsLocal()
		{
			DirectoryReference enlistmentRoot = _siblingRootDir;
			DirectoryReference.CreateDirectory(DirectoryReference.Combine(enlistmentRoot, ".ugs"));
			FileReference uprojectFile = FileReference.Combine(enlistmentRoot, "FortniteGame", "FortniteGame.uproject");

			UserSelectedProjectSettings project = MakeProject(UserSelectedProjectType.Local, uprojectFile);

			IReadOnlyList<DirectoryReference> roots = CrossBranchFileCache.GetCandidateSiblingRoots(
				new[] { project }, Array.Empty<string>(), _targetRootDir);

			Assert.Contains(enlistmentRoot, roots);
		}

		[Fact]
		public void GetCandidateSiblingRoots_ExcludesCurrentWorkspaceRoot()
		{
			DirectoryReference.CreateDirectory(DirectoryReference.Combine(_targetRootDir, ".ugs"));
			FileReference uprojectFile = FileReference.Combine(_targetRootDir, "FortniteGame", "FortniteGame.uproject");
			UserSelectedProjectSettings project = MakeProject(UserSelectedProjectType.Client, uprojectFile);

			IReadOnlyList<DirectoryReference> roots = CrossBranchFileCache.GetCandidateSiblingRoots(
				new[] { project }, Array.Empty<string>(), _targetRootDir);

			Assert.DoesNotContain(_targetRootDir, roots);
		}

		[Fact]
		public void GetCandidateSiblingRoots_SkipsProjectsWithNoUgsFolder()
		{
			// A branch that's never been synced with UGS has no .ugs folder, so there's nothing to
			// reuse from it yet -- it shouldn't show up as a candidate root.
			FileReference uprojectFile = FileReference.Combine(_siblingRootDir, "FortniteGame", "FortniteGame.uproject");
			UserSelectedProjectSettings project = MakeProject(UserSelectedProjectType.Client, uprojectFile);

			IReadOnlyList<DirectoryReference> roots = CrossBranchFileCache.GetCandidateSiblingRoots(
				new[] { project }, Array.Empty<string>(), _targetRootDir);

			// Not Assert.Empty: FindEnlistmentRoot walks all the way up from the project file's
			// directory to the filesystem root looking for a ".ugs" folder, and this test's project
			// lives under Path.GetTempPath(), which is outside this test's control. If some ancestor
			// of the machine's temp path happens to contain a ".ugs" folder (e.g. a CI agent whose
			// TEMP is redirected inside a UGS-synced enlistment), the walk would legitimately find
			// that ancestor and return it -- which isn't the behavior this test cares about. What
			// actually matters here is that _siblingRootDir itself (which has no ".ugs") never becomes
			// the returned root.
			Assert.DoesNotContain(_siblingRootDir, roots);
		}

		[Fact]
		public void GetCandidateSiblingRoots_IncludesExtraRootsFromSettings()
		{
			IReadOnlyList<DirectoryReference> roots = CrossBranchFileCache.GetCandidateSiblingRoots(
				Array.Empty<UserSelectedProjectSettings>(), new[] { _siblingRootDir.FullName }, _targetRootDir);

			Assert.Contains(_siblingRootDir, roots);
		}

		[Fact]
		public void GetCandidateSiblingRoots_IgnoresMalformedExtraRoot()
		{
			IReadOnlyList<DirectoryReference> roots = CrossBranchFileCache.GetCandidateSiblingRoots(
				Array.Empty<UserSelectedProjectSettings>(), new[] { "\0invalid" }, _targetRootDir);

			Assert.Empty(roots);
		}
	}
}

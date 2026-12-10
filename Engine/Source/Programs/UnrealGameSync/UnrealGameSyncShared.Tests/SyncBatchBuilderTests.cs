// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Collections.Generic;
using System.Linq;
using EpicGames.Perforce;
using Microsoft.Extensions.Logging.Abstractions;
using Xunit;

namespace UnrealGameSync.Tests
{
	/// <summary>
	/// On Linux the native client's sync workers can collide on the Perforce API's tmp.{pid}.{n} names when two of them write into
	/// the same directory, so KeepDirectoriesTogether must never split a directory across batches. Without it the batching is unchanged.
	/// </summary>
	public class SyncBatchBuilderTests
	{
		const int MaxCommands = 3;
		const long MaxSize = 100;

		static string DirectoryOf(string command)
		{
			string path = command.Substring(0, command.LastIndexOf('@'));
			return path.Substring(0, path.LastIndexOf('/'));
		}

		[Fact]
		public void DefaultBatchingSplitsADirectoryAtTheSizeLimit()
		{
			WorkspaceUpdate.SyncBatchBuilder builder = new WorkspaceUpdate.SyncBatchBuilder(MaxCommands, MaxSize);
			builder.Add("//ws/Content/A.uasset@1", 60, "//ws/Content");
			builder.Add("//ws/Content/B.uasset@1", 60, "//ws/Content");
			builder.Add("//ws/Content/C.uasset@1", 60, "//ws/Content");

			Assert.Equal(3, builder.Batches.Count);
		}

		[Fact]
		public void KeepDirectoriesTogetherExceedsTheLimitsRatherThanSplitADirectory()
		{
			WorkspaceUpdate.SyncBatchBuilder builder = new WorkspaceUpdate.SyncBatchBuilder(MaxCommands, MaxSize, keepDirectoriesTogether: true);
			for (int idx = 0; idx < 5; idx++)
			{
				builder.Add($"//ws/Content/Big{idx}.uasset@1", 60, "//ws/Content");
			}
			builder.Add("//ws/Other/D.uasset@1", 60, "//ws/Other");

			List<List<string>> batches = builder.Batches.ToList();
			Assert.Equal(2, batches.Count);
			Assert.Equal(5, batches[0].Count);
			Assert.Equal(new[] { "//ws/Other/D.uasset@1" }, batches[1]);
		}

		[Fact]
		public void KeepDirectoriesTogetherStillPacksSmallDirectoriesIntoOneBatch()
		{
			WorkspaceUpdate.SyncBatchBuilder builder = new WorkspaceUpdate.SyncBatchBuilder(MaxCommands, MaxSize, keepDirectoriesTogether: true);
			builder.Add("//ws/A/1.h@1", 10, "//ws/A");
			builder.Add("//ws/B/2.h@1", 10, "//ws/B");
			builder.Add("//ws/C/3.h@1", 10, "//ws/C");
			builder.Add("//ws/D/4.h@1", 10, "//ws/D");

			List<List<string>> batches = builder.Batches.ToList();
			Assert.Equal(2, batches.Count);
			Assert.Equal(3, batches[0].Count);
		}

		[Fact]
		public void SyncTreeNeverSplitsADirectoryAcrossBatches()
		{
			WorkspaceUpdate.SyncTree tree = new WorkspaceUpdate.SyncTree(false, false);
			for (int idx = 0; idx < 7; idx++)
			{
				tree.IncludeFile($"Plugins/FX/Splat/Content/Environment/Env{idx}.uasset", 60, NullLogger.Instance);
				tree.IncludeFile($"Plugins/FX/Splat/Content/Turntable/Turn{idx}.uasset", 60, NullLogger.Instance);
				tree.IncludeFile($"Source/Module{idx % 2}/File{idx}.cpp", 5, NullLogger.Instance);
			}
			tree.IncludeFile("Plugins/FX/Splat/Splat.uplugin", 1, NullLogger.Instance);

			WorkspaceUpdate.SyncBatchBuilder builder = new WorkspaceUpdate.SyncBatchBuilder(MaxCommands, MaxSize, keepDirectoriesTogether: true);
			tree.GetOptimizedSyncCommands("//ws", 1, builder);
			builder.OrderLargestFirst();

			List<List<string>> batches = builder.Batches.ToList();
			Assert.Equal(22, batches.Sum(x => x.Count));

			Dictionary<string, int> directoryToBatch = new Dictionary<string, int>();
			for (int idx = 0; idx < batches.Count; idx++)
			{
				foreach (string directory in batches[idx].Select(DirectoryOf))
				{
					Assert.Equal(idx, directoryToBatch.TryGetValue(directory, out int existing) ? existing : directoryToBatch[directory] = idx);
				}
			}
		}

		[Theory]
		[InlineData(false)]
		[InlineData(true)]
		public void FolderNamesWithSpecialCharactersAreEscapedOnce(bool canContainExcludedFiles)
		{
			// Paths are escaped when they are added; escaping the folder names again would turn Foo%23Bar into Foo%2523Bar
			WorkspaceUpdate.SyncTree tree = new WorkspaceUpdate.SyncTree(false, canContainExcludedFiles);
			tree.IncludeFile(PerforceUtils.EscapePath("Docs/Foo#Bar/100%/a@b.txt"), 10, NullLogger.Instance);

			WorkspaceUpdate.SyncBatchBuilder builder = new WorkspaceUpdate.SyncBatchBuilder(MaxCommands, MaxSize, keepDirectoriesTogether: true);
			tree.GetOptimizedSyncCommands("//ws", 1, builder);

			Assert.Equal(["//ws/Docs/Foo%23Bar/100%25/a%40b.txt@1"], builder.Batches.SelectMany(x => x));
		}

		[Fact]
		public void NothingToSyncSendsNoCommands()
		{
			// An up-to-date workspace previewed with a limit map lists nothing, and the sync paths still create wildcard-eligible folders
			WorkspaceUpdate.SyncTree tree = new WorkspaceUpdate.SyncTree(true, true);
			tree.FindOrAddSubTree("Engine").CanUseWildcard = true;

			WorkspaceUpdate.SyncBatchBuilder builder = new WorkspaceUpdate.SyncBatchBuilder(MaxCommands, MaxSize);
			tree.GetOptimizedSyncCommands("//ws", 1, builder);

			Assert.Empty(builder.Batches);
		}

		[Fact]
		public void FolderWithOnlyDeletesStillUsesAWildcard()
		{
			WorkspaceUpdate.SyncTree tree = new WorkspaceUpdate.SyncTree(true, true);
			tree.IncludeFile("Old/a.txt", 0, NullLogger.Instance);
			tree.IncludeFile("Old/b.txt", 0, NullLogger.Instance);

			WorkspaceUpdate.SyncBatchBuilder builder = new WorkspaceUpdate.SyncBatchBuilder(MaxCommands, MaxSize);
			tree.GetOptimizedSyncCommands("//ws", 1, builder);

			Assert.Equal(["//ws/...@1"], builder.Batches.SelectMany(x => x));
			Assert.True(builder.HasWildcards);
		}

		[Theory]
		[InlineData(true, false, true)]		// Whole folder: the transfer needs the limit map
		[InlineData(false, false, false)]	// Fast Sync: the tree doesn't track excluded files, so every file is named
		[InlineData(true, true, false)]		// The folder kept an excluded file, so its files are named
		public void HasWildcardsOnlyWhenACommandCoversAFolder(bool canContainExcludedFiles, bool excludeAFile, bool expected)
		{
			WorkspaceUpdate.SyncTree tree = new WorkspaceUpdate.SyncTree(true, canContainExcludedFiles);
			tree.IncludeFile("Engine/a.h", 10, NullLogger.Instance);
			tree.IncludeFile("Engine/b.h", 10, NullLogger.Instance);
			if (excludeAFile)
			{
				tree.ExcludeFile("Engine/c.uasset");
			}

			WorkspaceUpdate.SyncBatchBuilder builder = new WorkspaceUpdate.SyncBatchBuilder(MaxCommands, MaxSize);
			tree.GetOptimizedSyncCommands("//ws", 1, builder);

			Assert.Equal(expected, builder.HasWildcards);
			Assert.Equal(expected, builder.Batches.SelectMany(x => x).Any(x => x.Contains("/...@", System.StringComparison.Ordinal)));
		}

		[Fact]
		public void SingleChangeSyncsHaveNoWildcards()
		{
			// SyncSingleChange never marks folders as wildcard-eligible, so the root's CanUseWildcard = false carries down
			WorkspaceUpdate.SyncTree tree = new WorkspaceUpdate.SyncTree(false, true);
			tree.IncludeFile("Engine/a.h", 10, NullLogger.Instance);

			WorkspaceUpdate.SyncBatchBuilder builder = new WorkspaceUpdate.SyncBatchBuilder(MaxCommands, MaxSize);
			tree.GetOptimizedSyncCommands("//ws", 1, builder);

			Assert.False(builder.HasWildcards);
			Assert.Equal(["//ws/Engine/a.h@1"], builder.Batches.SelectMany(x => x));
		}

		[Fact]
		public void OrderLargestFirstPutsDeletesFirstThenTheLargestBatches()
		{
			WorkspaceUpdate.SyncBatchBuilder builder = new WorkspaceUpdate.SyncBatchBuilder(MaxCommands, MaxSize, keepDirectoriesTogether: true);
			builder.Add("//ws/Small/1.h@1", 10, "//ws/Small");
			builder.Add("//ws/Gone/2.h#0", 0, "//ws/Gone");
			builder.Add("//ws/Big/3.uasset@1", 90, "//ws/Big");
			builder.Add("//ws/Big/4.uasset@1", 90, "//ws/Big");
			builder.Add("//ws/Medium/5.uasset@1", 50, "//ws/Medium");

			builder.OrderLargestFirst();

			List<List<string>> batches = builder.Batches.ToList();
			Assert.Equal(new[] { "//ws/Gone/2.h#0" }, batches[0]);
			Assert.Equal(new[] { "//ws/Big/3.uasset@1", "//ws/Big/4.uasset@1" }, batches[1]);
			Assert.Equal(new[] { "//ws/Medium/5.uasset@1" }, batches[2]);
			Assert.Equal(new[] { "//ws/Small/1.h@1" }, batches[3]);
		}

		[Fact]
		public void OnlyEnabledForMultithreadedNativeConnectionsOnLinux()
		{
			using PerforceConnection commandLine = new PerforceConnection(PerforceSettings.Default, NullLogger.Instance);
			Assert.False(WorkspaceUpdate.ShouldKeepDirectoriesTogether(commandLine, 4));
			Assert.False(WorkspaceUpdate.ShouldKeepDirectoriesTogether(commandLine, 1));
		}
	}
}

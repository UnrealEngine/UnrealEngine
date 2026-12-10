// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging.Abstractions;
using Microsoft.VisualStudio.TestTools.UnitTesting;
using UnrealBuildBase;
using UnrealBuildTool.Tests.TestUtilities;

namespace UnrealBuildTool.Tests;

/// <summary>
/// Tests for running project file generators concurrently
/// </summary>
[TestClass]
public class GenerateProjectFilesModeTests
{
	/// <summary>
	/// Checks that a generator that can run concurrently runs alongside a generator that cannot
	/// </summary>
	[TestMethod]
	public void TestConcurrentFormatRunsAlongsideOthers()
	{
		HashSet<ProjectFileFormat> formats = GenerateProjectFilesMode.SelectConcurrentFormats([(ProjectFileFormat.VisualStudio2026, false), (ProjectFileFormat.VProject, true)]);
		Assert.IsTrue(formats.SetEquals([ProjectFileFormat.VProject]));
	}

	/// <summary>
	/// Checks that a concurrent generator listed first still runs alongside the others
	/// </summary>
	[TestMethod]
	public void TestConcurrentFormatListedFirstRunsAlongsideOthers()
	{
		HashSet<ProjectFileFormat> formats = GenerateProjectFilesMode.SelectConcurrentFormats([(ProjectFileFormat.VProject, true), (ProjectFileFormat.VisualStudio2026, false)]);
		Assert.IsTrue(formats.SetEquals([ProjectFileFormat.VProject]));
	}

	/// <summary>
	/// Checks that a single generator does not run concurrently
	/// </summary>
	[TestMethod]
	public void TestSingleFormatRunsInOrder()
	{
		Assert.AreEqual(0, GenerateProjectFilesMode.SelectConcurrentFormats([(ProjectFileFormat.VProject, true)]).Count);
	}

	/// <summary>
	/// Checks that a concurrent generator leaves the primary project location files to a generator that runs in order and writes them
	/// </summary>
	[TestMethod]
	public void TestLocationFilesWrittenByGeneratorInOrder()
	{
		HashSet<ProjectFileFormat> concurrentFormats = [ProjectFileFormat.VProject];
		Assert.IsNull(GenerateProjectFilesMode.SelectConcurrentLocationWriter([(ProjectFileFormat.VisualStudio2026, true), (ProjectFileFormat.VProject, true)], concurrentFormats));
	}

	/// <summary>
	/// Checks that a concurrent generator writes the primary project location files when the generator that runs in order does not
	/// </summary>
	[TestMethod]
	public void TestLocationFilesWrittenByConcurrentGenerator()
	{
		HashSet<ProjectFileFormat> concurrentFormats = [ProjectFileFormat.VProject];
		Assert.AreEqual(ProjectFileFormat.VProject, GenerateProjectFilesMode.SelectConcurrentLocationWriter([(ProjectFileFormat.Rider, false), (ProjectFileFormat.VProject, true)], concurrentFormats));
		Assert.AreEqual(ProjectFileFormat.VProject, GenerateProjectFilesMode.SelectConcurrentLocationWriter([(ProjectFileFormat.VProject, true), (ProjectFileFormat.VisualStudioWorkspace, false)], concurrentFormats));
	}

	/// <summary>
	/// Checks that only the first concurrent generator writes the primary project location files
	/// </summary>
	[TestMethod]
	public void TestLocationFilesWrittenByFirstConcurrentGenerator()
	{
		HashSet<ProjectFileFormat> concurrentFormats = [ProjectFileFormat.VProject, ProjectFileFormat.VisualStudioCode];
		Assert.AreEqual(ProjectFileFormat.VProject, GenerateProjectFilesMode.SelectConcurrentLocationWriter([(ProjectFileFormat.Rider, false), (ProjectFileFormat.VProject, true), (ProjectFileFormat.VisualStudioCode, true)], concurrentFormats));
	}

	/// <summary>
	/// Checks that no generator writes the primary project location files when none runs the shared generation steps
	/// </summary>
	[TestMethod]
	public void TestLocationFilesNotWrittenWithoutSharedSteps()
	{
		HashSet<ProjectFileFormat> concurrentFormats = [];
		Assert.IsNull(GenerateProjectFilesMode.SelectConcurrentLocationWriter([(ProjectFileFormat.Rider, false), (ProjectFileFormat.VisualStudioWorkspace, false)], concurrentFormats));
	}

	/// <summary>
	/// Checks that the first generator runs in order when every generator could run concurrently
	/// </summary>
	[TestMethod]
	public void TestFirstFormatRunsInOrderWhenAllCouldRunConcurrently()
	{
		HashSet<ProjectFileFormat> formats = GenerateProjectFilesMode.SelectConcurrentFormats([(ProjectFileFormat.VProject, true), (ProjectFileFormat.VisualStudioCode, true)]);
		Assert.IsTrue(formats.SetEquals([ProjectFileFormat.VisualStudioCode]));
	}

	/// <summary>
	/// Checks that generators that cannot run concurrently run in order
	/// </summary>
	[TestMethod]
	public void TestNoConcurrentFormats()
	{
		Assert.AreEqual(0, GenerateProjectFilesMode.SelectConcurrentFormats([(ProjectFileFormat.VisualStudio2026, false), (ProjectFileFormat.VisualStudioCode, false)]).Count);
	}

	/// <summary>
	/// Checks that generators share one file hash cache per directory, and that its last user saves it
	/// </summary>
	[TestMethod]
	public async Task TestFileHashCacheIsSharedAndSavedByLastUserAsync()
	{
		using SafeTestDirectory testDirectory = TestDirs.Create();
		DirectoryReference root = new(testDirectory.TemporaryDirectory);
		FileReference cacheFile = FileReference.Combine(root, "FileHashCache.bin");
		FileHashCache first = ProjectFileGenerator.AcquireFileHashCache(root, NullLogger.Instance);
		FileHashCache second = ProjectFileGenerator.AcquireFileHashCache(root, NullLogger.Instance);
		Assert.AreSame(first, second);

		await first.WriteFileIfChangedAsync(FileItem.GetItemByFileReference(FileReference.Combine(root, "Written.txt")), "Contents", NullLogger.Instance, allowAsync: false);

		await ProjectFileGenerator.ReleaseFileHashCacheAsync(root, NullLogger.Instance);
		Assert.IsFalse(FileReference.Exists(cacheFile), "The cache was saved while another generator still used it");

		await ProjectFileGenerator.ReleaseFileHashCacheAsync(root, NullLogger.Instance);
		Assert.IsTrue(FileReference.Exists(cacheFile), "The cache was not saved by its last user");

		FileHashCache third = ProjectFileGenerator.AcquireFileHashCache(root, NullLogger.Instance);
		Assert.AreNotSame(first, third);
		await ProjectFileGenerator.ReleaseFileHashCacheAsync(root, NullLogger.Instance);
	}

	/// <summary>
	/// Checks that each generator flow, including its parallel workers, sees its own current generator
	/// </summary>
	[TestMethod]
	public async Task TestCurrentIsLocalToEachFlowAsync()
	{
		ProjectFileGenerator first = (ProjectFileGenerator)RuntimeHelpers.GetUninitializedObject(typeof(VCProjectFileGenerator));
		ProjectFileGenerator second = (ProjectFileGenerator)RuntimeHelpers.GetUninitializedObject(typeof(VProjectFileGenerator));
		using Barrier bothFlowsSet = new(2);

		Task<int> RunFlowAsync(ProjectFileGenerator generator) => Task.Run(() =>
		{
			ProjectFileGenerator.Current = generator;
			Assert.IsTrue(bothFlowsSet.SignalAndWait(TimeSpan.FromMinutes(1)), "The other flow did not start");
			int mismatchCount = 0;
			Parallel2.For(0, 1000, _ =>
			{
				if (ProjectFileGenerator.Current != generator)
				{
					Interlocked.Increment(ref mismatchCount);
				}
			});
			return mismatchCount;
		});

		int[] mismatches = await Task.WhenAll(RunFlowAsync(first), RunFlowAsync(second));

		Assert.AreEqual(0, mismatches[0], "Workers of the first flow saw another generator");
		Assert.AreEqual(0, mismatches[1], "Workers of the second flow saw another generator");
		Assert.IsNull(ProjectFileGenerator.Current);
	}
}

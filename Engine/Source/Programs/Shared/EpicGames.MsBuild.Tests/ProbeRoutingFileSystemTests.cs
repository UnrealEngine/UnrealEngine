// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.IO;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.MsBuild.Tests;

[TestClass]
public sealed class ProbeRoutingFileSystemTests
{
	[TestMethod]
	public void ConcurrentEvaluationsEachRecordTheirOwnProbes()
	{
		RegisterMsBuild();

		(string[] first, string[] second) = ProbeInConcurrentEvaluations(s_firstPath, s_secondPath);

		Assert.IsTrue(first.SequenceEqual([s_firstPath]));
		Assert.IsTrue(second.SequenceEqual([s_secondPath]));
	}

	[TestMethod]
	public void WorkAnEvaluationStartsRecordsToIt()
	{
		RegisterMsBuild();

		Assert.IsTrue(ProbeFromStartedWork(s_firstPath).SequenceEqual([s_firstPath]));
	}

	[TestMethod]
	public void ProbesAfterAnEvaluationAreNotRecordedToIt()
	{
		RegisterMsBuild();

		Assert.IsTrue(ProbeAfterEvaluation(s_firstPath, s_secondPath).SequenceEqual([s_firstPath]));
	}

	/// <summary>
	/// A path that doesn't exist, for an evaluation to test for
	/// </summary>
	private static readonly string s_firstPath = Path.Combine(Path.GetTempPath(), $"{Guid.NewGuid():N}.props");

	/// <summary>
	/// Another path that doesn't exist
	/// </summary>
	private static readonly string s_secondPath = Path.Combine(Path.GetTempPath(), $"{Guid.NewGuid():N}.props");

	/// <summary>
	/// Registers MSBuild, whose assemblies the file systems derive from, or makes the test inconclusive if it can't.
	/// </summary>
	private static void RegisterMsBuild()
	{
		RunningDotnet dotnet = new();
		DirectoryReference sdkDirectory = DirectoryReference.Combine(dotnet.DotnetDirectory, "sdk");
		int sdkCount = DirectoryReference.Exists(sdkDirectory) ? DirectoryReference.EnumerateDirectories(sdkDirectory).Count() : 0;
		if (sdkCount != 1)
		{
			Assert.Inconclusive($"MSBuild loads from an install with one SDK, such as the engine's bundled dotnet; {dotnet.DotnetDirectory} has {sdkCount}");
		}
		MsBuildSupport.RegisterMsBuildPath(dotnet);
	}

	/// <summary>
	/// Runs two evaluations at once on threads of their own, each testing for a path once both have started.
	/// </summary>
	/// <remarks>
	/// Not inlined, since MSBuild's assemblies can only load once <see cref="RegisterMsBuild"/> has run.
	/// </remarks>
	/// <param name="firstPath">Path the first evaluation tests for</param>
	/// <param name="secondPath">Path the second evaluation tests for</param>
	/// <returns>The paths each evaluation recorded</returns>
	[MethodImpl(MethodImplOptions.NoInlining)]
	private static (string[] First, string[] Second) ProbeInConcurrentEvaluations(string firstPath, string secondPath)
	{
		ProbeRoutingFileSystem fileSystem = new();
		ProbeRecordingFileSystem first = new();
		ProbeRecordingFileSystem second = new();
		using Barrier barrier = new(2);
		Thread firstEvaluation = new(() => fileSystem.Evaluate(first, _ => ProbeOnceBothStarted(fileSystem, barrier, firstPath)));
		Thread secondEvaluation = new(() => fileSystem.Evaluate(second, _ => ProbeOnceBothStarted(fileSystem, barrier, secondPath)));
		firstEvaluation.Start();
		secondEvaluation.Start();
		firstEvaluation.Join();
		secondEvaluation.Join();
		return ([.. first.Paths.Keys], [.. second.Paths.Keys]);
	}

	/// <summary>
	/// Tests for a path once the other evaluation has started too.
	/// </summary>
	/// <param name="fileSystem">File system to test through</param>
	/// <param name="barrier">Barrier both evaluations wait at</param>
	/// <param name="path">Path to test for</param>
	/// <returns>Whether the path exists</returns>
	[MethodImpl(MethodImplOptions.NoInlining)]
	private static bool ProbeOnceBothStarted(ProbeRoutingFileSystem fileSystem, Barrier barrier, string path)
	{
		barrier.SignalAndWait();
		return fileSystem.FileOrDirectoryExists(path);
	}

	/// <summary>
	/// Runs an evaluation that tests for a path from work it starts on the thread pool.
	/// </summary>
	/// <remarks>
	/// Not inlined, since MSBuild's assemblies can only load once <see cref="RegisterMsBuild"/> has run.
	/// </remarks>
	/// <param name="path">Path to test for</param>
	/// <returns>The paths the evaluation recorded</returns>
	[MethodImpl(MethodImplOptions.NoInlining)]
	private static string[] ProbeFromStartedWork(string path)
	{
		ProbeRoutingFileSystem fileSystem = new();
		ProbeRecordingFileSystem probes = new();
		fileSystem.Evaluate(probes, _ => Task.Run(() => fileSystem.FileOrDirectoryExists(path)).Result);
		return [.. probes.Paths.Keys];
	}

	/// <summary>
	/// Runs an evaluation that tests for a path, then tests for another after it.
	/// </summary>
	/// <remarks>
	/// Not inlined, since MSBuild's assemblies can only load once <see cref="RegisterMsBuild"/> has run.
	/// </remarks>
	/// <param name="pathDuring">Path the evaluation tests for</param>
	/// <param name="pathAfter">Path tested for after the evaluation</param>
	/// <returns>The paths the evaluation recorded</returns>
	[MethodImpl(MethodImplOptions.NoInlining)]
	private static string[] ProbeAfterEvaluation(string pathDuring, string pathAfter)
	{
		ProbeRoutingFileSystem fileSystem = new();
		ProbeRecordingFileSystem probes = new();
		fileSystem.Evaluate(probes, _ => fileSystem.FileOrDirectoryExists(pathDuring));
		fileSystem.FileOrDirectoryExists(pathAfter);
		return [.. probes.Paths.Keys];
	}
}

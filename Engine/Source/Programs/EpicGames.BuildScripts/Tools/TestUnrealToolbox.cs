// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Threading.Tasks;
using AutomationTool;
using EpicGames.BuildGraph;
using EpicGames.Core;
using UnrealBuildBase;

namespace EpicGames.BuildScripts.Tools;

/// <summary>
/// Tests UnrealToolbox.
/// </summary>
public class TestUnrealToolbox : BgGraphBuilder
{
	private static FileReference TestProject =>
		FileReference.Combine(
			Unreal.RootDirectory,
			"Engine",
			"Source",
			"Programs",
			"UnrealToolbox.Tests",
			"UnrealToolbox.Tests.csproj"
		);

	private static DirectoryReference TestResultsDir =>
		DirectoryReference.Combine(
			Unreal.EngineProgramSavedDirectory,
			"AutomationTool",
			"Saved",
			"Logs",
			"UnrealToolboxTests"
		);

	/// <inheritdoc/>
	public override BgGraph CreateGraph()
	{
		BgAgent agent = new(name: "UnrealToolbox Tests", type: "Win64");

		BgNode testNode = agent.AddNode(
			name: "Test UnrealToolbox Windows",
			func: TestUnrealToolboxAsync
		);

		BgAgent macAgent = new(name: "UnrealToolbox Mac Tests", type: "TestMacArm64");
		BgNode macTestNode = macAgent.AddNode(
			name: "Test UnrealToolbox Mac",
			func: TestUnrealToolboxAsync
		);

		return new BgGraph(new BgAggregate("Test UnrealToolbox", [testNode, macTestNode]));
	}

	private static Task TestUnrealToolboxAsync()
	{
		if (DirectoryReference.Exists(TestResultsDir))
		{
			DirectoryReference.Delete(TestResultsDir, bRecursive: true);
		}

		FileReference diagLog = FileReference.Combine(TestResultsDir, "vstest.diag.log");

		List<string> arguments =
		[
			"test",
			TestProject.FullName,
			"-c",
			"Analyze",
			"--nologo",
			"--logger:trx",
			"--logger:console;verbosity=normal",
			"--results-directory",
			TestResultsDir.FullName,
			"--diag",
			diagLog.FullName,
			"--blame-hang-timeout",
			"5m",
			"--blame-hang-dump-type",
			"mini",
			"--",
			"xUnit.ParallelizeTestCollections=false",
		];

		DotNetCommand.Run(CommandLineArguments.Join(arguments), workingDirectory: Unreal.RootDirectory);

		return Task.CompletedTask;
	}
}

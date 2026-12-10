// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.Reflection;
using AutomationTool;
using EpicGames.BuildGraph;
using EpicGames.BuildScripts.Tools;
using EpicGames.Core;
using EpicGames.Horde.Utilities;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.BuildScripts.Tests;

[TestClass]
public class BuildUgsTests
{
	[TestMethod]
	public void GraphPreservesAgentsTargetsAndDependencies()
	{
		BgGraph graph = new BuildUgs().CreateGraph();

		Assert.AreEqual(2, graph.Agents.Count);
		CollectionAssert.AreEqual(
			new List<string> { "Win64" },
			graph.NameToAgent["UnrealGameSync Agent"].PossibleTypes
		);
		CollectionAssert.AreEqual(
			new List<string> { "Mac" },
			graph.NameToAgent["UnrealGameSync Mac Agent"].PossibleTypes
		);

		Dictionary<string, List<string>> dependencies = new()
		{
			["Build UnrealGameSync"] = [],
			["Test UnrealGameSyncShared"] = [],
			["Build UnrealGameSync Installer"] = ["Build UnrealGameSync"],
			["Publish UnrealGameSync Installer Horde"] = ["Build UnrealGameSync Installer"],
			["Build UnrealGameSync Zip"] = ["Build UnrealGameSync"],
			["Publish Unstable"] = ["Build UnrealGameSync"],
			["Publish Unstable Zip"] = ["Build UnrealGameSync Zip"],
			["Publish Live"] = ["Build UnrealGameSync"],
			["Publish Live Zip"] = ["Build UnrealGameSync Zip"],
			["Publish Live Horde"] = ["Build UnrealGameSync Zip"],
			["Build UnrealGameSyncCmd Linux"] = [],
			["Publish UnrealGameSyncCmd Linux"] = ["Build UnrealGameSyncCmd Linux"],
			["Build UnrealGameSyncCmd Mac-X64"] = [],
			["Build UnrealGameSyncCmd Mac-Arm64"] = [],
			["Publish UnrealGameSyncCmd Mac"] =
			[
				"Build UnrealGameSyncCmd Mac-X64",
				"Build UnrealGameSyncCmd Mac-Arm64",
			],
		};

		CollectionAssert.AreEquivalent(dependencies.Keys.ToList(), graph.NameToNode.Keys.ToList());
		foreach ((string name, List<string> requiredNodes) in dependencies)
		{
			BgNode node = graph.NameToNode[name];
			CollectionAssert.AreEquivalent(
				requiredNodes,
				node.InputRefs.Select(x => x.ProducingNode.Name).ToList(),
				name
			);
			Assert.AreEqual(0, node.OrderRefs.Count, name);
		}

		CollectionAssert.AreEqual(new List<string>
		{
			"Build UnrealGameSyncCmd Mac-X64",
			"Build UnrealGameSyncCmd Mac-Arm64",
			"Publish UnrealGameSyncCmd Mac",
		}, graph.NameToAgent["UnrealGameSync Mac Agent"].Nodes.Select(x => x.Name).ToList());

		Assert.AreEqual(3, graph.NameToAggregate.Count);
		AssertAggregate(graph, "Publish Unstable With Zip", ["Publish Unstable", "Publish Unstable Zip"]);
		AssertAggregate(graph, "Publish Live With Zip", ["Publish Live", "Publish Live Zip"]);
		AssertAggregate(graph, "Build And Test UnrealGameSync", ["Build UnrealGameSync", "Test UnrealGameSyncShared"]);
	}

	[TestMethod]
	[DataRow("Release", "osx-x64", false)]
	[DataRow("Release", "linux-x64", false)]
	[DataRow("Release", "win-x64", true)]
	[DataRow("ReleaseAutoUpdate", "win-x64", true)]
	[DataRow("Release", "linux-x64", true)]
	[DataRow("Release", "osx-arm64", true)]
	public void PublishArgumentsPreservePathsRuntimeAndVersion(string configuration, string runtime, bool selfContained)
	{
		DirectoryReference rootDir = new(Path.Combine(Path.GetTempPath(), "UGS workspace with spaces"));
		FileReference project = FileReference.Combine(rootDir, "UnrealGameSyncCmd.csproj");
		DirectoryReference outputDir = DirectoryReference.Combine(rootDir, "Output with spaces");
		List<string> versionArguments =
		[
			"/p:Version=6.0.1.0",
			"/p:InformationalVersion=++UE6+Main-CL-123-PF-456",
		];

		List<string> arguments = BuildUgs.GetPublishArguments(
			project,
			outputDir,
			configuration,
			runtime,
			selfContained,
			versionArguments
		);
		CollectionAssert.AreEqual(new List<string>
		{
			"publish",
			project.FullName,
			$"--output={outputDir.FullName}",
			selfContained ? "--self-contained" : "--no-self-contained",
			"-c",
			configuration,
			"-r",
			runtime,
			"/p:Optimize=true",
			versionArguments[0],
			versionArguments[1],
		}, arguments);
		AssertRoundTrip(arguments);
	}

	[TestMethod]
	[DataRow("osx-x64", "ugs")]
	[DataRow("osx-arm64", "ugs")]
	[DataRow("linux-x64", "ugs")]
	[DataRow("win-x64", "ugs.exe")]
	public void ToolboxManifestUsesRuntimeExecutableName(string runtime, string expectedFileName)
	{
		const string SharedManifest = """
			{
				"installCommand": { "fileName": "ugs.exe", "arguments": [ "install" ] },
				"uninstallCommand": { "fileName": "ugs.exe", "arguments": [ "uninstall" ] }
			}
			""";

		string manifest = BuildUgs.GetToolboxManifestForRuntime(SharedManifest, runtime);

		StringAssert.Contains(manifest, $"\"installCommand\": {{ \"fileName\": \"{expectedFileName}\", \"arguments\": [ \"install\" ] }}");
		StringAssert.Contains(manifest, $"\"uninstallCommand\": {{ \"fileName\": \"{expectedFileName}\", \"arguments\": [ \"uninstall\" ] }}");
	}

	[TestMethod]
	[DoNotParallelize]
	[DataRow(null, null, "Unknown-CL-123")]
	[DataRow("//UE6/Main", null, "++UE6+Main-CL-123")]
	[DataRow("//UE6/Main", "", "++UE6+Main-CL-123")]
	[DataRow("//UE6/Main", "invalid", "++UE6+Main-CL-123")]
	[DataRow("//UE6/Main", "456", "++UE6+Main-CL-123-PF-456")]
	[DataRow("//UE6/Main", "0", "++UE6+Main-CL-123-PF-0")]
	public void InformationalVersionReadsHordePreflightChange(string? branch, string? preflight, string expected)
	{
		// Disable P4 without initializing UAT, preserving its previous (possibly uninitialized) state.
		FieldInfo p4EnabledField = typeof(CommandUtils).GetField(
			"bP4Enabled",
			BindingFlags.Static | BindingFlags.NonPublic
		)!;
		object? previousP4Enabled = p4EnabledField.GetValue(null);
		string? previousBranch = Environment.GetEnvironmentVariable(EnvVarNames.BuildRootP4);
		string? previousChange = Environment.GetEnvironmentVariable(EnvVarNames.Changelist);
		string? previousPreflight = Environment.GetEnvironmentVariable(HordeEnvKeys.PreflightChange);
		try
		{
			p4EnabledField.SetValue(null, false);
			Environment.SetEnvironmentVariable(EnvVarNames.BuildRootP4, branch);
			Environment.SetEnvironmentVariable(EnvVarNames.Changelist, "123");
			Environment.SetEnvironmentVariable(HordeEnvKeys.PreflightChange, preflight);
			Assert.AreEqual(expected, BuildUgs.GetInformationalVersion());
		}
		finally
		{
			Environment.SetEnvironmentVariable(HordeEnvKeys.PreflightChange, previousPreflight);
			Environment.SetEnvironmentVariable(EnvVarNames.Changelist, previousChange);
			Environment.SetEnvironmentVariable(EnvVarNames.BuildRootP4, previousBranch);
			p4EnabledField.SetValue(null, previousP4Enabled);
		}
	}

	private static void AssertAggregate(BgGraph graph, string name, List<string> nodes)
	{
		CollectionAssert.AreEquivalent(nodes, graph.NameToAggregate[name].RequiredNodes.Select(x => x.Name).ToList());
	}

	private static void AssertRoundTrip(List<string> arguments)
	{
		CollectionAssert.AreEqual(arguments, CommandLineArguments.Split(CommandLineArguments.Join(arguments)));
	}
}

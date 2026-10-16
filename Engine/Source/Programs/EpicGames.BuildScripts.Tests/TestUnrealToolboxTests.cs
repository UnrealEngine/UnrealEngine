// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Linq;
using EpicGames.BuildGraph;
using EpicGames.BuildScripts.Tools;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.BuildScripts.Tests;

/// <summary>
/// Verifies the Toolbox preflight graph.
/// </summary>
[TestClass]
public class TestUnrealToolboxTests
{
	/// <summary>
	/// Verifies that the existing target requires tests on both configured platforms.
	/// </summary>
	[TestMethod]
	public void ExistingPreflightTargetRequiresIndependentWindowsAndMacTests()
	{
		BgGraph graph = new TestUnrealToolbox().CreateGraph();
		BgAggregate preflight = graph.NameToAggregate["Test UnrealToolbox"];

		CollectionAssert.AreEquivalent(
			new List<string> { "Test UnrealToolbox Windows", "Test UnrealToolbox Mac" },
			preflight.RequiredNodes.Select(x => x.Name).ToList()
		);
		Assert.AreEqual(2, graph.NameToNode.Count);

		BgNode windowsNode = graph.NameToNode["Test UnrealToolbox Windows"];
		BgNode macNode = graph.NameToNode["Test UnrealToolbox Mac"];
		CollectionAssert.AreEqual(new List<string> { "Win64" }, windowsNode.Agent!.PossibleTypes);
		CollectionAssert.AreEqual(new List<string> { "TestMacArm64" }, macNode.Agent!.PossibleTypes);
		Assert.AreEqual(0, windowsNode.InputDependencies.Count);
		Assert.AreEqual(0, macNode.InputDependencies.Count);
	}
}

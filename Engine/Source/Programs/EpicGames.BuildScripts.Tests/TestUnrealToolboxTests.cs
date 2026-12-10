// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
	/// Verifies that the existing target requires tests on every configured platform.
	/// </summary>
	[TestMethod]
	public void ExistingPreflightTargetRequiresIndependentWindowsMacAndLinuxTests()
	{
		BgGraph graph = new TestUnrealToolbox().CreateGraph();
		BgAggregate preflight = graph.NameToAggregate["Test UnrealToolbox"];

		CollectionAssert.AreEquivalent(
			new List<string> { "Test UnrealToolbox Windows", "Test UnrealToolbox Mac", "Test UnrealToolbox Linux" },
			preflight.RequiredNodes.Select(x => x.Name).ToList()
		);
		Assert.AreEqual(3, graph.NameToNode.Count);

		BgNode windowsNode = graph.NameToNode["Test UnrealToolbox Windows"];
		BgNode macNode = graph.NameToNode["Test UnrealToolbox Mac"];
		BgNode linuxNode = graph.NameToNode["Test UnrealToolbox Linux"];
		CollectionAssert.AreEqual(new List<string> { "Win64" }, windowsNode.Agent!.PossibleTypes);
		CollectionAssert.AreEqual(new List<string> { "TestMacArm64" }, macNode.Agent!.PossibleTypes);
		CollectionAssert.AreEqual(new List<string> { "Linux" }, linuxNode.Agent!.PossibleTypes);
		Assert.AreEqual(0, windowsNode.InputDependencies.Count);
		Assert.AreEqual(0, macNode.InputDependencies.Count);
		Assert.AreEqual(0, linuxNode.InputDependencies.Count);
	}
}

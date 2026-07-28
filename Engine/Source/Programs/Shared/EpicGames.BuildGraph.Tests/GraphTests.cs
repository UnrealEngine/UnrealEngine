// Copyright Epic Games, Inc. All Rights Reserved.

using System.Collections.Generic;
using System.Linq;
using System.Threading.Tasks;
using Microsoft.VisualStudio.TestTools.UnitTesting;

namespace EpicGames.BuildGraph.Tests;

/// <summary>
/// Graph-semantics tests (dependency wiring, flattening, agents, aggregates, labels, input
/// reference resolution) authored via the direct builder API. Ported from the original
/// expression/bytecode-VM versions when the VM layer was removed; the assertions are unchanged.
/// </summary>
[TestClass]
public class GraphTests
{
	static Task UpdateVersionFiles() => Task.CompletedTask;
	static Task CompileShooterGameWin64() => Task.CompletedTask;
	static Task CookShooterGameWin64() => Task.CompletedTask;
	static Task PackageShooterGameWin64() => Task.CompletedTask;

	/// <summary>
	/// Finalizes the given nodes into a graph, resolving their dependencies. Assertions read the
	/// same node instances afterwards.
	/// </summary>
	static BgGraphDef BuildGraph(params BgNodeDef[] nodes) => new(nodes);

	[TestMethod]
	public void NodeTest()
	{
		BgAgentDef agent = new("name", "type");
		BgNodeDef node1 = agent.AddNode("Update Version Files", x => UpdateVersionFiles());
		BgNodeDef node2 = agent.AddNode("Compile Shooter Game Win64", x => CompileShooterGameWin64()).Requires(node1);
		BgNodeDef node3 = agent.AddNode("Cook Shooter Game Win64", x => CookShooterGameWin64()).Requires(node2.DefaultOutput);

		BuildGraph(node1, node2, node3);

		Assert.AreEqual("Cook Shooter Game Win64", node3.Name);
		Assert.AreEqual(2, node3.InputDependencies.Count);
		Assert.AreEqual(1, node3.Inputs.Count);
		Assert.AreEqual(0, node3.OptionalInputs.Count);

		BgNodeDef node2Resolved = node3.Inputs[0].ProducingNode;
		Assert.AreEqual("Compile Shooter Game Win64", node2Resolved.Name);
		Assert.AreEqual(1, node2Resolved.InputDependencies.Count);
		Assert.AreEqual(1, node2Resolved.Inputs.Count);
		Assert.AreEqual(0, node2Resolved.OptionalInputs.Count);

		BgNodeDef node1Resolved = node2Resolved.Inputs[0].ProducingNode;
		Assert.AreEqual("Update Version Files", node1Resolved.Name);
		Assert.AreEqual(0, node1Resolved.InputDependencies.Count);
		Assert.AreEqual(0, node1Resolved.Inputs.Count);
		Assert.AreEqual(0, node1Resolved.OptionalInputs.Count);
	}

	[TestMethod]
	public void NodeWithOptionalRequiresTest()
	{
		BgAgentDef agent = new("name", "type");
		BgNodeDef node1 = agent.AddNode("Update Version Files", x => UpdateVersionFiles());

		BgNodeDef node2 = agent.AddNode("Compile Shooter Game Win64", x => CompileShooterGameWin64()).OptionalRequires(node1);

		BgNodeDef node3 = agent.AddNode("Cook Shooter Game Win64", x => CookShooterGameWin64()).OptionalRequires(node2.DefaultOutput);

		BuildGraph(node1, node2, node3);

		Assert.AreEqual("Cook Shooter Game Win64", node3.Name);
		Assert.AreEqual(0, node3.InputDependencies.Count);
		Assert.AreEqual(0, node3.Inputs.Count);
		Assert.AreEqual(1, node3.OptionalInputs.Count);

		BgNodeDef node2Resolved = node3.OptionalInputs[0].ProducingNode;
		Assert.AreEqual("Compile Shooter Game Win64", node2Resolved.Name);
		Assert.AreEqual(0, node2Resolved.InputDependencies.Count);
		Assert.AreEqual(0, node2Resolved.Inputs.Count);
		Assert.AreEqual(1, node2Resolved.OptionalInputs.Count);

		BgNodeDef node1Resolved = node2Resolved.OptionalInputs[0].ProducingNode;
		Assert.AreEqual("Update Version Files", node1Resolved.Name);
		Assert.AreEqual(0, node1Resolved.InputDependencies.Count);
		Assert.AreEqual(0, node1Resolved.Inputs.Count);
		Assert.AreEqual(0, node1Resolved.OptionalInputs.Count);
	}

	[TestMethod]
	public void NodeWithRequiresAndOptionalRequiresTest()
	{
		BgAgentDef agent = new("name", "type");
		BgNodeDef node1 = agent.AddNode("Update Version Files", x => UpdateVersionFiles());

		BgNodeDef node2 = agent.AddNode("Compile Shooter Game Win64", x => CompileShooterGameWin64()).Requires(node1);

		BgNodeDef node3 = agent.AddNode("Cook Shooter Game Win64", x => CookShooterGameWin64()).Requires(node1);

		BgNodeDef node4 = agent.AddNode("Package Shooter Game Win64", x => PackageShooterGameWin64())
			.Requires(node2.DefaultOutput)
			.OptionalRequires(node3.DefaultOutput);

		BuildGraph(node1, node2, node3, node4);

		Assert.AreEqual("Package Shooter Game Win64", node4.Name);
		Assert.AreEqual(2, node4.InputDependencies.Count);
		Assert.AreEqual(1, node4.Inputs.Count);
		Assert.AreEqual(1, node4.OptionalInputs.Count);

		BgNodeDef node3Resolved = node4.OptionalInputs[0].ProducingNode;
		Assert.AreEqual("Cook Shooter Game Win64", node3Resolved.Name);
		Assert.AreEqual(1, node3Resolved.InputDependencies.Count);
		Assert.AreEqual(1, node3Resolved.Inputs.Count);
		Assert.AreEqual(0, node3Resolved.OptionalInputs.Count);

		BgNodeDef node2Resolved = node4.Inputs[0].ProducingNode;
		Assert.AreEqual("Compile Shooter Game Win64", node2Resolved.Name);
		Assert.AreEqual(1, node2Resolved.InputDependencies.Count);
		Assert.AreEqual(1, node2Resolved.Inputs.Count);
		Assert.AreEqual(0, node2Resolved.OptionalInputs.Count);

		BgNodeDef node1Resolved = node2Resolved.Inputs[0].ProducingNode;
		Assert.AreEqual("Update Version Files", node1Resolved.Name);
		Assert.AreEqual(0, node1Resolved.InputDependencies.Count);
		Assert.AreEqual(0, node1Resolved.Inputs.Count);
		Assert.AreEqual(0, node1Resolved.OptionalInputs.Count);
	}

	[TestMethod]
	public void OptionalRequiresChainsThruRequiredDependenciesTest()
	{
		BgAgentDef agent = new("name", "type");
		BgNodeDef node1 = agent.AddNode("Update Version Files", x => UpdateVersionFiles());
		BgNodeDef node2 = agent.AddNode("Compile Shooter Game Win64", x => CompileShooterGameWin64()).Requires(node1);
		BgNodeDef node3 = agent.AddNode("Cook Shooter Game Win64", x => CookShooterGameWin64()).OptionalRequires(node2);

		BuildGraph(node1, node2, node3);

		// Node 3 has no required dependencies
		Assert.IsEmpty(node3.InputDependencies);
		Assert.IsEmpty(node3.Inputs);

		// Flattened outputs from Node 2; includes Node 2's output + Node 1's output
		Assert.HasCount(2, node3.OptionalInputs);
		Assert.IsTrue(node3.OptionalInputs.Any(x => x.ProducingNode.Name == "Update Version Files"));
		Assert.IsTrue(node3.OptionalInputs.Any(x => x.ProducingNode.Name == "Compile Shooter Game Win64"));

		// Recursive chain; Node 1 + Node 2
		Assert.HasCount(2, node3.OptionalInputDependencies);
		Assert.IsTrue(node3.OptionalInputDependencies.Any(x => x.Name == "Update Version Files"));
		Assert.IsTrue(node3.OptionalInputDependencies.Any(x => x.Name == "Compile Shooter Game Win64"));
	}

	[TestMethod]
	public void RequiredDependencyChainsThruOptionalDependenciesTest()
	{
		BgAgentDef agent = new("name", "type");
		BgNodeDef node1 = agent.AddNode("Update Version Files", x => UpdateVersionFiles());
		BgNodeDef node2 = agent.AddNode("Compile Shooter Game Win64", x => CompileShooterGameWin64()).OptionalRequires(node1);
		BgNodeDef node3 = agent.AddNode("Cook Shooter Game Win64", x => CookShooterGameWin64()).Requires(node2);

		BuildGraph(node1, node2, node3);

		// When Node 3 requires Node 2 includes:
		// - Node 2 InputDependencies outputs (none)
		// - Node 2 OptionalInputDependencies outputs (Node 1)
		// - Node 2 Outputs
		// Node 3's InputDependencies includes both Node 1 and Node 2
		Assert.HasCount(2, node3.InputDependencies);
		Assert.IsTrue(node3.InputDependencies.Any(x => x.Name == "Compile Shooter Game Win64"));
		Assert.IsTrue(node3.InputDependencies.Any(x => x.Name == "Update Version Files"));

		// Node 3 should have no optional dependencies
		Assert.IsEmpty(node3.OptionalInputDependencies);

		// Node 2's optional dependency on Node 1
		BgNodeDef node2Resolved = node3.InputDependencies.First(x => x.Name == "Compile Shooter Game Win64");
		Assert.IsEmpty(node2Resolved.InputDependencies);
		Assert.HasCount(1, node2Resolved.OptionalInputDependencies);
		Assert.IsTrue(node2Resolved.OptionalInputDependencies.Any(x => x.Name == "Update Version Files"));
	}

	[TestMethod]
	public void GetDirectOptionalInputDependenciesExcludesTransitiveRequiredTest()
	{
		// A --req--> B --opt--> C
		BgAgentDef agent = new("name", "type");
		BgNodeDef node1 = agent.AddNode("Update Version Files", x => UpdateVersionFiles());
		BgNodeDef node2 = agent.AddNode("Compile Shooter Game Win64", x => CompileShooterGameWin64()).Requires(node1);
		BgNodeDef node3 = agent.AddNode("Cook Shooter Game Win64", x => CookShooterGameWin64()).OptionalRequires(node2);

		BuildGraph(node1, node2, node3);

		// Flattened contains both
		Assert.HasCount(2, node3.OptionalInputDependencies);

		// Direct should only contain B (Compile Shooter Game Win64)
		// A (Update Version Files) is transitive through B's required chain
		List<BgNodeDef> directOptionalDeps = [.. node3.GetDirectOptionalInputDependencies()];
		Assert.HasCount(1, directOptionalDeps);
		Assert.AreEqual("Compile Shooter Game Win64", directOptionalDeps[0].Name);
	}

	[TestMethod]
	public void GetDirectInputDependenciesExcludesTransitiveOptionalTest()
	{
		// A --opt--> B --req--> C
		BgAgentDef agent = new("name", "type");
		BgNodeDef node1 = agent.AddNode("Update Version Files", x => UpdateVersionFiles());
		BgNodeDef node2 = agent.AddNode("Compile Shooter Game Win64", x => CompileShooterGameWin64()).OptionalRequires(node1);
		BgNodeDef node3 = agent.AddNode("Cook Shooter Game Win64", x => CookShooterGameWin64()).Requires(node2);

		BuildGraph(node1, node2, node3);

		// Flattened contains both
		Assert.HasCount(2, node3.InputDependencies);

		// Direct should only contain B (Compile Shooter Game Win64)
		// A (Update Version Files) is transitive through B's optional chain
		List<BgNodeDef> directInputDeps = [.. node3.GetDirectInputDependencies()];
		Assert.HasCount(1, directInputDeps);
		Assert.AreEqual("Compile Shooter Game Win64", directInputDeps[0].Name);
	}

	[TestMethod]
	public void AgentTest()
	{
		BgAgentDef agent = new("TestAgent", "win64", "incremental");

		Assert.AreEqual("TestAgent", agent.Name);

		Assert.AreEqual(2, agent.PossibleTypes.Count);
		Assert.AreEqual("win64", agent.PossibleTypes[0]);
		Assert.AreEqual("incremental", agent.PossibleTypes[1]);
	}

	[TestMethod]
	public void AggregateTest()
	{
		BgAgentDef agent = new("test", "test");

		BgNodeDef node1 = agent.AddNode("Update Version Files", x => UpdateVersionFiles());
		BgNodeDef node2 = agent.AddNode("Compile Shooter Game Win64", x => CompileShooterGameWin64());

		BgLabelDef label = new("name", "category");
		BgAggregateDef aggregate = new("All nodes", [node1, node2], label);

		BuildGraph(node1, node2);

		Assert.AreEqual("All nodes", aggregate.Name);

		BgNodeDef aggNode1 = aggregate.RequiredNodes.OrderBy(x => x.Name).ElementAt(0);
		Assert.AreEqual("Compile Shooter Game Win64", aggNode1.Name);

		BgNodeDef aggNode2 = aggregate.RequiredNodes.OrderBy(x => x.Name).ElementAt(1);
		Assert.AreEqual("Update Version Files", aggNode2.Name);

		Assert.IsNotNull(aggregate.Label);
		Assert.AreEqual("name", aggregate.Label!.DashboardName);
		Assert.AreEqual("category", aggregate.Label!.DashboardCategory);
	}

	[TestMethod]
	public void LabelTest()
	{
		BgLabelDef label = new("name", "category", "ugsBadge", "ugsProject", BgLabelChange.Code);

		Assert.AreEqual("name", label.DashboardName);
		Assert.AreEqual("category", label.DashboardCategory);
		Assert.AreEqual("ugsBadge", label.UgsBadge);
		Assert.AreEqual("ugsProject", label.UgsProject);
		Assert.AreEqual(BgLabelChange.Code, label.Change);
	}

	[TestMethod]
	public void GraphTest()
	{
		BgAgentDef agent = new("test", "test");

		BgNodeDef node1 = agent.AddNode("Update Version Files", x => UpdateVersionFiles());
		BgNodeDef node2 = agent.AddNode("Compile Shooter Game Win64", x => CompileShooterGameWin64());

		BgAggregateDef aggregate = new("All nodes", [node1, node2], new BgLabelDef("name", "category"));
		BgGraphDef graph = new([node1, node2], aggregate);

		Assert.AreEqual(2, graph.NameToNode.Count);
		Assert.AreEqual(1, graph.NameToAggregate.Count);
		Assert.AreEqual(1, graph.Labels.Count);

		BgNodeDef graphNode1 = graph.NameToNode["Update Version Files"];

		BgNodeDef graphNode2 = graph.NameToNode["Compile Shooter Game Win64"];

		BgLabelDef label = graph.Labels[0];
		Assert.AreEqual("name", label!.DashboardName);
		Assert.AreEqual("category", label!.DashboardCategory);
		Assert.IsTrue(label!.RequiredNodes.Contains(graphNode1));
		Assert.IsTrue(label!.RequiredNodes.Contains(graphNode2));
		Assert.IsTrue(label!.IncludedNodes.Contains(graphNode1));
		Assert.IsTrue(label!.IncludedNodes.Contains(graphNode2));
	}

	[TestMethod]
	public void TryResolveInputReferenceIncludesOptionalInputsTest()
	{
		BgAgentDef agent = new("test", "test");
		BgNodeDef node1 = agent.AddNode("Update Version Files", x => UpdateVersionFiles());
		BgNodeDef node2 = agent.AddNode("Compile Shooter Game Win64", x => CompileShooterGameWin64()).Requires(node1);
		BgNodeDef node3 = agent.AddNode("Cook Shooter Game Win64", x => CookShooterGameWin64()).OptionalRequires(node2);

		BgGraphDef graph = new([node1, node2, node3]);

		// Resolving by node name should return outputs + inputs + optional inputs
		bool resolved = graph.TryResolveInputReference("Cook Shooter Game Win64", out BgNodeOutput[]? outputs);
		Assert.IsTrue(resolved);
		Assert.IsNotNull(outputs);
		Assert.HasCount(3, outputs);

		string[] tagNames = [.. outputs.Select(x => x.TagName)];
		Assert.Contains("#Cook Shooter Game Win64", tagNames);
		Assert.Contains("#Compile Shooter Game Win64", tagNames);
		Assert.Contains("#Update Version Files", tagNames);
	}

	[TestMethod]
	public void TryResolveInputReferenceAggregateIncludesOptionalInputsTest()
	{
		BgAgentDef agent = new("test", "test");
		BgNodeDef node1 = agent.AddNode("Update Version Files", x => UpdateVersionFiles());
		BgNodeDef node2 = agent.AddNode("Compile Shooter Game Win64", x => CompileShooterGameWin64()).OptionalRequires(node1);

		BgAggregateDef aggregate = new("All nodes", node2);
		BgGraphDef graph = new([node1, node2], aggregate);

		// Resolving aggregate should include optional inputs from its required nodes
		bool resolved = graph.TryResolveInputReference("All nodes", out BgNodeOutput[]? outputs);
		Assert.IsTrue(resolved);
		Assert.IsNotNull(outputs);
		Assert.HasCount(2, outputs);

		string[] tagNames = [.. outputs.Select(x => x.TagName)];
		Assert.Contains("#Compile Shooter Game Win64", tagNames);
		Assert.Contains("#Update Version Files", tagNames);
	}
}

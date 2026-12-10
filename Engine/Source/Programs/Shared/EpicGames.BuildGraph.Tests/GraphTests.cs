// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using System.Threading.Tasks;
using EpicGames.Core;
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
	static BgGraph BuildGraph(params BgNode[] nodes) => new(nodes.ToList());

	[TestMethod]
	public void NodeTest()
	{
		BgAgent agent = new("name", "type");
		BgNode node1 = agent.AddNode("Update Version Files", () => UpdateVersionFiles());
		BgNode node2 = agent.AddNode("Compile Shooter Game Win64", () => CompileShooterGameWin64()).Requires(node1);
		BgNode node3 = agent.AddNode("Cook Shooter Game Win64", () => CookShooterGameWin64()).Requires(node2.DefaultOutput);

		BuildGraph(node1, node2, node3);

		Assert.AreEqual("Cook Shooter Game Win64", node3.Name);
		Assert.AreEqual(2, node3.InputDependencies.Count);
		Assert.AreEqual(1, node3.Inputs.Count);
		Assert.AreEqual(0, node3.OptionalInputs.Count);

		BgNode node2Resolved = node3.Inputs[0].ProducingNode;
		Assert.AreEqual("Compile Shooter Game Win64", node2Resolved.Name);
		Assert.AreEqual(1, node2Resolved.InputDependencies.Count);
		Assert.AreEqual(1, node2Resolved.Inputs.Count);
		Assert.AreEqual(0, node2Resolved.OptionalInputs.Count);

		BgNode node1Resolved = node2Resolved.Inputs[0].ProducingNode;
		Assert.AreEqual("Update Version Files", node1Resolved.Name);
		Assert.AreEqual(0, node1Resolved.InputDependencies.Count);
		Assert.AreEqual(0, node1Resolved.Inputs.Count);
		Assert.AreEqual(0, node1Resolved.OptionalInputs.Count);
	}

	[TestMethod]
	public void NodeWithOptionalRequiresTest()
	{
		BgAgent agent = new("name", "type");
		BgNode node1 = agent.AddNode("Update Version Files", () => UpdateVersionFiles());

		BgNode node2 = agent.AddNode("Compile Shooter Game Win64", () => CompileShooterGameWin64()).OptionalRequires(node1);

		BgNode node3 = agent.AddNode("Cook Shooter Game Win64", () => CookShooterGameWin64()).OptionalRequires(node2.DefaultOutput);

		BuildGraph(node1, node2, node3);

		Assert.AreEqual("Cook Shooter Game Win64", node3.Name);
		Assert.AreEqual(0, node3.InputDependencies.Count);
		Assert.AreEqual(0, node3.Inputs.Count);
		Assert.AreEqual(1, node3.OptionalInputs.Count);

		BgNode node2Resolved = node3.OptionalInputs[0].ProducingNode;
		Assert.AreEqual("Compile Shooter Game Win64", node2Resolved.Name);
		Assert.AreEqual(0, node2Resolved.InputDependencies.Count);
		Assert.AreEqual(0, node2Resolved.Inputs.Count);
		Assert.AreEqual(1, node2Resolved.OptionalInputs.Count);

		BgNode node1Resolved = node2Resolved.OptionalInputs[0].ProducingNode;
		Assert.AreEqual("Update Version Files", node1Resolved.Name);
		Assert.AreEqual(0, node1Resolved.InputDependencies.Count);
		Assert.AreEqual(0, node1Resolved.Inputs.Count);
		Assert.AreEqual(0, node1Resolved.OptionalInputs.Count);
	}

	[TestMethod]
	public void NodeWithRequiresAndOptionalRequiresTest()
	{
		BgAgent agent = new("name", "type");
		BgNode node1 = agent.AddNode("Update Version Files", () => UpdateVersionFiles());

		BgNode node2 = agent.AddNode("Compile Shooter Game Win64", () => CompileShooterGameWin64()).Requires(node1);

		BgNode node3 = agent.AddNode("Cook Shooter Game Win64", () => CookShooterGameWin64()).Requires(node1);

		BgNode node4 = agent.AddNode("Package Shooter Game Win64", () => PackageShooterGameWin64())
			.Requires(node2.DefaultOutput)
			.OptionalRequires(node3.DefaultOutput);

		BuildGraph(node1, node2, node3, node4);

		Assert.AreEqual("Package Shooter Game Win64", node4.Name);
		Assert.AreEqual(2, node4.InputDependencies.Count);
		Assert.AreEqual(1, node4.Inputs.Count);
		Assert.AreEqual(1, node4.OptionalInputs.Count);

		BgNode node3Resolved = node4.OptionalInputs[0].ProducingNode;
		Assert.AreEqual("Cook Shooter Game Win64", node3Resolved.Name);
		Assert.AreEqual(1, node3Resolved.InputDependencies.Count);
		Assert.AreEqual(1, node3Resolved.Inputs.Count);
		Assert.AreEqual(0, node3Resolved.OptionalInputs.Count);

		BgNode node2Resolved = node4.Inputs[0].ProducingNode;
		Assert.AreEqual("Compile Shooter Game Win64", node2Resolved.Name);
		Assert.AreEqual(1, node2Resolved.InputDependencies.Count);
		Assert.AreEqual(1, node2Resolved.Inputs.Count);
		Assert.AreEqual(0, node2Resolved.OptionalInputs.Count);

		BgNode node1Resolved = node2Resolved.Inputs[0].ProducingNode;
		Assert.AreEqual("Update Version Files", node1Resolved.Name);
		Assert.AreEqual(0, node1Resolved.InputDependencies.Count);
		Assert.AreEqual(0, node1Resolved.Inputs.Count);
		Assert.AreEqual(0, node1Resolved.OptionalInputs.Count);
	}

	[TestMethod]
	public void EmptyAggregateIsRegisteredAndResolvableTest()
	{
		BgGraph graph = new(new BgAggregate("Localize All FN Projects", []));

		// Graphs built around an empty aggregate (e.g. debug/dry-run paths) must still register the
		// aggregate so -Target= resolution succeeds and resolves to zero nodes.
		Assert.IsTrue(graph.TryResolveReference("Localize All FN Projects", out BgNode[]? nodes));
		Assert.IsEmpty(nodes);
	}

	[TestMethod]
	public void OrderDependenciesIncludeInputDependenciesTest()
	{
		BgAgent agent = new("name", "type");
		BgNode node1 = agent.AddNode("Update Version Files", () => UpdateVersionFiles());
		BgNode node2 = agent.AddNode("Compile Shooter Game Win64", () => CompileShooterGameWin64())
			.Requires(node1);
		BgNode node3 = agent.AddNode("Cook Shooter Game Win64", () => CookShooterGameWin64());
		BgNode node4 = agent.AddNode("Package Shooter Game Win64", () => PackageShooterGameWin64())
			.Requires(node2)
			.OptionalRequires(node3);

		BuildGraph(node1, node2, node3, node4);

		// A node must run after everything it takes inputs from, so its order dependencies are a
		// superset of its input and optional input dependencies (the invariant documented on the
		// script-reader constructor and implemented by BgScriptReader for XML graphs).
		Assert.IsTrue(node4.OrderDependencies.Contains(node2));

		// Transitive: node2's own required producer is an input dependency of node4, so it must be
		// ordered before node4 too.
		Assert.IsTrue(node4.OrderDependencies.Contains(node1));

		// Optional inputs still order execution, even though they do not gate it.
		Assert.IsTrue(node4.OrderDependencies.Contains(node3));
	}

	[TestMethod]
	public void OverlappingRequiresDoNotDuplicateInputsTest()
	{
		BgAgent agent = new("name", "type");
		BgNode node1 = agent.AddNode("Update Version Files", () => UpdateVersionFiles());
		BgNode node2 = agent.AddNode("Compile Shooter Game Win64", () => CompileShooterGameWin64())
			.Requires(node1);
		BgNode node3 = agent.AddNode("Cook Shooter Game Win64", () => CookShooterGameWin64())
			.Requires(node1, node2);
		BgNode node4 = agent.AddNode("Package Shooter Game Win64", () => PackageShooterGameWin64())
			.OptionalRequires(node1, node2);

		BuildGraph(node1, node2, node3, node4);

		// node1 is required both directly and transitively through node2; its output must appear in
		// the flattened inputs exactly once.
		Assert.HasCount(2, node3.Inputs);
		Assert.IsTrue(node3.Inputs.Any(x => x.ProducingNode.Name == "Update Version Files"));
		Assert.IsTrue(node3.Inputs.Any(x => x.ProducingNode.Name == "Compile Shooter Game Win64"));

		// Same rule for optional inputs.
		Assert.HasCount(2, node4.OptionalInputs);
		Assert.IsTrue(node4.OptionalInputs.Any(x => x.ProducingNode.Name == "Update Version Files"));
		Assert.IsTrue(node4.OptionalInputs.Any(x => x.ProducingNode.Name == "Compile Shooter Game Win64"));
	}

	[TestMethod]
	public void OptionalRequiresChainsThruRequiredDependenciesTest()
	{
		BgAgent agent = new("name", "type");
		BgNode node1 = agent.AddNode("Update Version Files", () => UpdateVersionFiles());
		BgNode node2 = agent.AddNode("Compile Shooter Game Win64", () => CompileShooterGameWin64()).Requires(node1);
		BgNode node3 = agent.AddNode("Cook Shooter Game Win64", () => CookShooterGameWin64()).OptionalRequires(node2);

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
		BgAgent agent = new("name", "type");
		BgNode node1 = agent.AddNode("Update Version Files", () => UpdateVersionFiles());
		BgNode node2 = agent.AddNode("Compile Shooter Game Win64", () => CompileShooterGameWin64()).OptionalRequires(node1);
		BgNode node3 = agent.AddNode("Cook Shooter Game Win64", () => CookShooterGameWin64()).Requires(node2);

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
		BgNode node2Resolved = node3.InputDependencies.First(x => x.Name == "Compile Shooter Game Win64");
		Assert.IsEmpty(node2Resolved.InputDependencies);
		Assert.HasCount(1, node2Resolved.OptionalInputDependencies);
		Assert.IsTrue(node2Resolved.OptionalInputDependencies.Any(x => x.Name == "Update Version Files"));
	}

	[TestMethod]
	public void GetDirectOptionalInputDependenciesExcludesTransitiveRequiredTest()
	{
		// A --req--> B --opt--> C
		BgAgent agent = new("name", "type");
		BgNode node1 = agent.AddNode("Update Version Files", () => UpdateVersionFiles());
		BgNode node2 = agent.AddNode("Compile Shooter Game Win64", () => CompileShooterGameWin64()).Requires(node1);
		BgNode node3 = agent.AddNode("Cook Shooter Game Win64", () => CookShooterGameWin64()).OptionalRequires(node2);

		BuildGraph(node1, node2, node3);

		// Flattened contains both
		Assert.HasCount(2, node3.OptionalInputDependencies);

		// Direct should only contain B (Compile Shooter Game Win64)
		// A (Update Version Files) is transitive through B's required chain
		List<BgNode> directOptionalDeps = [.. node3.GetDirectOptionalInputDependencies()];
		Assert.HasCount(1, directOptionalDeps);
		Assert.AreEqual("Compile Shooter Game Win64", directOptionalDeps[0].Name);
	}

	[TestMethod]
	public void GetDirectInputDependenciesExcludesTransitiveOptionalTest()
	{
		// A --opt--> B --req--> C
		BgAgent agent = new("name", "type");
		BgNode node1 = agent.AddNode("Update Version Files", () => UpdateVersionFiles());
		BgNode node2 = agent.AddNode("Compile Shooter Game Win64", () => CompileShooterGameWin64()).OptionalRequires(node1);
		BgNode node3 = agent.AddNode("Cook Shooter Game Win64", () => CookShooterGameWin64()).Requires(node2);

		BuildGraph(node1, node2, node3);

		// Flattened contains both
		Assert.HasCount(2, node3.InputDependencies);

		// Direct should only contain B (Compile Shooter Game Win64)
		// A (Update Version Files) is transitive through B's optional chain
		List<BgNode> directInputDeps = [.. node3.GetDirectInputDependencies()];
		Assert.HasCount(1, directInputDeps);
		Assert.AreEqual("Compile Shooter Game Win64", directInputDeps[0].Name);
	}

	[TestMethod]
	public void AgentTest()
	{
		BgAgent agent = new("TestAgent", "win64", "incremental");

		Assert.AreEqual("TestAgent", agent.Name);

		Assert.AreEqual(2, agent.PossibleTypes.Count);
		Assert.AreEqual("win64", agent.PossibleTypes[0]);
		Assert.AreEqual("incremental", agent.PossibleTypes[1]);
	}

	[TestMethod]
	public void AggregateTest()
	{
		BgAgent agent = new("test", "test");

		BgNode node1 = agent.AddNode("Update Version Files", () => UpdateVersionFiles());
		BgNode node2 = agent.AddNode("Compile Shooter Game Win64", () => CompileShooterGameWin64());

		BgLabel label = new("name", "category");
		BgAggregate aggregate = new("All nodes", [node1, node2], label);

		BuildGraph(node1, node2);

		Assert.AreEqual("All nodes", aggregate.Name);

		BgNode aggNode1 = aggregate.RequiredNodes.OrderBy(x => x.Name).ElementAt(0);
		Assert.AreEqual("Compile Shooter Game Win64", aggNode1.Name);

		BgNode aggNode2 = aggregate.RequiredNodes.OrderBy(x => x.Name).ElementAt(1);
		Assert.AreEqual("Update Version Files", aggNode2.Name);

		Assert.IsNotNull(aggregate.Label);
		Assert.AreEqual("name", aggregate.Label!.DashboardName);
		Assert.AreEqual("category", aggregate.Label!.DashboardCategory);
	}

	[TestMethod]
	public void LabelTest()
	{
		BgLabel label = new("name", "category", "ugsBadge", "ugsProject", BgLabelChange.Code);

		Assert.AreEqual("name", label.DashboardName);
		Assert.AreEqual("category", label.DashboardCategory);
		Assert.AreEqual("ugsBadge", label.UgsBadge);
		Assert.AreEqual("ugsProject", label.UgsProject);
		Assert.AreEqual(BgLabelChange.Code, label.Change);
	}

	[TestMethod]
	public void GraphTest()
	{
		BgAgent agent = new("test", "test");

		BgNode node1 = agent.AddNode("Update Version Files", () => UpdateVersionFiles());
		BgNode node2 = agent.AddNode("Compile Shooter Game Win64", () => CompileShooterGameWin64());

		BgAggregate aggregate = new("All nodes", [node1, node2], new BgLabel("name", "category"));
		BgGraph graph = new(node1, node2, aggregate);

		Assert.AreEqual(2, graph.NameToNode.Count);
		Assert.AreEqual(1, graph.NameToAggregate.Count);
		Assert.AreEqual(1, graph.Labels.Count);

		BgNode graphNode1 = graph.NameToNode["Update Version Files"];

		BgNode graphNode2 = graph.NameToNode["Compile Shooter Game Win64"];

		BgLabel label = graph.Labels[0];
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
		BgAgent agent = new("test", "test");
		BgNode node1 = agent.AddNode("Update Version Files", () => UpdateVersionFiles());
		BgNode node2 = agent.AddNode("Compile Shooter Game Win64", () => CompileShooterGameWin64()).Requires(node1);
		BgNode node3 = agent.AddNode("Cook Shooter Game Win64", () => CookShooterGameWin64()).OptionalRequires(node2);

		BgGraph graph = new([node1, node2, node3]);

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
	public void GraphContentAcceptsMixedNodesAndAggregatesTest()
	{
		BgAgent agent = new("test", "test");
		BgNode node1 = agent.AddNode("Node 1", () => Task.CompletedTask);
		BgNode node2 = agent.AddNode("Node 2", () => Task.CompletedTask);
		BgAggregate aggregate = new("All nodes", node2);

		BgGraph graph = new(node1, new List<BgNode> { node2 }, aggregate);

		Assert.HasCount(2, graph.NameToNode);
		Assert.IsTrue(graph.NameToAggregate.ContainsKey("All nodes"));
	}

	[TestMethod]
	public void AuthoringMethodsMutateNodeInPlaceTest()
	{
		BgAgent agent = new("test", "test");
		BgNode input = agent.AddNode("Input", () => Task.CompletedTask);
		BgNode optionalInput = agent.AddNode("Optional Input", () => Task.CompletedTask);
		BgNode order = agent.AddNode("Order", () => Task.CompletedTask);
		BgLabel label = new("name", "category");
		BgAnnotation annotation = new("key", "value");
		BgNode node = agent.AddNode("Node", () => Task.CompletedTask);

		node.Requires(input);
		node.OptionalRequires(optionalInput);
		node.After(order);
		node.Labelled(label);
		node.AddAnnotation(annotation);

		Assert.IsTrue(node.InputRefs.Any(x => ReferenceEquals(x.ProducingNode, input)));
		Assert.IsTrue(node.OptionalInputRefs.Any(x => ReferenceEquals(x.ProducingNode, optionalInput)));
		Assert.Contains(order, node.OrderRefs);
		Assert.Contains(label, node.Labels);
		Assert.Contains(annotation, node.Annotations);
	}

	[TestMethod]
	public void OutputRejectsInvalidIndexTest()
	{
		BgAgent agent = new("test", "test");
		BgNode node = agent.AddNode("Node", () => Task.CompletedTask);

		Assert.ThrowsExactly<InvalidOperationException>(() => node.Output(0));
		Assert.ThrowsExactly<InvalidOperationException>(() => node.Output(-1));
	}

	[TestMethod]
	public void RequiresForeignOutputThrowsTest()
	{
		BgNode producer = new("Producer", null, ["#Producer$0"]);
		BgNode consumer = new("Consumer", null, []);

		BgNodeOutput foreignOutput = new(producer, "#Foreign");

		Assert.ThrowsExactly<InvalidOperationException>(() => consumer.Requires(foreignOutput));
	}

	[TestMethod]
	public void GraphContainsNameIncludesNodesAndAggregatesTest()
	{
		BgAgent agent = new("test", "test");
		BgNode node = agent.AddNode("Node", () => Task.CompletedTask);
		BgAggregate aggregate = new("Aggregate", node);
		BgGraph graph = new(node, aggregate);

		Assert.IsTrue(graph.ContainsName("Node"));
		Assert.IsTrue(graph.ContainsName("Aggregate"));
		Assert.IsFalse(graph.ContainsName("Missing"));
	}

	[TestMethod]
	public void TryResolveReferenceResolvesTagAndAgentTest()
	{
		BgAgent agent = new("test", "test");
		BgNode node = agent.AddNode("Node", () => Task.CompletedTask);
		BgGraph graph = new(node);

		Assert.IsTrue(graph.TryResolveReference(node.DefaultOutput.TagName, out BgNode[]? tagNodes));
		Assert.AreSame(node, tagNodes![0]);
		Assert.IsTrue(graph.TryResolveReference(agent.Name, out BgNode[]? agentNodes));
		Assert.Contains(node, agentNodes!);
	}

	[TestMethod]
	public void GetAllDiagnosticsCollectsGraphAgentAndNodeDiagnosticsTest()
	{
		BgAgent agent = new("test", "test");
		BgNode node = agent.AddNode("Node", () => Task.CompletedTask);
		BgDiagnostic graphDiagnostic = new("graph", 1, Microsoft.Extensions.Logging.LogLevel.Error, "Graph", false, []);
		BgDiagnostic agentDiagnostic = new("agent", 2, Microsoft.Extensions.Logging.LogLevel.Warning, "Agent", false, []);
		BgDiagnostic nodeDiagnostic = new("node", 3, Microsoft.Extensions.Logging.LogLevel.Information, "Node", false, []);
		BgGraph graph = new(node);
		graph.Diagnostics.Add(graphDiagnostic);
		agent.Diagnostics.Add(agentDiagnostic);
		node.Diagnostics.Add(nodeDiagnostic);

		List<BgDiagnostic> diagnostics = graph.GetAllDiagnostics();

		Assert.HasCount(3, diagnostics);
		Assert.Contains(graphDiagnostic, diagnostics);
		Assert.Contains(agentDiagnostic, diagnostics);
		Assert.Contains(nodeDiagnostic, diagnostics);
	}

	[TestMethod]
	public void TryResolveInputReferenceUnknownNameReturnsFalseTest()
	{
		BgGraph graph = new();

		Assert.IsFalse(graph.TryResolveInputReference("Missing", out BgNodeOutput[]? outputs));
		Assert.IsNull(outputs);
	}

	[TestMethod]
	public void TryResolveInputReferenceUnknownTagReturnsFalseTest()
	{
		BgGraph graph = new();

		Assert.IsFalse(graph.TryResolveInputReference("#Missing", out BgNodeOutput[]? outputs));
		Assert.IsNull(outputs);
	}

	[TestMethod]
	public void MultipleOutputsAreRegisteredAndResolvableTest()
	{
		BgAgent agent = new("test", "test");
		BgNode node = agent.AddNode("Multi", () => Task.FromResult((FileSet.Empty, FileSet.Empty)));
		BgGraph graph = new(node);

		Assert.HasCount(3, node.Outputs);
		Assert.AreEqual("#Multi$0", node.Output(0).TagName);
		Assert.AreEqual("#Multi$1", node.Output(1).TagName);
		Assert.IsTrue(graph.TryResolveReference("#Multi$0", out BgNode[]? nodes));
		Assert.AreSame(node, nodes![0]);
		Assert.IsTrue(graph.TryResolveReference("#Multi$1", out nodes));
		Assert.AreSame(node, nodes![0]);
	}

	[TestMethod]
	public void SelectRetainsTargetDependenciesAndRemovesUnreachableNodesTest()
	{
		BgAgent retainedAgent = new("Retained", "test");
		BgAgent removedAgent = new("Removed", "test");
		BgNode source = retainedAgent.AddNode("Source", () => Task.CompletedTask);
		BgNode target = retainedAgent.AddNode("Target", () => Task.CompletedTask).Requires(source);
		BgNode unrelated = removedAgent.AddNode("Unrelated", () => Task.CompletedTask);
		BgGraph graph = new(source, target, unrelated);

		graph.Select([target]);

		Assert.HasCount(1, graph.Agents);
		Assert.Contains(retainedAgent, graph.Agents);
		Assert.HasCount(2, retainedAgent.Nodes);
		Assert.Contains(source, retainedAgent.Nodes);
		Assert.Contains(target, retainedAgent.Nodes);
		Assert.DoesNotContain(unrelated, retainedAgent.Nodes);
		Assert.DoesNotContain(removedAgent, graph.Agents);
	}

	[TestMethod]
	public void SelectRemovesUnretainedOrderDependenciesTest()
	{
		BgAgent agent = new("test", "test");
		BgNode orderNode = agent.AddNode("Order", () => Task.CompletedTask);
		BgNode target = agent.AddNode("Target", () => Task.CompletedTask).After(orderNode);
		BgGraph graph = new(orderNode, target);

		graph.Select([target]);

		Assert.IsEmpty(target.OrderDependencies);
	}

	[TestMethod]
	public void SelectPrunesAggregatesLabelsBadgesAndArtifactsTest()
	{
		BgAgent agent = new("test", "test");
		BgNode retained = agent.AddNode("Retained", () => Task.CompletedTask);
		BgNode removed = agent.AddNode("Removed", () => Task.CompletedTask);
		BgLabel retainedLabel = new("Retained", "Test");
		BgLabel removedLabel = new("Removed", "Test");
		retained.Labelled(retainedLabel);
		removed.Labelled(removedLabel);
		BgAggregate retainedAggregate = new("Retained Aggregate", retained);
		BgAggregate removedAggregate = new("Removed Aggregate", removed);
		BgBadge retainedBadge = new("Retained Badge", "//Test", 1);
		retainedBadge.Nodes.Add(retained);
		BgBadge removedBadge = new("Removed Badge", "//Test", 1);
		removedBadge.Nodes.Add(removed);
		BgGraph graph = new(retained, removed, retainedAggregate, removedAggregate);
		graph.Badges.Add(retainedBadge);
		graph.Badges.Add(removedBadge);
		graph.Artifacts.Add(new("Retained Artifact", null, null, null, retained.Name, null, [], []));
		graph.Artifacts.Add(new("Removed Artifact", null, null, null, removed.Name, null, [], []));

		graph.Select([retained]);

		Assert.IsTrue(graph.NameToAggregate.ContainsKey(retainedAggregate.Name));
		Assert.IsFalse(graph.NameToAggregate.ContainsKey(removedAggregate.Name));
		Assert.Contains(retainedLabel, graph.Labels);
		Assert.DoesNotContain(removedLabel, graph.Labels);
		Assert.Contains(retainedBadge, graph.Badges);
		Assert.DoesNotContain(removedBadge, graph.Badges);
		Assert.HasCount(1, graph.Artifacts);
		Assert.AreEqual("Retained Artifact", graph.Artifacts[0].Name);
	}

	[TestMethod]
	public void SelectRebuildsTagLookupForRetainedNodesTest()
	{
		BgAgent agent = new("test", "test");
		BgNode retained = agent.AddNode("Retained", () => Task.CompletedTask);
		BgNode removed = agent.AddNode("Removed", () => Task.CompletedTask);
		BgGraph graph = new(retained, removed);

		graph.Select([retained]);

		Assert.IsTrue(graph.TryResolveReference(retained.DefaultOutput.TagName, out _));
		Assert.IsFalse(graph.TryResolveReference(removed.DefaultOutput.TagName, out _));
	}

	[TestMethod]
	public void SelectRemovesCulledNodesFromNameLookupsTest()
	{
		BgAgent agent = new("test", "test");
		BgNode retained = agent.AddNode("Retained", () => Task.CompletedTask);
		BgNode removed = agent.AddNode("Removed", () => Task.CompletedTask);
		BgGraph graph = new(retained, removed);

		graph.Select([retained]);

		Assert.IsTrue(graph.NameToNode.ContainsKey(retained.Name));
		Assert.IsFalse(graph.NameToNode.ContainsKey(removed.Name));
		Assert.IsFalse(graph.TryResolveReference(removed.Name, out _));
	}

	[TestMethod]
	public void ExportForHordePreservesGraphTopologyTest()
	{
		BgAgent agent = new("test", "Win64");
		BgNode source = agent.AddNode("Source", () => Task.CompletedTask);
		BgNode target = agent.AddNode("Target", () => Task.CompletedTask)
			.Requires(source)
			.AddAnnotation(new BgAnnotation("Key", "Value"));
		BgAggregate aggregate = new("Everything", target);
		BgGraph graph = new(source, target, aggregate);
		string fileName = Path.Combine(Path.GetTempPath(), $"BuildGraphTest-{Guid.NewGuid():N}.json");

		try
		{
			graph.ExportForHorde(new FileReference(fileName));
			using JsonDocument document = JsonDocument.Parse(File.ReadAllText(fileName));
			JsonElement root = document.RootElement;
			JsonElement group = root.GetProperty("Groups").EnumerateArray().Single();
			JsonElement[] nodes = [.. group.GetProperty("Nodes").EnumerateArray()];
			JsonElement exportedTarget = nodes.Single(x => x.GetProperty("Name").GetString() == "Target");

			Assert.AreEqual("Win64", group.GetProperty("Types")[0].GetString());
			Assert.Contains("#Source", exportedTarget.GetProperty("Inputs").EnumerateArray().Select(x => x.GetString()));
			Assert.Contains("Source", exportedTarget.GetProperty("InputDependencies").EnumerateArray().Select(x => x.GetString()));
			Assert.AreEqual("Value", exportedTarget.GetProperty("Annotations").GetProperty("Key").GetString());
			Assert.AreEqual("Everything", root.GetProperty("Aggregates")[0].GetProperty("Name").GetString());
			Assert.Contains("Target", root.GetProperty("Aggregates")[0].GetProperty("Nodes").EnumerateArray().Select(x => x.GetString()));
		}
		finally
		{
			File.Delete(fileName);
		}
	}

	[TestMethod]
	public void GetDirectOrderDependenciesExcludesTransitiveOrderDependenciesTest()
	{
		BgAgent agent = new("test", "test");
		BgNode first = agent.AddNode("First", () => Task.CompletedTask);
		BgNode second = agent.AddNode("Second", () => Task.CompletedTask).After(first);
		BgNode third = agent.AddNode("Third", () => Task.CompletedTask).After(second);
		BuildGraph(first, second, third);

		List<BgNode> directDependencies = [.. third.GetDirectOrderDependencies()];

		Assert.HasCount(1, directDependencies);
		Assert.AreSame(second, directDependencies[0]);
	}

	[TestMethod]
	public void DuplicateNodeNamesThrowDuringGraphConstructionTest()
	{
		BgAgent firstAgent = new("First", "test");
		BgAgent secondAgent = new("Second", "test");
		BgNode first = firstAgent.AddNode("Duplicate", () => Task.CompletedTask);
		BgNode second = secondAgent.AddNode("Duplicate", () => Task.CompletedTask);

		Assert.ThrowsExactly<ArgumentException>(() => new BgGraph(first, second));
	}

	[TestMethod]
	public void TryResolveInputReferenceAggregateIncludesOptionalInputsTest()
	{
		BgAgent agent = new("test", "test");
		BgNode node1 = agent.AddNode("Update Version Files", () => UpdateVersionFiles());
		BgNode node2 = agent.AddNode("Compile Shooter Game Win64", () => CompileShooterGameWin64()).OptionalRequires(node1);

		BgAggregate aggregate = new("All nodes", node2);
		BgGraph graph = new(node1, node2, aggregate);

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

// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Linq;
using System.Threading.Tasks;
using EpicGames.Core;

namespace EpicGames.BuildGraph;

/// <summary>
/// Reference to an output tag from a particular node
/// </summary>
public class BgNodeOutput
{
	/// <summary>
	/// The node which produces the given output
	/// </summary>
	public BgNode ProducingNode { get; }

	/// <summary>
	/// Name of the tag
	/// </summary>
	public string TagName { get; }

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="producingNode">Node which produces the given output</param>
	/// <param name="tagName">Name of the tag</param>
	public BgNodeOutput(BgNode producingNode, string tagName)
	{
		ProducingNode = producingNode;
		TagName = tagName;
	}

	/// <summary>
	/// Returns a string representation of this output for debugging purposes
	/// </summary>
	/// <returns>The name of this output</returns>
	public override string ToString()
	{
		return String.Format("{0} [{1}]", TagName, ProducingNode.Name);
	}
}

/// <summary>
/// An input taken from another node: either a specific tagged output, or everything the
/// producing node makes available (its outputs plus its own transferred inputs).
/// </summary>
public class BgNodeInput
{
	/// <summary>
	/// The producing node
	/// </summary>
	public BgNode ProducingNode { get; }

	/// <summary>
	/// The output index. -1 means all inputs and outputs for the node.
	/// </summary>
	public int OutputIndex { get; }

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="producingNode">The node producing the input</param>
	/// <param name="outputIndex">Output index, or -1 for all inputs and outputs</param>
	public BgNodeInput(BgNode producingNode, int outputIndex)
	{
		ProducingNode = producingNode;
		OutputIndex = outputIndex;
	}

	/// <summary>
	/// Flattens this input to a list of outputs
	/// </summary>
	/// <returns>The outputs this input covers</returns>
	public IEnumerable<BgNodeOutput> Flatten()
	{
		if (OutputIndex == -1)
		{
			return [.. ProducingNode.InputDependencies.SelectMany(x => x.Outputs), .. ProducingNode.OptionalInputDependencies.SelectMany(x => x.Outputs), .. ProducingNode.Outputs];
		}
		
		return [ProducingNode.Outputs[OutputIndex]];
	}
}

/// <summary>
/// Defines a node, a container for tasks and the smallest unit of execution that can be run as part of a build graph.
/// </summary>
public class BgNode
{
	/// <summary>
	/// The node's name
	/// </summary>
	public string Name { get; }

	/// <summary>
	/// Function executing this node, normalized to return one <see cref="FileSet"/> per tagged
	/// output (empty for a void node). Set for nodes authored via <c>agent.AddNode(...)</c>; null for
	/// nodes created by the XML script reader, which execute task lists instead.
	/// </summary>
	public Func<Task<FileSet?[]>>? Func { get; }

	/// <summary>
	/// Agent declaring this node. Set for nodes authored via <c>agent.AddNode(...)</c>; null for
	/// nodes created by the XML script reader, which tracks agent membership itself.
	/// </summary>
	public BgAgent? Agent { get; }

	/// <summary>
	/// Labels to add this node to
	/// </summary>
	public List<BgLabel> Labels { get; } = [];

	/// <summary>
	/// Authored input references, resolved into <see cref="Inputs"/> and the dependency lists when
	/// the graph is constructed.
	/// </summary>
	public List<BgNodeInput> InputRefs { get; } = [];

	/// <summary>
	/// Authored optional input references.
	/// </summary>
	public List<BgNodeInput> OptionalInputRefs { get; } = [];

	/// <summary>
	/// Authored ordering references (run-after, no file transfer).
	/// </summary>
	public List<BgNode> OrderRefs { get; } = [];

	/// <summary>
	/// Array of inputs which this node requires to run
	/// </summary>
	public List<BgNodeOutput> Inputs { get; } = [];

	/// <summary>
	/// Array of inputs which this node is not dependent on to run
	/// </summary>
	public List<BgNodeOutput> OptionalInputs { get; } = [];

	/// <summary>
	/// Array of outputs produced by this node
	/// </summary>
	public IReadOnlyList<BgNodeOutput> Outputs { get; }

	/// <summary>
	/// Nodes which this node has input dependencies on
	/// </summary>
	public List<BgNode> InputDependencies { get; } = [];

	/// <summary>
	/// Nodes which this has optional input dependencies on
	/// </summary>
	public List<BgNode> OptionalInputDependencies { get; } = [];

	/// <summary>
	/// Nodes which this node needs to run after
	/// </summary>
	public List<BgNode> OrderDependencies { get; } = [];

	/// <summary>
	/// Whether to start this node as soon as its dependencies are satisfied, rather than waiting for all of its agent's dependencies to be met.
	/// </summary>
	public bool RunEarly { get; set; } = false;

	/// <summary>
	/// Whether this node can be retried.
	/// </summary>
	public bool AllowRetry { get; set; } = true;

	/// <summary>
	/// Whether to ignore warnings produced by this node
	/// </summary>
	public bool NotifyOnWarnings { get; set; } = true;

	/// <summary>
	/// Annotations for this node
	/// </summary>
	public List<BgAnnotation> Annotations { get; } = [];

	/// <summary>
	/// Ignore modified files matching the patterns provided
	/// </summary>
	[SuppressMessage("Usage", "CA2227:Collection properties should be read only", Justification = "The setter is part of the existing public API")]
	public List<string> IgnoreModified { get; set; } = [];

	/// <summary>
	/// Diagnostics to output if executing this node
	/// </summary>
	public List<BgDiagnostic> Diagnostics { get; } = [];

	/// <summary>
	/// Constructor
	/// </summary>
	public BgNode(string name, Func<Task<FileSet?[]>>? func, IReadOnlyList<string> outputNames)
	{
		Name = name;
		Func = func;

		List<BgNodeOutput> allOutputs =
		[
			new BgNodeOutput(this, "#" + Name),
			.. outputNames.Where(x => !String.Equals(x, Name, StringComparison.OrdinalIgnoreCase)).Select(x => new BgNodeOutput(this, x)),
		];
		Outputs = [.. allOutputs];
	}

	/// <summary>
	/// Constructor for an authored node running the given function on the given agent. Used by the
	/// <c>agent.AddNode(...)</c> builder API.
	/// </summary>
	/// <param name="agent">Agent the node runs on</param>
	/// <param name="name">Name of the node</param>
	/// <param name="func">Function to execute for the node</param>
	/// <param name="outputCount">Number of tagged outputs the node produces</param>
	public BgNode(BgAgent agent, string name, Func<Task<FileSet?[]>> func, int outputCount)
		: this(name, func, GetOutputNames(name, outputCount))
	{
		Agent = agent;
	}

	/// <summary>
	/// Constructor
	/// </summary>
	/// <param name="name">The name of this node</param>
	/// <param name="inputs">Inputs that this node depends on</param>
	/// <param name="optionalInputs">Inputs that this node can optionally depend on</param>
	/// <param name="outputNames">Names of the outputs that this node produces</param>
	/// <param name="inputDependencies">Nodes which this node is dependent on for its inputs</param>
	/// <param name="optionalInputDependencies">Nodes which this node is optionally dependent on for its inputs</param>
	/// <param name="orderDependencies">Nodes which this node needs to run after. Should include all input dependencies.</param>
	/// <param name="ignoreModified">File patterns to ignore when checking for modified timestamps</param>
	public BgNode(string name, IReadOnlyList<BgNodeOutput> inputs, IReadOnlyList<BgNodeOutput> optionalInputs, IReadOnlyList<string> outputNames, IReadOnlyList<BgNode> inputDependencies, IReadOnlyList<BgNode> optionalInputDependencies, IReadOnlyList<BgNode> orderDependencies, IReadOnlyList<string> ignoreModified)
		: this(name, null, outputNames)
	{
		Name = name;
		Inputs.AddRange(inputs);
		OptionalInputs.AddRange(optionalInputs);
		InputDependencies.AddRange(inputDependencies);
		OptionalInputDependencies.AddRange(optionalInputDependencies);
		OrderDependencies.AddRange(orderDependencies);
		IgnoreModified.AddRange(ignoreModified);
	}

	/// <summary>
	/// A specific numbered output of this node (for nodes producing multiple tagged outputs).
	/// </summary>
	/// <param name="index">Zero-based output index</param>
	public BgNodeOutput Output(int index)
	{
		// Outputs[0] is the node's default (#NodeName) output; typed outputs occupy indices 1..N,
		// so a node with N tagged outputs accepts an index of 0..N-1.
		int taggedOutputCount = Outputs.Count - 1;
		if (index < 0 || index >= taggedOutputCount)
		{
			throw new InvalidOperationException(taggedOutputCount == 0
				? $"Node '{Name}' produces no tagged outputs, so Output({index}) is invalid."
				: $"Output index {index} is out of range for node '{Name}', which has {taggedOutputCount} tagged output(s) (valid indices 0..{taggedOutputCount - 1}).");
		}

		return Outputs[index + 1];
	}

	/// <summary>
	/// Adds input dependencies on whole nodes. The producing nodes' outputs are transferred to this
	/// node before it runs.
	/// </summary>
	public BgNode Requires(params BgNode[] inputs)
	{
		foreach (BgNode input in inputs)
		{
			InputRefs.Add(new BgNodeInput(input, -1));
		}
		return this;
	}

	/// <summary>
	/// Adds input dependencies on specific node outputs.
	/// </summary>
	public BgNode Requires(params BgNodeOutput[] outputs)
	{
		foreach (BgNodeOutput output in outputs)
		{
			InputRefs.Add(ToInputDef(output));
		}
		return this;
	}

	/// <summary>
	/// Adds optional input dependencies on whole nodes.
	/// </summary>
	public BgNode OptionalRequires(params BgNode[] inputs)
	{
		foreach (BgNode input in inputs)
		{
			OptionalInputRefs.Add(new BgNodeInput(input, -1));
		}
		return this;
	}

	/// <summary>
	/// Adds optional input dependencies on specific node outputs.
	/// </summary>
	public BgNode OptionalRequires(params BgNodeOutput[] outputs)
	{
		foreach (BgNodeOutput output in outputs)
		{
			OptionalInputRefs.Add(ToInputDef(output));
		}
		return this;
	}
	
	/// <summary>
	/// Adds optional input dependencies on whole nodes.
	/// </summary>
	public BgNode OptionalRequires(List<BgNode> inputs)
	{
		return OptionalRequires(inputs.ToArray());
	}

	/// <summary>
	/// Adds weak ordering dependencies: the given nodes must complete first, but no files are
	/// transferred.
	/// </summary>
	public BgNode After(params BgNode[] inputs)
	{
		foreach (BgNode input in inputs)
		{
			OrderRefs.Add(input);
		}
		return this;
	}

	/// <summary>
	/// Adds a label that this node contributes to.
	/// </summary>
	public BgNode Labelled(BgLabel label)
	{
		Labels.Add(label);
		return this;
	}

	/// <summary>
	/// Adds an annotation (key-value metadata) to this node.
	/// </summary>
	public BgNode AddAnnotation(BgAnnotation annotation)
	{
		Annotations.Add(annotation);
		return this;
	}

	private static BgNodeInput ToInputDef(BgNodeOutput output)
	{
		int index = IndexOfOutput(output.ProducingNode, output);

		return new BgNodeInput(output.ProducingNode, index);
	}

	private static int IndexOfOutput(BgNode node, BgNodeOutput output)
	{
		for (int idx = 0; idx < node.Outputs.Count; idx++)
		{
			if (ReferenceEquals(node.Outputs[idx], output))
			{
				return idx;
			}
		}

		throw new InvalidOperationException($"Output '{output.TagName}' does not belong to node '{node.Name}'.");
	}

	/// <summary>
	/// Returns the default output for this node, which includes all build products
	/// </summary>
	public BgNodeOutput DefaultOutput => Outputs[0];

	/// <summary>
	/// Determines the minimal set of direct input dependencies for this node to run
	/// </summary>
	/// <returns>Sequence of nodes that are direct inputs to this node</returns>
	public IEnumerable<BgNode> GetDirectInputDependencies()
	{
		HashSet<BgNode> directDependencies = [.. InputDependencies];
		foreach (BgNode inputDependency in InputDependencies)
		{
			directDependencies.ExceptWith(inputDependency.InputDependencies);
			directDependencies.ExceptWith(inputDependency.OptionalInputDependencies);
		}
		return directDependencies;
	}

	/// <summary>
	/// Determines the minimal set of direct optional input dependencies for this node to run
	/// </summary>
	/// <returns>Sequence of nodes that are direct optional inputs to this node</returns>
	public IEnumerable<BgNode> GetDirectOptionalInputDependencies()
	{
		HashSet<BgNode> directDependencies = [.. OptionalInputDependencies];
		foreach (BgNode optionalInputDependency in OptionalInputDependencies)
		{
			directDependencies.ExceptWith(optionalInputDependency.OptionalInputDependencies);
			directDependencies.ExceptWith(optionalInputDependency.InputDependencies);
		}
		return directDependencies;
	}

	/// <summary>
	/// Determines the minimal set of direct order dependencies for this node to run
	/// </summary>
	/// <returns>Sequence of nodes that are direct order dependencies of this node</returns>
	public IEnumerable<BgNode> GetDirectOrderDependencies()
	{
		HashSet<BgNode> directDependencies = [.. OrderDependencies];
		foreach (BgNode orderDependency in OrderDependencies)
		{
			directDependencies.ExceptWith(orderDependency.OrderDependencies);
		}
		return directDependencies;
	}

	bool _resolved;

	/// <summary>
	/// Resolves this node's flattened inputs and dependency lists from its authored input/order
	/// references. Producing nodes must already be resolved; graph construction guarantees this by
	/// finalizing nodes depth-first. Idempotent - subsequent calls are a no-op.
	/// </summary>
	internal void ResolveDependencies()
	{
		if (_resolved)
		{
			return;
		}

		// Inputs/OptionalInputs start empty for authored nodes (only the *Refs are populated during
		// authoring), so flattening here is the sole population. Overlapping references (e.g. requiring
		// a node directly and again transitively through another required node) flatten to the same
		// output, so de-duplicate here.
		Inputs.AddRange(InputRefs.SelectMany(x => x.Flatten()).Distinct());
		OptionalInputs.AddRange(OptionalInputRefs.SelectMany(x => x.Flatten()).Distinct());

		HashSet<BgNode> inputDependencies = [];
		foreach (BgNodeOutput input in Inputs)
		{
			inputDependencies.Add(input.ProducingNode);
			inputDependencies.UnionWith(input.ProducingNode.InputDependencies);
		}

		inputDependencies.ExceptWith(InputDependencies);
		InputDependencies.AddRange(inputDependencies);

		HashSet<BgNode> optionalInputDependencies = [];
		foreach (BgNodeOutput optionalInput in OptionalInputs)
		{
			optionalInputDependencies.Add(optionalInput.ProducingNode);
			optionalInputDependencies.UnionWith(optionalInput.ProducingNode.InputDependencies);
			optionalInputDependencies.UnionWith(optionalInput.ProducingNode.OptionalInputDependencies);
		}

		optionalInputDependencies.ExceptWith(OptionalInputDependencies);
		OptionalInputDependencies.AddRange(optionalInputDependencies);

		// A node must run after everything it takes inputs from, so its order dependencies are the
		// union of its explicit After references and its (optional) input dependencies.
		HashSet<BgNode> orderDependencies = [.. OrderRefs];
		orderDependencies.UnionWith(InputDependencies);
		orderDependencies.UnionWith(OptionalInputDependencies);
		OrderDependencies.AddRange(orderDependencies);

		_resolved = true;
	}

	private static string[] GetOutputNames(string name, int numOutputs)
	{
		return [.. Enumerable.Range(0, numOutputs).Select(x => $"#{name}${x}")];
	}

	/// <summary>
	/// Returns the name of this node
	/// </summary>
	/// <returns>The name of this node</returns>
	public override string ToString()
	{
		return Name;
	}
}

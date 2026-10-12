// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Linq;
using System.Runtime.CompilerServices;
using System.Text;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

[assembly: InternalsVisibleTo("EpicGames.BuildGraph.Tests")]

namespace EpicGames.BuildGraph;

/// <summary>
/// Options for how the graph should be printed
/// </summary>
[Flags]
public enum GraphPrintOptions
{
	/// <summary>
	/// No options specified
	/// </summary>
	None = 0,

	/// <summary>
	/// Includes a list of the graph options
	/// </summary>
	ShowCommandLineOptions = 0x1,

	/// <summary>
	/// Includes the list of dependencies for each node
	/// </summary>
	ShowDependencies = 0x2,
}

/// <summary>
/// Nodes and/or aggregates for constructing a <see cref="BgGraph"/>. Implicit conversions let
/// <c>new BgGraph(...)</c> accept any mix of single nodes/aggregates and lists/arrays of either.
/// </summary>
public readonly struct BgGraphContent
{
	/// <summary>
	/// Nodes contributed by this content item
	/// </summary>
	internal IReadOnlyList<BgNode> Nodes { get; }

	/// <summary>
	/// Aggregates contributed by this content item
	/// </summary>
	internal IReadOnlyList<BgAggregate> Aggregates { get; }

	BgGraphContent(IReadOnlyList<BgNode> nodes, IReadOnlyList<BgAggregate> aggregates)
	{
		Nodes = nodes;
		Aggregates = aggregates;
	}

	/// <summary>
	/// A single node.
	/// </summary>
	public static implicit operator BgGraphContent(BgNode node) => new([node], []);

	/// <summary>
	/// A single aggregate.
	/// </summary>
	public static implicit operator BgGraphContent(BgAggregate aggregate) => new([], [aggregate]);

	/// <summary>
	/// A list of nodes.
	/// </summary>
	public static implicit operator BgGraphContent(List<BgNode> nodes) => new([.. nodes], []);

	/// <summary>
	/// A list of aggregates.
	/// </summary>
	public static implicit operator BgGraphContent(List<BgAggregate> aggregates) => new([], [.. aggregates]);
}

/// <summary>
/// Definition of a graph.
/// </summary>
public class BgGraph
{
	/// <summary>
	/// List of options, in the order they were specified
	/// </summary>
	public List<BgOption> Options { get; } = [];

	/// <summary>
	/// List of agents containing nodes to execute
	/// </summary>
	public List<BgAgent> Agents { get; } = [];

	/// <summary>
	/// Mapping from name to agent
	/// </summary>
	[SuppressMessage("Usage", "CA2227:Collection properties should be read only", Justification = "The setter is part of the existing public API")]
	public Dictionary<string, BgAgent> NameToAgent { get; set; } = new Dictionary<string, BgAgent>(StringComparer.OrdinalIgnoreCase);

	/// <summary>
	/// Mapping of names to the corresponding node.
	/// </summary>
	[SuppressMessage("Usage", "CA2227:Collection properties should be read only", Justification = "The setter is part of the existing public API")]
	public Dictionary<string, BgNode> NameToNode { get; set; } = new Dictionary<string, BgNode>(StringComparer.OrdinalIgnoreCase);

	/// <summary>
	/// Mapping of names to their corresponding node output.
	/// </summary>
	public Dictionary<string, BgNodeOutput> TagNameToNodeOutput { get; private set; } = new Dictionary<string, BgNodeOutput>(StringComparer.OrdinalIgnoreCase);

	/// <summary>
	/// Mapping of aggregate names to their respective nodes
	/// </summary>
	public Dictionary<string, BgAggregate> NameToAggregate { get; private set; } = new Dictionary<string, BgAggregate>(StringComparer.OrdinalIgnoreCase);

	/// <summary>
	/// Mapping of artifact names to their definitions. Artifacts will be produced from matching tag names.
	/// </summary>
	public List<BgArtifact> Artifacts { get; } = [];

	/// <summary>
	/// List of badges that can be displayed for this build
	/// </summary>
	public List<BgBadge> Badges { get; } = [];

	/// <summary>
	/// List of labels that can be displayed for this build
	/// </summary>
	public List<BgLabel> Labels { get; } = [];

	/// <summary>
	/// Diagnostics at graph scope
	/// </summary>
	public List<BgDiagnostic> Diagnostics { get; } = [];

	/// <summary>
	/// Default constructor creating a blank graph where agents, nodes, and aggregates are added
	/// manually after creation.
	/// </summary>
	public BgGraph()
	{
	}

	/// <summary>
	/// Constructs a graph from any mix of nodes and aggregates, passed singly or as lists/arrays in
	/// any order (see <see cref="BgGraphContent"/>). Nodes referenced by aggregates are pulled in
	/// automatically.
	/// </summary>
	/// <param name="contents">Nodes and aggregates (named build targets) to include in the graph</param>
	public BgGraph(params BgGraphContent[] contents)
	{
		Construct(
			[.. contents.SelectMany(x => x.Nodes ?? [])],
			[.. contents.SelectMany(x => x.Aggregates ?? [])]
		);
	}

	/// <summary>
	/// Builds the graph from authored nodes and aggregates: finalizes every node's dependencies (in
	/// dependency order), then registers nodes (and their dependency producers), derives agents from
	/// node references, and collects labels.
	/// </summary>
	private void Construct(IEnumerable<BgNode> rootNodes, IReadOnlyList<BgAggregate> aggregates)
	{
		List<BgNode> nodes = [.. rootNodes];

		foreach (BgAggregate aggregate in aggregates)
		{
			NameToAggregate[aggregate.Name] = aggregate;
			nodes.AddRange(aggregate.RequiredNodes);
		}

		// Finalize every node (depth-first, producers before dependents) so each node's flattened
		// inputs and dependency lists are resolved before registration.
		HashSet<BgNode> finalized = [];
		foreach (BgNode node in nodes)
		{
			FinalizeNode(node, finalized);
		}

		HashSet<BgNode> uniqueNodes = [];
		HashSet<BgAgent> uniqueAgents = [];
		foreach (BgNode node in nodes)
		{
			RegisterNode(node, uniqueNodes, uniqueAgents);
		}

		HashSet<BgLabel> labels = [];
		foreach (BgNode node in nodes)
		{
			foreach (BgLabel label in node.Labels)
			{
				label.RequiredNodes.Add(node);
				label.IncludedNodes.Add(node);
				labels.Add(label);
			}
		}
		foreach (BgAggregate aggregate in aggregates)
		{
			if (aggregate.Label != null)
			{
				aggregate.Label.RequiredNodes.UnionWith(aggregate.RequiredNodes);
				aggregate.Label.IncludedNodes.UnionWith(aggregate.RequiredNodes);
				labels.Add(aggregate.Label);
			}
		}
		Labels.AddRange(labels);
	}

	/// <summary>
	/// Depth-first finalization: resolve every producing node before the node that depends on it, so
	/// <see cref="BgNode.ResolveDependencies"/> sees fully-resolved producers. The visited set
	/// guards against cycles and repeated work.
	/// </summary>
	private static void FinalizeNode(BgNode node, HashSet<BgNode> finalized)
	{
		if (!finalized.Add(node))
		{
			return;
		}

		foreach (BgNodeInput input in node.InputRefs)
		{
			FinalizeNode(input.ProducingNode, finalized);
		}
		foreach (BgNodeInput optionalInput in node.OptionalInputRefs)
		{
			FinalizeNode(optionalInput.ProducingNode, finalized);
		}
		foreach (BgNode order in node.OrderRefs)
		{
			FinalizeNode(order, finalized);
		}

		node.ResolveDependencies();
	}

	private void RegisterNode(BgNode node, HashSet<BgNode> uniqueNodes, HashSet<BgAgent> uniqueAgents)
	{
		if (uniqueNodes.Add(node))
		{
			foreach (BgNode inputNode in node.InputDependencies)
			{
				RegisterNode(inputNode, uniqueNodes, uniqueAgents);
			}
			foreach (BgNode optionalInputNode in node.OptionalInputDependencies)
			{
				RegisterNode(optionalInputNode, uniqueNodes, uniqueAgents);
			}

			BgAgent? agent = node.Agent;
			if (agent == null)
			{
				throw new InvalidOperationException($"Node '{node.Name}' was not created by the builder API (agent.AddNode) and cannot be registered into an authored graph.");
			}
			if (uniqueAgents.Add(agent))
			{
				Agents.Add(agent);
				NameToAgent.Add(agent.Name, agent);
			}

			agent.Nodes.Add(node);
			NameToNode.Add(node.Name, node);

			foreach (BgNodeOutput output in node.Outputs)
			{
				TagNameToNodeOutput.Add(output.TagName, output);
			}
		}
	}

	/// <summary>
	/// Checks whether a given name already exists
	/// </summary>
	/// <param name="name">The name to check.</param>
	/// <returns>True if the name exists, false otherwise.</returns>
	public bool ContainsName(string name)
	{
		return NameToNode.ContainsKey(name) || NameToAggregate.ContainsKey(name);
	}

	/// <summary>
	/// Gets diagnostics from all graph structures
	/// </summary>
	/// <returns>List of diagnostics</returns>
	public List<BgDiagnostic> GetAllDiagnostics()
	{
		List<BgDiagnostic> diagnostics = [.. Diagnostics];
		foreach (BgAgent agent in Agents)
		{
			diagnostics.AddRange(agent.Diagnostics);
			foreach (BgNode node in agent.Nodes)
			{
				diagnostics.AddRange(node.Diagnostics);
			}
		}
		return diagnostics;
	}

	/// <summary>
	/// Tries to resolve the given name to one or more nodes. Checks for aggregates, and actual nodes.
	/// </summary>
	/// <param name="name">The name to search for</param>
	/// <param name="outNodes">If the name is a match, receives an array of nodes and their output names</param>
	/// <returns>True if the name was found, false otherwise.</returns>
	public bool TryResolveReference(string name, [NotNullWhen(true)] out BgNode[]? outNodes)
	{
		// Check if it's a tag reference or node reference
		if (name.StartsWith('#'))
		{
			// Check if it's a regular node or output name
			BgNodeOutput? output;
			if (TagNameToNodeOutput.TryGetValue(name, out output))
			{
				outNodes = [output.ProducingNode];
				return true;
			}
		}
		else
		{
			// Check if it's a regular node or output name
			BgNode? node;
			if (NameToNode.TryGetValue(name, out node))
			{
				outNodes = [node];
				return true;
			}

			// Check if it's an aggregate name
			BgAggregate? aggregate;
			if (NameToAggregate.TryGetValue(name, out aggregate))
			{
				outNodes = [.. aggregate.RequiredNodes];
				return true;
			}

			// Check if it's a group name
			BgAgent? agent;
			if (NameToAgent.TryGetValue(name, out agent))
			{
				outNodes = [.. agent.Nodes];
				return true;
			}
		}

		// Otherwise fail
		outNodes = null;
		return false;
	}

	/// <summary>
	/// Tries to resolve the given name to one or more node outputs. Checks for aggregates, and actual nodes.
	/// </summary>
	/// <param name="name">The name to search for</param>
	/// <param name="outOutputs">If the name is a match, receives an array of nodes and their output names</param>
	/// <returns>True if the name was found, false otherwise.</returns>
	public bool TryResolveInputReference(string name, [NotNullWhen(true)] out BgNodeOutput[]? outOutputs)
	{
		// Check if it's a tag reference or node reference
		if (name.StartsWith('#'))
		{
			// Check if it's a regular node or output name
			if (TagNameToNodeOutput.TryGetValue(name, out BgNodeOutput? output))
			{
				outOutputs = [output];
				return true;
			}
		}
		else
		{
			// Check if it's a regular node or output name
			if (NameToNode.TryGetValue(name, out BgNode? node))
			{
				outOutputs = [.. node.Outputs.Union(node.Inputs).Union(node.OptionalInputs)];
				return true;
			}

			// Check if it's an aggregate name
			if (NameToAggregate.TryGetValue(name, out BgAggregate? aggregate))
			{
				outOutputs = [.. aggregate.RequiredNodes.SelectMany(x => x.Outputs.Union(x.Inputs).Union(x.OptionalInputs)).Distinct()];
				return true;
			}
		}

		// Otherwise fail
		outOutputs = null;
		return false;
	}

	static void AddDependencies(BgNode node, HashSet<BgNode> retainNodes)
	{
		if (retainNodes.Add(node))
		{
			foreach (BgNode inputDependency in node.InputDependencies)
			{
				AddDependencies(inputDependency, retainNodes);
			}

			foreach (BgNode optionalInputDependency in node.OptionalInputDependencies)
			{
				AddDependencies(optionalInputDependency, retainNodes);
			}
		}
	}

	/// <summary>
	/// Cull the graph to only include the given nodes and their dependencies
	/// </summary>
	/// <param name="targetNodes">A set of target nodes to build</param>
	public void Select(IEnumerable<BgNode> targetNodes)
	{
		// Find this node and all its dependencies
		HashSet<BgNode> retainNodes = [];
		foreach (BgNode targetNode in targetNodes)
		{
			AddDependencies(targetNode, retainNodes);
		}

		// Remove all the nodes which are not marked to be kept
		foreach (BgAgent agent in Agents)
		{
			agent.Nodes = [.. agent.Nodes.Where(x => retainNodes.Contains(x))];
		}

		// Remove all the empty agents
		Agents.RemoveAll(x => x.Nodes.Count == 0);

		// Remove all the order dependencies which are no longer part of the graph. Since we don't need to build them, we don't need to wait for them
		foreach (BgNode node in retainNodes)
		{
			node.OrderDependencies.RemoveAll(x => !retainNodes.Contains(x));
		}

		// Create a new list of aggregates for everything that's left
		Dictionary<string, BgAggregate> newNameToAggregate = new(NameToAggregate.Comparer);
		foreach (BgAggregate aggregate in NameToAggregate.Values)
		{
			if (aggregate.RequiredNodes.All(x => retainNodes.Contains(x)))
			{
				newNameToAggregate[aggregate.Name] = aggregate;
			}
		}
		NameToAggregate = newNameToAggregate;

		// Remove any labels that are no longer valid
		foreach (BgLabel label in Labels)
		{
			label.RequiredNodes.RemoveWhere(x => !retainNodes.Contains(x));
			label.IncludedNodes.RemoveWhere(x => !retainNodes.Contains(x));
		}
		Labels.RemoveAll(x => x.RequiredNodes.Count == 0);

		// Remove any badges which do not have all their dependencies
		Badges.RemoveAll(x => x.Nodes.Any(y => !retainNodes.Contains(y)));

		// Rebuild the node and agent name lookups for whatever is left
		NameToNode = Agents.SelectMany(x => x.Nodes).ToDictionary(x => x.Name, NameToNode.Comparer);
		NameToAgent = Agents.ToDictionary(x => x.Name, NameToAgent.Comparer);

		// Rebuild the tag name to output dictionary
		Dictionary<string, BgNodeOutput> newTagNameToNodeOutput = new(TagNameToNodeOutput.Comparer);
		foreach (BgNodeOutput output in Agents.SelectMany(x => x.Nodes).SelectMany(x => x.Outputs))
		{
			newTagNameToNodeOutput.Add(output.TagName, output);
		}
		TagNameToNodeOutput = newTagNameToNodeOutput;

		// Remove any artifacts whose outputs are not produced
		Artifacts.RemoveAll(x => x.TagName != null && !TagNameToNodeOutput.ContainsKey(x.TagName));

		// Remove any artifacts whose nodes are no longer run
		HashSet<string> newNodeNames = Agents.SelectMany(x => x.Nodes).Select(x => x.Name).ToHashSet(StringComparer.OrdinalIgnoreCase);
		Artifacts.RemoveAll(x => x.NodeName != null && !newNodeNames.Contains(x.NodeName));
	}

	/// <summary>
	/// Export the build graph to a JSON file for parsing by Horde
	/// </summary>
	/// <param name="file">Output file to write</param>
	public void ExportForHorde(FileReference file)
	{
		DirectoryReference.CreateDirectory(file.Directory);
		using (JsonWriter jsonWriter = new(file.FullName))
		{
			jsonWriter.WriteObjectStart();

			jsonWriter.WriteArrayStart("Artifacts");
			foreach (BgArtifact artifact in Artifacts)
			{
				jsonWriter.WriteObjectStart();
				jsonWriter.WriteValue("Name", artifact.Name);
				if (!String.IsNullOrEmpty(artifact.Type))
				{
					jsonWriter.WriteValue("Type", artifact.Type);
				}
				if (!String.IsNullOrEmpty(artifact.Description))
				{
					jsonWriter.WriteValue("Description", artifact.Description);
				}
				if (!String.IsNullOrEmpty(artifact.BasePath))
				{
					jsonWriter.WriteValue("BasePath", artifact.BasePath);
				}

				if (artifact.Keys.Count > 0)
				{
					jsonWriter.WriteArrayStart("Keys");
					foreach (string key in artifact.Keys)
					{
						jsonWriter.WriteValue(key);
					}
					jsonWriter.WriteArrayEnd();
				}

				if (artifact.Metadata.Count > 0)
				{
					jsonWriter.WriteArrayStart("Metadata");
					foreach (string metadata in artifact.Metadata)
					{
						jsonWriter.WriteValue(metadata);
					}
					jsonWriter.WriteArrayEnd();
				}

				if (!String.IsNullOrEmpty(artifact.NodeName))
				{
					jsonWriter.WriteValue("NodeName", artifact.NodeName);
				}
				if (!String.IsNullOrEmpty(artifact.TagName))
				{
					jsonWriter.WriteValue("OutputName", artifact.TagName);
				}

				jsonWriter.WriteObjectEnd();
			}
			jsonWriter.WriteArrayEnd();

			jsonWriter.WriteArrayStart("Groups");
			foreach (BgAgent agent in Agents)
			{
				jsonWriter.WriteObjectStart();
				jsonWriter.WriteArrayStart("Types");
				foreach (string possibleType in agent.PossibleTypes)
				{
					jsonWriter.WriteValue(possibleType);
				}
				jsonWriter.WriteArrayEnd();
				jsonWriter.WriteArrayStart("Nodes");
				foreach (BgNode node in agent.Nodes)
				{
					jsonWriter.WriteObjectStart();
					jsonWriter.WriteValue("Name", node.Name);
					jsonWriter.WriteValue("RunEarly", node.RunEarly);
					jsonWriter.WriteValue("AllowRetry", node.AllowRetry);
					jsonWriter.WriteValue("Warnings", node.NotifyOnWarnings);

					jsonWriter.WriteArrayStart("Inputs");
					foreach (BgNodeOutput input in node.Inputs)
					{
						jsonWriter.WriteValue(input.TagName);
					}
					jsonWriter.WriteArrayEnd();

					jsonWriter.WriteArrayStart("OptionalInputs");
					foreach (BgNodeOutput optionalInput in node.OptionalInputs)
					{
						jsonWriter.WriteValue(optionalInput.TagName);
					}
					jsonWriter.WriteArrayEnd();

					jsonWriter.WriteArrayStart("Outputs");
					foreach (BgNodeOutput output in node.Outputs)
					{
						jsonWriter.WriteValue(output.TagName);
					}
					jsonWriter.WriteArrayEnd();

					jsonWriter.WriteArrayStart("InputDependencies");
					foreach (string inputDependency in node.GetDirectInputDependencies().Select(x => x.Name))
					{
						jsonWriter.WriteValue(inputDependency);
					}
					jsonWriter.WriteArrayEnd();

					jsonWriter.WriteArrayStart("OptionalInputDependencies");
					foreach (string optionalInputDependency in node.GetDirectOptionalInputDependencies().Select(x => x.Name))
					{
						jsonWriter.WriteValue(optionalInputDependency);
					}
					jsonWriter.WriteArrayEnd();

					jsonWriter.WriteArrayStart("OrderDependencies");
					foreach (string orderDependency in node.GetDirectOrderDependencies().Select(x => x.Name))
					{
						jsonWriter.WriteValue(orderDependency);
					}
					jsonWriter.WriteArrayEnd();

					jsonWriter.WriteObjectStart("Annotations");
					foreach (BgAnnotation annotation in node.Annotations)
					{
						jsonWriter.WriteValue(annotation.Name, annotation.Value);
					}
					jsonWriter.WriteObjectEnd();

					jsonWriter.WriteObjectEnd();
				}
				jsonWriter.WriteArrayEnd();
				jsonWriter.WriteObjectEnd();
			}
			jsonWriter.WriteArrayEnd();

			jsonWriter.WriteArrayStart("Aggregates");
			foreach (BgAggregate aggregate in NameToAggregate.Values)
			{
				jsonWriter.WriteObjectStart();
				jsonWriter.WriteValue("Name", aggregate.Name);
				jsonWriter.WriteArrayStart("Nodes");
				foreach (BgNode requiredNode in aggregate.RequiredNodes.OrderBy(x => x.Name))
				{
					jsonWriter.WriteValue(requiredNode.Name);
				}
				jsonWriter.WriteArrayEnd();
				jsonWriter.WriteObjectEnd();
			}
			jsonWriter.WriteArrayEnd();

			jsonWriter.WriteArrayStart("Labels");
			foreach (BgLabel label in Labels)
			{
				jsonWriter.WriteObjectStart();
				if (!String.IsNullOrEmpty(label.DashboardName))
				{
					jsonWriter.WriteValue("Name", label.DashboardName);
				}
				if (!String.IsNullOrEmpty(label.DashboardCategory))
				{
					jsonWriter.WriteValue("Category", label.DashboardCategory);
				}
				if (!String.IsNullOrEmpty(label.UgsBadge))
				{
					jsonWriter.WriteValue("UgsBadge", label.UgsBadge);
				}
				if (!String.IsNullOrEmpty(label.UgsProject))
				{
					jsonWriter.WriteValue("UgsProject", label.UgsProject);
				}
				if (label.Change != BgLabelChange.Current)
				{
					jsonWriter.WriteValue("Change", label.Change.ToString());
				}

				jsonWriter.WriteArrayStart("RequiredNodes");
				foreach (BgNode requiredNode in label.RequiredNodes.OrderBy(x => x.Name))
				{
					jsonWriter.WriteValue(requiredNode.Name);
				}
				jsonWriter.WriteArrayEnd();
				jsonWriter.WriteArrayStart("IncludedNodes");
				foreach (BgNode includedNode in label.IncludedNodes.OrderBy(x => x.Name))
				{
					jsonWriter.WriteValue(includedNode.Name);
				}
				jsonWriter.WriteArrayEnd();
				jsonWriter.WriteObjectEnd();
			}
			jsonWriter.WriteArrayEnd();

			jsonWriter.WriteArrayStart("Badges");
			foreach (BgBadge badge in Badges)
			{
				HashSet<BgNode> dependencies = badge.Nodes;
				if (dependencies.Count > 0)
				{
					// Reduce that list to the smallest subset of direct dependencies
					HashSet<BgNode> directDependencies = [.. dependencies];
					foreach (BgNode dependency in dependencies)
					{
						directDependencies.ExceptWith(dependency.OrderDependencies);
					}

					jsonWriter.WriteObjectStart();
					jsonWriter.WriteValue("Name", badge.Name);
					if (!String.IsNullOrEmpty(badge.Project))
					{
						jsonWriter.WriteValue("Project", badge.Project);
					}
					if (badge.Change != 0)
					{
						jsonWriter.WriteValue("Change", badge.Change);
					}
					jsonWriter.WriteValue("Dependencies", String.Join(";", directDependencies.Select(x => x.Name)));
					jsonWriter.WriteObjectEnd();
				}
			}
			jsonWriter.WriteArrayEnd();

			jsonWriter.WriteObjectEnd();
		}
	}

	/// <summary>
	/// Print the contents of the graph
	/// </summary>
	/// <param name="completedNodes">Set of nodes which are already complete</param>
	/// <param name="printOptions">Options for how to print the graph</param>
	/// <param name="logger"></param>
	public void Print(HashSet<BgNode> completedNodes, GraphPrintOptions printOptions, ILogger logger)
	{
		// Print the options
		if ((printOptions & GraphPrintOptions.ShowCommandLineOptions) != 0)
		{
			// Get the list of messages
			List<KeyValuePair<string, string>> parameters = [];
			foreach (BgOption option in Options)
			{
				string name = String.Format("-set:{0}=...", option.Name);

				StringBuilder description = new(option.Description);

				if (!String.IsNullOrEmpty(option.DefaultValue))
				{
					description.AppendFormat(" (Default: {0})", option.DefaultValue);
				}

				parameters.Add(new KeyValuePair<string, string>(name, description.ToString()));
			}

			// Format them to the log
			if (parameters.Count > 0)
			{
				logger.LogInformation("");
				logger.LogInformation("Options:");
				logger.LogInformation("");

				List<string> lines = [];
				HelpUtils.FormatTable(parameters, 4, 24, HelpUtils.WindowWidth - 20, lines);

				foreach (string line in lines)
				{
					logger.Log(LogLevel.Information, "{Line}", line);
				}
			}
		}

		// Output all the triggers in order
		logger.LogInformation("");
		logger.LogInformation("Graph:");
		foreach (BgAgent agent in Agents)
		{
			logger.LogInformation("        Agent: {Name} ({Types})", agent.Name, String.Join(";", agent.PossibleTypes));
			foreach (BgNode node in agent.Nodes)
			{
				logger.LogInformation("            Node: {Name}{Type}{Retry}", node.Name, completedNodes.Contains(node) ? " (completed)" : node.RunEarly ? " (early)" : "", !node.AllowRetry ? " (retry disabled)" : "");
				if (printOptions.HasFlag(GraphPrintOptions.ShowDependencies))
				{
					HashSet<BgNode> inputDependencies = [.. node.GetDirectInputDependencies()];
					foreach (BgNode inputDependency in inputDependencies)
					{
						logger.LogInformation("                input> {Name}", inputDependency.Name);
					}
					HashSet<BgNode> optionalInputDependencies = [.. node.GetDirectOptionalInputDependencies()];
					foreach (BgNode optionalInputDependency in optionalInputDependencies)
					{
						logger.LogInformation("                optional> {Name}", optionalInputDependency.Name);
					}
					HashSet<BgNode> orderDependencies = [.. node.GetDirectOrderDependencies()];
					foreach (BgNode orderDependency in orderDependencies.Except(inputDependencies).Except(optionalInputDependencies))
					{
						logger.LogInformation("                after> {Name}", orderDependency.Name);
					}
				}
			}
		}
		logger.LogInformation("");

		// Print out all the non-empty aggregates
		BgAggregate[] aggregates = [.. NameToAggregate.Values.OrderBy(x => x.Name)];
		if (aggregates.Length > 0)
		{
			logger.LogInformation("Aggregates:");
			foreach (string aggregateName in aggregates.Select(x => x.Name))
			{
				logger.LogInformation("    {Aggregate}", aggregateName);
			}
			logger.LogInformation("");
		}

		// Print all the produced artifacts
		BgArtifact[] artifacts = [.. Artifacts.OrderBy(x => x.Name)];
		if (artifacts.Length > 0)
		{
			logger.LogInformation("Artifacts:");
			foreach (BgArtifact artifact in artifacts.OrderBy(x => x.Description))
			{
				logger.LogInformation("    {Name}", artifact.Name);
			}
			logger.LogInformation("");
		}
	}
}


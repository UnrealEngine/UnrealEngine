// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Linq.Expressions;
using System.Threading.Tasks;
using EpicGames.Core;

namespace EpicGames.BuildGraph
{
	/// <summary>
	/// Direct (non-VM) builder API for BuildGraph.
	///
	/// This is the replacement for the lazy expression / bytecode pipeline: instead of authoring a
	/// <c>BgExpr</c> tree, compiling it to bytecode and interpreting it, a graph is constructed eagerly
	/// into the concrete <see cref="BgGraphDef"/> model.
	///
	/// Authoring is agent-centric and works entirely with the concrete definition types - users only
	/// ever touch <see cref="BgAgentDef"/>, <see cref="BgNodeDef"/>, <see cref="BgNodeOutput"/>,
	/// <see cref="BgLabelDef"/> and <see cref="BgAggregateDef"/>. Agents are plain <see cref="BgAgentDef"/>
	/// (as in the XML path); nodes are created with <c>agent.AddNode(...)</c> and wired with the fluent
	/// extensions below; the graph is assembled by passing them to <c>new BgGraphDef(nodes, aggregates)</c>.
	///
	/// During the incremental VM-removal migration this coexists with the expression API; the goldens in
	/// EpicGames.BuildGraph.Tests assert both paths produce byte-identical exports. The authoring node is
	/// internally a <see cref="BgNodeExpressionDef"/> (the same type the bytecode path deserializes into);
	/// the fluent extensions cast to it. That "ExpressionDef" naming and the cast are transitional and
	/// will be cleaned up when the VM/expression layer is deleted.
	/// </summary>
	public static class BgGraphDefBuilder
	{
		/// <summary>
		/// Finalizes authored nodes (in dependency order) and assembles them, with their aggregates, into
		/// the intermediate graph form. Consumed by the <see cref="BgGraphDef(IEnumerable{BgNodeDef}, BgAggregateDef[])"/>
		/// constructor. Dependency-producing nodes are pulled in automatically.
		/// </summary>
		/// <remarks>
		/// TRANSITIONAL: goes away with the removal of the VM layer.
		/// </remarks>
		internal static BgGraphExpressionDef BuildExpressionDef(IEnumerable<BgNodeDef> nodes, IEnumerable<BgAggregateDef> aggregates)
		{
			List<BgNodeExpressionDef> nodeDefs = [.. nodes.Select(AsExpr)];
			List<BgAggregateExpressionDef> aggregateDefs = [.. aggregates.Select(AsExpr)];

			// Finalize every node (in dependency order) before extraction. Producing nodes referenced
			// only via dependencies are reached through the recursion in FinalizeNode.
			HashSet<BgNodeExpressionDef> finalized = [];
			foreach (BgNodeExpressionDef node in nodeDefs.Concat(aggregateDefs.SelectMany(x => x.RequiredNodes)))
			{
				FinalizeNode(node, finalized);
			}

			BgGraphExpressionDef graph = new();
			graph.Nodes.AddRange(nodeDefs);
			graph.Aggregates.AddRange(aggregateDefs);

			return graph;
		}

		// TRANSITIONAL: goes away with the removal of the VM layer.
		private static BgAggregateExpressionDef AsExpr(BgAggregateDef aggregate)
		{
			BgAggregateExpressionDef expr = new(aggregate.Name) { Label = aggregate.Label };
			expr.RequiredNodes.AddRange(aggregate.RequiredNodes.Select(AsExpr));

			return expr;
		}

		// TRANSITIONAL: goes away with the removal of the VM layer.
		internal static BgNodeExpressionDef AsExpr(BgNodeDef node)
			=> node as BgNodeExpressionDef ?? throw new InvalidOperationException($"Node '{node.Name}' was not created by the direct builder API (agent.AddNode).");

		/// <summary>
		/// Depth-first finalization: resolve every producing node before the node that depends on it,
		/// so <see cref="BgNodeExpressionDef.ResolveDependencies"/> sees fully-resolved producers. The
		/// visited set guards against cycles and repeated work.
		/// </summary>
		/// <remarks>
		/// TRANSITIONAL: goes away with the removal of the VM layer.
		/// </remarks>
		private static void FinalizeNode(BgNodeExpressionDef node, HashSet<BgNodeExpressionDef> finalized)
		{
			if (!finalized.Add(node))
			{
				return;
			}

			foreach (BgNodeOutputExprDef input in node.InputExprs)
			{
				FinalizeNode(input.ProducingNode, finalized);
			}
			foreach (BgNodeOutputExprDef optionalInput in node.OptionalInputExprs)
			{
				FinalizeNode(optionalInput.ProducingNode, finalized);
			}
			foreach (BgNodeExpressionDef order in node.OrderExprs)
			{
				FinalizeNode(order, finalized);
			}

			node.ResolveDependencies();
		}
	}

	/// <summary>
	/// Agent-centric node creation for the direct (non-VM) builder API. Node creation hangs off the
	/// agent (as the existing API and the XML path do), so shared/utility code only needs an agent.
	///
	/// All AddNode overloads require the <c>func</c> lambda body to be a single method call
	/// (e.g. <c>context =&gt; MyNodeFunc(...)</c>); the method reference and its captured arguments are
	/// extracted at graph-construction time. Multi-statement, conditional, or composite lambdas are not
	/// supported - move that logic into a separate static async Task method and call it from the lambda.
	/// </summary>
	public static class BgAgentDefExtensions
	{
		/// <summary>
		/// Creates a void node (produces no tagged outputs) on this agent.
		/// </summary>
		/// <param name="agent">Agent the node runs on</param>
		/// <param name="name">Name of the node. Must be unique within the graph.</param>
		/// <param name="func">Method to execute for the node. Must be a single method-call expression.</param>
		/// <returns>The created node</returns>
		public static BgNodeDef AddNode(this BgAgentDef agent, string name, Expression<Func<BgContext, Task>> func)
			=> CreateNode(agent, name, func.Body, 0);

		/// <summary>
		/// Creates a node producing a single tagged output (a <see cref="FileSet"/>) on this agent.
		/// </summary>
		public static BgNodeDef AddNode(this BgAgentDef agent, string name, Expression<Func<BgContext, Task<FileSet>>> func)
			=> CreateNode(agent, name, func.Body, 1);

		/// <summary>
		/// Creates a node producing 2 tagged outputs on this agent.
		/// </summary>
		public static BgNodeDef AddNode(this BgAgentDef agent, string name, Expression<Func<BgContext, Task<(FileSet, FileSet)>>> func)
			=> CreateNode(agent, name, func.Body, 2);

		/// <summary>
		/// Creates a node producing 3 tagged outputs on this agent.
		/// </summary>
		public static BgNodeDef AddNode(this BgAgentDef agent, string name, Expression<Func<BgContext, Task<(FileSet, FileSet, FileSet)>>> func)
			=> CreateNode(agent, name, func.Body, 3);

		/// <summary>
		/// Creates a node producing 4 tagged outputs on this agent.
		/// </summary>
		public static BgNodeDef AddNode(this BgAgentDef agent, string name, Expression<Func<BgContext, Task<(FileSet, FileSet, FileSet, FileSet)>>> func)
			=> CreateNode(agent, name, func.Body, 4);

		/// <summary>
		/// Creates a node producing 5 tagged outputs on this agent.
		/// </summary>
		public static BgNodeDef AddNode(this BgAgentDef agent, string name, Expression<Func<BgContext, Task<(FileSet, FileSet, FileSet, FileSet, FileSet)>>> func)
			=> CreateNode(agent, name, func.Body, 5);

		/// <summary>
		/// Creates a node producing 6 tagged outputs on this agent.
		/// </summary>
		public static BgNodeDef AddNode(this BgAgentDef agent, string name, Expression<Func<BgContext, Task<(FileSet, FileSet, FileSet, FileSet, FileSet, FileSet)>>> func)
			=> CreateNode(agent, name, func.Body, 6);

		/// <summary>
		/// Creates a node producing 7 tagged outputs on this agent.
		/// </summary>
		public static BgNodeDef AddNode(this BgAgentDef agent, string name, Expression<Func<BgContext, Task<(FileSet, FileSet, FileSet, FileSet, FileSet, FileSet, FileSet)>>> func)
			=> CreateNode(agent, name, func.Body, 7);

		/// <summary>
		/// Creates a node producing 8 tagged outputs on this agent. This is the maximum supported; a node
		/// needing more outputs almost certainly wants to be split into multiple nodes.
		/// </summary>
		public static BgNodeDef AddNode(this BgAgentDef agent, string name, Expression<Func<BgContext, Task<(FileSet, FileSet, FileSet, FileSet, FileSet, FileSet, FileSet, FileSet)>>> func)
			=> CreateNode(agent, name, func.Body, 8);

		private static BgNodeDef CreateNode(BgAgentDef agent, string name, Expression body, int outputCount)
		{
			if (body is not MethodCallExpression call)
			{
				throw new ArgumentException(
					$"Node '{name}': the AddNode lambda must be a single method call (e.g. context => MyNodeFunc(...)), " +
					$"but its body is a {body.NodeType} expression. Move any multi-statement, conditional, or composite " +
					$"logic into a static async Task method and call that method from the lambda.",
					nameof(body));
			}

			BgThunkDef thunk = BgThunkDef.FromMethodCall(call);

			return new BgNodeExpressionDef(agent, name, thunk, outputCount);
		}
	}

	/// <summary>
	/// Fluent dependency-wiring and labeling for nodes authored via the direct builder API. These operate
	/// on <see cref="BgNodeDef"/> so authoring touches only the concrete definition types.
	/// </summary>
	public static class BgNodeDefExtensions
	{
		/// <summary>
		/// A specific numbered output of this node (for nodes producing multiple tagged outputs).
		/// </summary>
		/// <param name="node">The producing node</param>
		/// <param name="index">Zero-based output index</param>
		public static BgNodeOutput Output(this BgNodeDef node, int index)
		{
			// Outputs[0] is the node's default (#NodeName) output; typed outputs occupy indices 1..N,
			// so a node with N tagged outputs accepts an index of 0..N-1.
			int taggedOutputCount = node.Outputs.Count - 1;
			if (index < 0 || index >= taggedOutputCount)
			{
				throw new InvalidOperationException(taggedOutputCount == 0
					? $"Node '{node.Name}' produces no tagged outputs, so Output({index}) is invalid."
					: $"Output index {index} is out of range for node '{node.Name}', which has {taggedOutputCount} tagged output(s) (valid indices 0..{taggedOutputCount - 1}).");
			}

			return node.Outputs[index + 1];
		}

		/// <summary>
		/// Adds input dependencies on whole nodes. The producing nodes' outputs are transferred to this
		/// node before it runs.
		/// </summary>
		public static BgNodeDef Requires(this BgNodeDef node, params BgNodeDef[] inputs)
		{
			BgNodeExpressionDef self = BgGraphDefBuilder.AsExpr(node);
			foreach (BgNodeDef input in inputs)
			{
				self.InputExprs.Add(new BgNodeOutputExprDef(BgGraphDefBuilder.AsExpr(input), -1));
			}
			return node;
		}

		/// <summary>
		/// Adds input dependencies on specific node outputs.
		/// </summary>
		public static BgNodeDef Requires(this BgNodeDef node, params BgNodeOutput[] outputs)
		{
			BgNodeExpressionDef self = BgGraphDefBuilder.AsExpr(node);
			foreach (BgNodeOutput output in outputs)
			{
				self.InputExprs.Add(ToOutputExpr(output));
			}
			return node;
		}

		/// <summary>
		/// Adds optional input dependencies on whole nodes.
		/// </summary>
		public static BgNodeDef OptionalRequires(this BgNodeDef node, params BgNodeDef[] inputs)
		{
			BgNodeExpressionDef self = BgGraphDefBuilder.AsExpr(node);
			foreach (BgNodeDef input in inputs)
			{
				self.OptionalInputExprs.Add(new BgNodeOutputExprDef(BgGraphDefBuilder.AsExpr(input), -1));
			}
			return node;
		}

		/// <summary>
		/// Adds optional input dependencies on specific node outputs.
		/// </summary>
		public static BgNodeDef OptionalRequires(this BgNodeDef node, params BgNodeOutput[] outputs)
		{
			BgNodeExpressionDef self = BgGraphDefBuilder.AsExpr(node);
			foreach (BgNodeOutput output in outputs)
			{
				self.OptionalInputExprs.Add(ToOutputExpr(output));
			}
			return node;
		}

		/// <summary>
		/// Adds weak ordering dependencies: the given nodes must complete first, but no files are
		/// transferred.
		/// </summary>
		public static BgNodeDef After(this BgNodeDef node, params BgNodeDef[] inputs)
		{
			BgNodeExpressionDef self = BgGraphDefBuilder.AsExpr(node);
			foreach (BgNodeDef input in inputs)
			{
				self.OrderExprs.Add(BgGraphDefBuilder.AsExpr(input));
			}
			return node;
		}

		/// <summary>
		/// Adds a label that this node contributes to.
		/// </summary>
		public static BgNodeDef Labelled(this BgNodeDef node, BgLabelDef label)
		{
			BgGraphDefBuilder.AsExpr(node).Labels.Add(label);
			return node;
		}

		/// <summary>
		/// Adds an annotation (key-value metadata) to this node.
		/// </summary>
		public static BgNodeDef AddAnnotation(this BgNodeDef node, BgAnnotationDef annotation)
		{
			node.Annotations.Add(annotation);
			return node;
		}

		private static BgNodeOutputExprDef ToOutputExpr(BgNodeOutput output)
		{
			BgNodeExpressionDef producingNode = BgGraphDefBuilder.AsExpr(output.ProducingNode);
			int index = IndexOfOutput(producingNode, output);

			return new BgNodeOutputExprDef(producingNode, index);
		}

		private static int IndexOfOutput(BgNodeDef node, BgNodeOutput output)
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
	}
}

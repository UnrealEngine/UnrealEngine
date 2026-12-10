// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Helper class implementing the standard topological sorting algorithm for directed graphs.
	/// It generates a flattened sequence of nodes in the order that respects all the given dependencies
	/// between nodes (edges). So, if we have edges A -> B and B -> C, A will be always before B and C, and
	/// B will be before C.
	/// 
	/// In many cases there are more than one possible solutions. This helper just generates one of them.
	/// The algorithm only works for directed acyclic graphs, as otherwise it's impossible to order the nodes.
	/// In this implementation we can choose how cycles should be handled (CycleHandling member). By default
	/// sorting fails, but we may set the class to arbitrarily break cycles and complete the task.
	/// </summary>
	/// <typeparam name="T">Type of node objects</typeparam>
	class TopologicalSorter<T> where T : notnull
	{
		/// <summary>
		/// Enumeration indicating how graph cycles should be handled.
		/// </summary>
		public enum CycleMode
		{
			/// <summary>
			/// Fail sorting on the first cycle encountered (the algorithmically correct solution).
			/// </summary>
			Fail,

			/// <summary>
			/// Break cycles at the point they are detected (allows the algorithm to always complete but may skip some edges).
			/// </summary>
			Break,

			/// <summary>
			/// Break cycles at the point they are detected (same as Break but outputs warning logs with information about the cycles).
			/// </summary>
			BreakWithInfo
		}

		/// <summary>
		/// Determines what should be done when a cycle in the graph is encountered.
		/// </summary>
		public CycleMode CycleHandling = CycleMode.Fail;

		/// <summary>
		/// UBT's logger object. Necessary if we want to get diagnostics, especially when BreakWithInfo is used.
		/// </summary>
		public ILogger? Logger = null;

		/// <summary>
		/// Functor returning a node's name. Necessary for some logging diagnostics, especially when BreakWithInfo is used.
		/// </summary>
		public Func<T, string>? NodeToString = null;

		/// <summary>
		/// List of all graph nodes (each user-provided node T is wrapped in an internal GraphNode).
		/// </summary>
		private readonly List<GraphNode> _nodes = [];

		/// <summary>
		/// When traversing the graph, it represents all the nodes visited in the current sequence.
		/// For instance, if we go from node A to K and then X, Callstack will store A, K, X.
		/// It's only needed for diagnostic purposes i.e. when we find a cycle we use Callstack
		/// to output all the cycle's nodes.
		/// </summary>
		private readonly Stack<GraphNode> _callstack = new();

		/// <summary>
		/// The resulting sequence of nodes (T, provided by the user) in the topological order.
		/// </summary>
		private readonly List<T> _result = [];

		/// <summary>
		/// Initialize the sorter object and create the internal graph representation.
		/// The list of all the graph nodes doesn't need to be provided because it's internally generated
		/// from Edges (union of all edges' Item1 and Item2.
		/// </summary>
		/// <param name="edges">List of connections between nodes</param>
		public TopologicalSorter(List<Tuple<T, T>> edges)
		{
			CreateGraph(edges);
		}

		/// <summary>
		/// Sort the graph to generate a flat sequence of nodes respecting all graph dependencies.
		/// </summary>
		/// <returns>True on success, false if failed (most likely a cycle encountered)</returns>
		public bool Sort()
		{
			_result.Clear();
			_callstack.Clear();

			ClearNodesStates();

			foreach (GraphNode node in _nodes)
			{
				_callstack.Push(node);

				if (!Visit(node))
				{
					return false;
				}

				_callstack.Pop();
			}

			_result.Reverse();

			return true;
		}

		/// <summary>
		/// Get the list of sorted nodes (valid after successfully calling Sort).
		/// </summary>
		/// <returns></returns>
		public List<T> GetResult()
		{
			return _result;
		}

		/// <summary>
		/// Process a single node.
		/// </summary>
		/// <param name="node"></param>
		/// <returns>True on success, false if failed (most likely a cycle encountered)</returns>
		private bool Visit(GraphNode node)
		{
			if (node.Mark == Mark.Done)
			{
				// This node has already been processed.
				return true;
			}

			if (node.Mark == Mark.InProgress)
			{
				// This node is being processed i.e. we've detected a cycle.
				return HandleCycle();
			}

			node.Mark = Mark.InProgress;

			foreach (GraphNode next in node.Links)
			{
				_callstack.Push(next);

				if (!Visit(next))
				{
					return false;
				}

				_callstack.Pop();
			}

			node.Mark = Mark.Done;

			_result.Add(node.Data);

			return true;
		}

		/// <summary>
		/// Create the internal graph structure for the provided list of edges.
		/// </summary>
		/// <param name="edges">List of tuples representing connections between nodes</param>
		private void CreateGraph(List<Tuple<T, T>> edges)
		{
			HashSet<T> allNodes = [];

			// Create a collection of all nodes based on the ones used in Edges.
			foreach (Tuple<T, T> edge in edges)
			{
				allNodes.Add(edge.Item1);
				allNodes.Add(edge.Item2);
			}

			Dictionary<T, GraphNode> nodeToGraphNode = [];

			// Create graph node objects.
			foreach (T node in allNodes)
			{
				GraphNode graphNode = new(node);

				_nodes.Add(graphNode);
				nodeToGraphNode.Add(node, graphNode);
			}

			// Add edges to the graph.
			foreach (Tuple<T, T> edge in edges)
			{
				GraphNode? nodeSrc;
				GraphNode? nodeDst;

				if (!nodeToGraphNode.TryGetValue(edge.Item1, out nodeSrc))
				{
					throw new Exception($"TopologicalSorter: Failed to build graph (source node {edge.Item1} from an edge unknown)!");
				}

				if (!nodeToGraphNode.TryGetValue(edge.Item2, out nodeDst))
				{
					throw new Exception($"TopologicalSorter: Failed to build graph (source node {edge.Item2} from an edge unknown)!");
				}

				nodeSrc.Links.Add(nodeDst);
			}
		}

		/// <summary>
		/// Clear the state (in-progress, done) of all graph nodes.
		/// </summary>
		private void ClearNodesStates()
		{
			foreach (GraphNode node in _nodes)
			{
				node.Mark = Mark.None;
			}
		}

		/// <summary>
		/// Member executed when a graph cycle is encountered.
		/// </summary>
		/// <returns>True if operation should continue, false if a cycle is considered an error</returns>
		private bool HandleCycle()
		{
			switch (CycleHandling)
			{
				case CycleMode.Fail:
					// We stop further processing and fail the whole sort.
					Logger?.LogError("TopologicalSorter: Cycle found in graph ({NodesInCycle})", GetNodesInCycleString());
					return false;

				case CycleMode.Break:
					// Treat the 'in-progress' node as if it's been 'done' i.e. break the cycle at this point.
					return true;

				case CycleMode.BreakWithInfo:
					// As in Break but output log information about the cycle.
					Logger?.LogWarning("TopologicalSorter: Cycle found in graph ({NodesInCycle})", GetNodesInCycleString());
					return true;
			}

			return false;
		}

		/// <summary>
		/// Returns all nodes being part of a cycle (call valid only if we've really detected a cycle).
		/// </summary>
		/// <returns></returns>
		private IEnumerable<GraphNode> GetNodesInCycle()
		{
			GraphNode[] callstackNodes = [.. _callstack];

			// First, find where in the callstack the cycle starts.
			int cycleStart = 1;

			for (; cycleStart < callstackNodes.Length; ++cycleStart)
			{
				if (callstackNodes[cycleStart] == callstackNodes[0])
				{
					break;
				}
			}

			return callstackNodes.Take(cycleStart + 1).Reverse();
		}

		/// <summary>
		/// Returns a string with a list of names of nodes forming a graph cycle (call valid only if we've really detected a cycle).
		/// </summary>
		/// <returns></returns>
		private string GetNodesInCycleString()
		{
			if (NodeToString == null)
			{
				return "";
			}

			IEnumerable<GraphNode> cycleNodes = GetNodesInCycle();

			return String.Join(", ", cycleNodes.Select(node => NodeToString(node.Data)));
		}

		/// <summary>
		/// Graph node's state wrt the traversal.
		/// </summary>
		private enum Mark
		{
			None = 0,
			InProgress = 1,
			Done = 2
		}

		/// <summary>
		/// Internal helper representing a graph node (wrapping the user-provided node and storing internal state).
		/// </summary>
		private class GraphNode
		{
			/// <summary>
			/// User-provided node object.
			/// </summary>
			public T Data;

			/// <summary>
			/// List of graph nodes we can visit starting from this one.
			/// </summary>
			public List<GraphNode> Links = [];

			/// <summary>
			/// Traversal state (in-progress, done).
			/// </summary>
			public Mark Mark;

			public GraphNode(T data)
			{
				Data = data;
				Mark = Mark.None;
			}
		}
	}
}

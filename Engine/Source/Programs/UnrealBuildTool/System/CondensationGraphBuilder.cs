// Copyright Epic Games, Inc. All Rights Reserved.

using System;
using System.Collections.Generic;
using Microsoft.Extensions.Logging;

namespace UnrealBuildTool
{
	/// <summary>
	/// Builds a condensation graph for a directed graph using Kosaraju-Sharir's algorithm.
	/// Each strongly connected component (SCC) in the input is collapsed into a single node,
	/// producing a directed acyclic graph (DAG). Vertices that are not part of any cycle form
	/// their own single-element SCCs.
	///
	/// Build() returns false if the input graph is already a DAG (no cycles found), or true if
	/// cycles were detected and the condensation differs from the input. In both cases GetSCCs()
	/// and GetNodeToSCCIndex() are fully populated. GetCondensedEdges() is only populated when
	/// Build() returns true (matching the C++ TryConstructCondensationGraph contract).
	///
	/// The output SCCs are ordered so that every edge in the condensation graph points from a
	/// lower SCC index to a higher one (root-to-leaf topological order).
	/// </summary>
	/// <typeparam name="T">Type of node objects</typeparam>
	public class CondensationGraphBuilder<T> where T : notnull
	{
		/// <summary>
		/// UBT's logger object. Used for diagnostic output.
		/// </summary>
		public ILogger? Logger = null;

		/// <summary>
		/// Functor returning a node's name. Used for diagnostic logging.
		/// </summary>
		public Func<T, string>? NodeToString = null;

		/// <summary>
		/// List of all graph nodes in insertion order.
		/// </summary>
		private readonly List<GraphNode> Nodes = new List<GraphNode>();

		/// <summary>
		/// Maps each user-provided node to its internal GraphNode.
		/// </summary>
		private readonly Dictionary<T, GraphNode> NodeMap = new Dictionary<T, GraphNode>();

		/// <summary>
		/// Output: list of strongly connected components. Each SCC is an array of original nodes.
		/// Ordered root-to-leaf: condensation edges always point from lower to higher SCC index.
		/// Always populated after Build().
		/// </summary>
		private readonly List<T[]> ResultSCCs = new List<T[]>();

		/// <summary>
		/// Output: maps each original node to the index of its SCC in ResultSCCs.
		/// Always populated after Build().
		/// </summary>
		private readonly Dictionary<T, int> ResultNodeToSCCIndex = new Dictionary<T, int>();

		/// <summary>
		/// Output: adjacency list of the condensation graph. ResultCondensedEdges[i] holds the
		/// SCC indices that SCC i has outgoing edges to. Only populated when Build() returns true.
		/// </summary>
		private readonly List<int[]> ResultCondensedEdges = new List<int[]>();

		/// <summary>
		/// Initializes the builder and constructs the internal graph from the provided edges.
		/// All nodes referenced by edges (both source and destination) are included.
		/// Self-edges are discarded.
		/// </summary>
		/// <param name="Edges">Directed edges as (source, destination) tuples</param>
		public CondensationGraphBuilder(List<Tuple<T, T>> Edges)
		{
			CreateGraph(Edges);
		}

		/// <summary>
		/// Runs Kosaraju-Sharir's algorithm to compute the condensation graph.
		/// </summary>
		/// <returns>
		/// True if cycles were found and the condensation differs from the input graph.
		/// False if the input graph is already a DAG.
		/// </returns>
		public bool Build()
		{
			ResultSCCs.Clear();
			ResultNodeToSCCIndex.Clear();
			ResultCondensedEdges.Clear();

			int NumVertices = Nodes.Count;
			if (NumVertices == 0)
			{
				return false;
			}

			// Phase 1 — Iterative DFS on the original graph.
			// Records each vertex in post-order (after all outgoing edges are exhausted).
			// Any back-edge to an InProgress vertex (other than a self-edge) indicates a cycle.
			List<int> PostOrder = new List<int>(NumVertices);
			bool HasCycle = false;

			{
				VisitStatus[] Status = new VisitStatus[NumVertices]; // default: NotVisited
				List<(int Vertex, int NextEdge)> Stack = new List<(int, int)>(NumVertices);

				for (int Root = 0; Root < NumVertices; ++Root)
				{
					if (Status[Root] != VisitStatus.NotVisited)
					{
						continue;
					}
					Status[Root] = VisitStatus.InProgress;
					Stack.Add((Root, 0));

					while (Stack.Count > 0)
					{
						(int Vertex, int NextEdge) = Stack[Stack.Count - 1];
						List<GraphNode> Edges = Nodes[Vertex].Links;
						bool Pushed = false;

						while (NextEdge < Edges.Count)
						{
							int EdgeVertex = Edges[NextEdge].Index;
							++NextEdge;

							if (Status[EdgeVertex] == VisitStatus.Visited)
							{
								// Already fully processed; nothing to do.
							}
							else if (Status[EdgeVertex] == VisitStatus.NotVisited)
							{
								Status[EdgeVertex] = VisitStatus.InProgress;
								Stack[Stack.Count - 1] = (Vertex, NextEdge);
								Stack.Add((EdgeVertex, 0));
								Pushed = true;
								break;
							}
							else // InProgress — back edge detected
							{
								// Self-edges are not counted as cycles; they are discarded during CreateGraph.
								if (EdgeVertex != Vertex)
								{
									HasCycle = true;
								}
							}
						}

						if (!Pushed)
						{
							PostOrder.Add(Vertex);
							Status[Vertex] = VisitStatus.Visited;
							Stack.RemoveAt(Stack.Count - 1);
						}
					}
				}
			}

			// No cycles found: input is already a DAG.
			// Populate SCCs as an identity mapping in reverse post-order (root-to-leaf).
			// ResultCondensedEdges is left empty per the C++ TryConstructCondensationGraph contract.
			if (!HasCycle)
			{
				ResultSCCs.Capacity = NumVertices;
				ResultNodeToSCCIndex.EnsureCapacity(NumVertices);

				for (int SCCIndex = 0; SCCIndex < NumVertices; ++SCCIndex)
				{
					T NodeData = Nodes[PostOrder[NumVertices - 1 - SCCIndex]].Data;
					ResultSCCs.Add(new T[] { NodeData });
					ResultNodeToSCCIndex[NodeData] = SCCIndex;
				}

				return false;
			}

			// Phase 2 — Iterative DFS on the transpose graph in reverse post-order.
			// Each unassigned vertex seeds a new SCC. All vertices reachable via TransposeLinks
			// (i.e., all vertices that can reach the seed in the original graph) join the same SCC.
			// Processing in reverse post-order ensures SCCs are discovered root-to-leaf.
			{
				bool[] Assigned = new bool[NumVertices];
				List<(int Vertex, int NextEdge)> Stack = new List<(int, int)>(NumVertices);

				for (int i = NumVertices - 1; i >= 0; --i)
				{
					int Root = PostOrder[i];
					if (Assigned[Root])
					{
						continue;
					}

					List<int> SCCVertices = new List<int>();
					Assigned[Root] = true;
					SCCVertices.Add(Root);
					Stack.Add((Root, 0));

					while (Stack.Count > 0)
					{
						(int Vertex, int NextEdge) = Stack[Stack.Count - 1];
						List<GraphNode> TransposeEdges = Nodes[Vertex].TransposeLinks;
						bool Pushed = false;

						while (NextEdge < TransposeEdges.Count)
						{
							int EdgeVertex = TransposeEdges[NextEdge].Index;
							++NextEdge;

							if (!Assigned[EdgeVertex])
							{
								Assigned[EdgeVertex] = true;
								SCCVertices.Add(EdgeVertex);
								Stack[Stack.Count - 1] = (Vertex, NextEdge);
								Stack.Add((EdgeVertex, 0));
								Pushed = true;
								break;
							}
						}

						if (!Pushed)
						{
							Stack.RemoveAt(Stack.Count - 1);
						}
					}

					int SCCIndex = ResultSCCs.Count;
					T[] SCCData = new T[SCCVertices.Count];
					for (int j = 0; j < SCCVertices.Count; ++j)
					{
						T NodeData = Nodes[SCCVertices[j]].Data;
						SCCData[j] = NodeData;
						ResultNodeToSCCIndex[NodeData] = SCCIndex;
					}
					ResultSCCs.Add(SCCData);
				}
			}

			// Phase 3 — Build condensation graph edges.
			// For each SCC, union the outgoing edges of all its member nodes into the condensed
			// edge list, mapping each target node to its SCC index and deduplicating with a
			// boolean scratch array that is spot-cleared per iteration.
			{
				int NumSCCs = ResultSCCs.Count;
				bool[] EdgeAdded = new bool[NumSCCs];

				for (int SCCIndex = 0; SCCIndex < NumSCCs; ++SCCIndex)
				{
					List<int> SCCEdges = new List<int>();

					foreach (T InNode in ResultSCCs[SCCIndex])
					{
						foreach (GraphNode Neighbor in NodeMap[InNode].Links)
						{
							int NeighborSCC = ResultNodeToSCCIndex[Neighbor.Data];
							// NeighborSCC != SCCIndex also removes condensation self-edges
							if (NeighborSCC != SCCIndex && !EdgeAdded[NeighborSCC])
							{
								EdgeAdded[NeighborSCC] = true;
								SCCEdges.Add(NeighborSCC);
							}
						}
					}

					// Clear only the entries we touched — faster than resetting the whole array.
					foreach (int EdgeSCC in SCCEdges)
					{
						EdgeAdded[EdgeSCC] = false;
					}

					ResultCondensedEdges.Add(SCCEdges.ToArray());
				}
			}

			return true;
		}

		/// <summary>
		/// Returns the list of strongly connected components (valid after calling Build()).
		/// Each SCC is an array of original nodes. Ordered root-to-leaf in the condensation graph.
		/// Always populated, even when Build() returns false.
		/// </summary>
		public List<T[]> GetSCCs() => ResultSCCs;

		/// <summary>
		/// Returns a mapping from each original node to the index of its SCC in GetSCCs()
		/// (valid after calling Build()). Always populated, even when Build() returns false.
		/// </summary>
		public IReadOnlyDictionary<T, int> GetNodeToSCCIndex() => ResultNodeToSCCIndex;

		/// <summary>
		/// Returns the adjacency list of the condensation graph (valid after calling Build()).
		/// GetCondensedEdges()[i] lists the SCC indices that SCC i has outgoing edges to.
		/// Only populated when Build() returns true; empty when Build() returns false.
		/// </summary>
		public List<int[]> GetCondensedEdges() => ResultCondensedEdges;

		/// <summary>
		/// Constructs the internal graph from the provided edge list.
		/// Nodes are added in the order they first appear. Self-edges are discarded.
		/// </summary>
		private void CreateGraph(List<Tuple<T, T>> Edges)
		{
			// First pass: register all nodes in insertion order.
			foreach (Tuple<T, T> Edge in Edges)
			{
				if (!NodeMap.ContainsKey(Edge.Item1))
				{
					GraphNode Node = new GraphNode(Edge.Item1, Nodes.Count);
					Nodes.Add(Node);
					NodeMap[Edge.Item1] = Node;
				}
				if (!NodeMap.ContainsKey(Edge.Item2))
				{
					GraphNode Node = new GraphNode(Edge.Item2, Nodes.Count);
					Nodes.Add(Node);
					NodeMap[Edge.Item2] = Node;
				}
			}

			// Second pass: add edges, discarding self-edges.
			foreach (Tuple<T, T> Edge in Edges)
			{
				GraphNode Src = NodeMap[Edge.Item1];
				GraphNode Dst = NodeMap[Edge.Item2];
				if (Src == Dst)
				{
					continue;
				}
				Src.Links.Add(Dst);
				Dst.TransposeLinks.Add(Src);
			}
		}

		private enum VisitStatus : byte
		{
			NotVisited = 0,
			InProgress = 1,
			Visited    = 2,
		}

		private class GraphNode
		{
			/// <summary>User-provided node object.</summary>
			public T Data;

			/// <summary>Position in the Nodes list; used as an array index during Build().</summary>
			public int Index;

			/// <summary>Outgoing edges in the original graph.</summary>
			public List<GraphNode> Links = new List<GraphNode>();

			/// <summary>Incoming edges in the original graph (outgoing edges in the transpose graph).</summary>
			public List<GraphNode> TransposeLinks = new List<GraphNode>();

			public GraphNode(T Data, int Index)
			{
				this.Data  = Data;
				this.Index = Index;
			}
		}
	}
}

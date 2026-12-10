// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "AssetGraph.h"

/**
 * The pak-to-pak dependency graph derived from the asset graph: nodes are containers, edges are
 * "an asset in A depends on an asset in B", and each edge keeps the assets responsible so the view
 * can answer why one container needs another.
 *
 * Free of Slate, so it can be tested and exported without a window.
 */

/** One container. Sizes are summed over the assets attributed to it. */
struct FContainerNode
{
	/** Variant-collapsed -- see FContainerGraph. */
	FString Name;
	int32 AssetCount = 0;
	uint64 Size = 0;
	uint64 CompressedSize = 0;
};

/** One directed pak-to-pak dependency, with the evidence for it. */
struct FContainerEdge
{
	/** Indices into FContainerGraph::Nodes. */
	int32 FromIndex = INDEX_NONE;
	int32 ToIndex = INDEX_NONE;

	/** Asset-level references crossing this edge. Exact, and the weight to draw. */
	int32 HardCount = 0;
	int32 SoftCount = 0;

	/**
	 * A capped sample of the (referencing asset, referenced asset) pairs behind the counts, for
	 * display only. One edge can be justified by hundreds of thousands of pairs, so keeping them
	 * all would cost more than the rest of the graph; CollectEdgeJustifications gets the full list
	 * for a single edge.
	 */
	TArray<TPair<FString, FString>> SampleJustifications;

	bool IsBackEdge = false;
};

/**
 * Containers and the dependencies between them.
 *
 * Node identity drops the .utoc / .uondemandtoc / .o.utoc extension so every variant of one pak is
 * one node, and a chunk listed by more than one variant counts once. The variants share chunk ids,
 * so without this they appear separately and show spurious edges to each other.
 */
struct FContainerGraph
{
	TArray<FContainerNode> Nodes;
	TArray<FContainerEdge> Edges;

	/**
	 * Strongly-connected components of two or more nodes.
	 *
	 * Reported, not resolved: what to do about a cycle -- mark its back edges, or collapse it into
	 * one expandable node -- is a presentation decision.
	 */
	TArray<TArray<int32>> Cycles;

	int32 FindNode(const FString& Name) const;
	const FContainerEdge* FindEdge(int32 FromIndex, int32 ToIndex) const;

	/** Total asset-level references crossing any edge. */
	int32 TotalCrossings() const;
};

/** How many justifying pairs each edge keeps for display. */
inline constexpr int32 DefaultJustificationSampleCap = 16;

/**
 * Build the container graph in one pass over the asset graph.
 *
 * A dependency contributes one crossing when its target resolves into a different container.
 * Dependencies that resolve to no asset name no container, so they place no edge.
 *
 * Reads only, so it is safe on a published view and needs no lock of its own.
 */
FContainerGraph BuildContainerGraph(
	const IAssetGraph& Graph,
	int32 SampleCap = DefaultJustificationSampleCap);

/**
 * Every justifying pair for one edge, not just the sample, so the full cost is paid only when
 * someone asks to export one dependency.
 *
 * @return (referencing asset, referenced asset) display names, in asset-graph order.
 */
TArray<TPair<FString, FString>> CollectEdgeJustifications(
	const IAssetGraph& Graph,
	const FString& FromContainer,
	const FString& ToContainer);

/**
 * Which side of a container's references to collect.
 *
 * Asking for one direction is how the caller opts in to that direction in full: a base chunk has
 * a handful of outgoing references and over a million incoming ones, so the choice is the size
 * control. Neither direction is capped.
 */
enum class EContainerJustificationDirection : uint8
{
	/** References from the subject container out to others. */
	Outgoing,
	/** References from other containers into the subject. */
	Incoming,
	Both
};

/** One cross-container reference touching a container, and which way it points. */
struct FContainerJustification
{
	FString ReferencingAsset;
	FString ReferencedAsset;

	/**
	 * The container at the other end of the reference, identity-resolved: the .utoc /
	 * .uondemandtoc / .o.utoc extension is dropped, so it matches the node names in the container
	 * graph rather than the raw ContainerName on an asset.
	 */
	FString OtherContainer;

	/** True when the subject container holds the referencing asset, false when it holds the referenced one. */
	bool bOutgoing = false;
};

/**
 * Every justifying pair for every edge touching one container, both directions.
 *
 * One walk of the asset graph: calling CollectEdgeJustifications per edge would walk it once per
 * edge instead.
 *
 * @return rows in asset-graph order; empty when the container has no cross-container references.
 */
TArray<FContainerJustification> CollectContainerJustifications(
	const IAssetGraph& Graph,
	const FString& Container,
	EContainerJustificationDirection Direction = EContainerJustificationDirection::Both);

/** A group of containers coupled at or above the threshold: what a multi-circle layout draws as one ring. */
struct FContainerCluster
{
	/** Indices into FContainerGraph::Nodes, ascending so the grouping is reproducible. */
	TArray<int32> Members;

	/** Crossings with both ends inside this cluster. */
	int64 InternalWeight = 0;
};

/**
 * Group containers by coupling strength, where coupling is the UNDIRECTED sum of crossings: for
 * "are these two tied together?", 60 references each way is as tight as 120 one way.
 *
 * Takes a threshold rather than discovering clusters, because there is nothing intrinsic to
 * discover: real coupling falls off smoothly with no gap to cut at, so the threshold decides the
 * answer and has to be the caller's to set.
 *
 * @param MinCoupling the least coupling that binds two containers into one cluster.
 *        Edges naming a node outside Nodes are ignored, matching AssignLayers.
 * @return one entry per cluster INCLUDING single-container ones, so every node appears exactly
 *         once; largest first, ties by first member index.
 */
TArray<FContainerCluster> ClusterByCoupling(const FContainerGraph& Graph, int64 MinCoupling);

/** The variant-collapsed node identity: "pakchunk0-Windows" for the .utoc, its .uondemandtoc twin
 *  and its .o.utoc optional variant alike. */
FString ContainerIdentity(const FString& ContainerName);

/**
 * Longest-path layer assignment: layer(v) = the longest chain of dependencies ending at v.
 *
 * Takes an arbitrary directed graph, not a DAG. Edges that close a cycle are dropped first, because
 * longest-path layering is undefined on a cyclic graph: a relaxation loop over one pushes its
 * members apart until it runs out of passes and calls that a layout. Expanding a cycle in the
 * layered layout reaches that case, so the robustness belongs here rather than in a precondition
 * the view is expected to maintain.
 *
 * @param NumNodes nodes are 0..NumNodes-1.
 * @param Edges (from, to) index pairs; out-of-range and self-edges are ignored.
 * @return one layer per node, each >= 0. Isolated nodes get 0.
 */
TArray<int32> AssignLayers(int32 NumNodes, const TArray<TPair<int32, int32>>& Edges);

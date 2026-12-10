// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import type { DependencyEdge } from "./DependencyEdges";
import { compareNodesByName, computeDependencyChain, DependencyGraphModel, DependencyNode, GraphLabel } from "./JobDependencyGraphModel";

/** The nodes and edges shown for one label (or the whole job), optionally narrowed to one node's chain. */
export type GraphScope = {
   label?: GraphLabel;
   /** Every node in scope, sorted by name. */
   nodeIds: readonly string[];
   /** Label members; empty when no label is selected. */
   memberIds: readonly string[];
   /** Upstream prerequisites of label members that aren't members themselves. */
   contextIds: readonly string[];
   edges: readonly DependencyEdge[];
   /** A label index was requested that this job doesn't have. */
   invalidLabel: boolean;
};

export type GraphSearchResult = {
   node: DependencyNode;
   /** True when the node is outside the current scope; selecting it widens the scope. */
   outsideScope: boolean;
};

/** Builds a label scope, plus the upstream context needed to explain it. */
export function buildGraphScope(model: DependencyGraphModel, labelIndex?: number): GraphScope {
   if (labelIndex === undefined) {
      return { nodeIds: sortIds(model, model.nodes.keys()), memberIds: [], contextIds: [], edges: model.edges, invalidLabel: false };
   }

   const label = model.labels[labelIndex];
   if (!label) {
      return { nodeIds: [], memberIds: [], contextIds: [], edges: [], invalidLabel: true };
   }

   const memberIds = [...new Set(label.steps)].filter(id => model.nodes.has(id));
   const members = new Set(memberIds);
   const included = new Set(memberIds);
   const queue = [...memberIds];
   for (let head = 0; head < queue.length; head++) {
      for (const edge of model.incoming.get(queue[head]) ?? []) {
         if (!included.has(edge.prerequisiteId)) {
            included.add(edge.prerequisiteId);
            queue.push(edge.prerequisiteId);
         }
      }
   }

   return {
      label,
      nodeIds: sortIds(model, included),
      memberIds,
      contextIds: sortIds(model, [...included].filter(id => !members.has(id))),
      edges: model.edges.filter(edge => included.has(edge.prerequisiteId) && included.has(edge.dependentId)),
      invalidLabel: false,
   };
}

/** Narrows a scope to the transitive prerequisites and dependents of one node. */
export function restrictScopeToChain(scope: GraphScope, model: DependencyGraphModel, anchorId: string): GraphScope {
   const chain = computeDependencyChain(model, anchorId);
   const inChain = (id: string) => chain.nodeIds.has(id);
   return {
      ...scope,
      nodeIds: scope.nodeIds.filter(inChain),
      memberIds: scope.memberIds.filter(inChain),
      contextIds: scope.contextIds.filter(inChain),
      edges: scope.edges.filter(edge => chain.edgeKeys.has(edge.key) && inChain(edge.prerequisiteId) && inChain(edge.dependentId)),
   };
}

/** Finds nodes by literal ID or name: exact matches first, then prefixes, then substrings. An empty query returns every node. */
export function searchDependencyNodes(model: DependencyGraphModel, query: string, scopeNodeIds?: ReadonlySet<string>): GraphSearchResult[] {
   const needle = query.trim().toLocaleLowerCase();
   const ranked: Array<{ result: GraphSearchResult; rank: number }> = [];
   for (const node of model.nodes.values()) {
      const rank = needle ? searchRank(node.id.toLocaleLowerCase(), node.name.toLocaleLowerCase(), needle) : 0;
      if (rank >= 0) {
         ranked.push({ result: { node, outsideScope: !!scopeNodeIds && !scopeNodeIds.has(node.id) }, rank });
      }
   }
   return ranked
      .sort((first, second) => first.rank - second.rank || compareNodesByName(first.result.node, second.result.node))
      .map(entry => entry.result);
}

function searchRank(id: string, name: string, needle: string): number {
   if (id === needle) {
      return 0;
   }
   if (name === needle) {
      return 1;
   }
   if (id.startsWith(needle)) {
      return 2;
   }
   if (name.startsWith(needle)) {
      return 3;
   }
   if (id.includes(needle)) {
      return 4;
   }
   return name.includes(needle) ? 5 : -1;
}

function sortIds(model: DependencyGraphModel, ids: Iterable<string>): string[] {
   return [...ids].sort((first, second) => compareNodesByName(model.nodes.get(first)!, model.nodes.get(second)!));
}

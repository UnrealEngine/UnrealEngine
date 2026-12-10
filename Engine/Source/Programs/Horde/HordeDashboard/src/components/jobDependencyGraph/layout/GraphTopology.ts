// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { compareOrdinal, DependencyEdge } from "../model/DependencyEdges";
import { GRAPH_NODE_HEIGHT, GRAPH_ROW_GAP, LayoutGraph } from "./GraphLayoutTypes";

export { compareEdges } from "../model/DependencyEdges";

export type OrderingPair = {
   from: string;
   to: string;
};

export type CompactRankPlacement = {
   centers: Map<string, number>;
   rankTops: Map<number, number>;
   realCounts: Map<number, number>;
};

const keyCollator = new Intl.Collator();
const stableKeys = new WeakMap<LayoutGraph, Map<string, string>>();

/** Name-then-ID key used for every tie-break, so a layout never depends on response order. */
export function stableNodeKey(graph: LayoutGraph, id: string): string {
   let keys = stableKeys.get(graph);
   if (!keys) {
      keys = new Map();
      stableKeys.set(graph, keys);
   }
   let key = keys.get(id);
   if (key === undefined) {
      key = `${graph.nodes.get(id)!.name}\u0000${id}`;
      keys.set(id, key);
   }
   return key;
}

export function compareStableKeys(first: string, second: string): number {
   return keyCollator.compare(first, second);
}

export function compareLayoutNodes(graph: LayoutGraph, first: string, second: string): number {
   return keyCollator.compare(stableNodeKey(graph, first), stableNodeKey(graph, second));
}

/** Finds undirected components so each can be positioned and packed independently. */
export function findConnectedComponents(
   ids: string[],
   edges: readonly DependencyEdge[],
   graph: LayoutGraph,
): string[][] {
   const adjacency = new Map<string, string[]>();

   for (const id of ids) {
      adjacency.set(id, []);
   }

   for (const edge of edges) {
      if (!adjacency.has(edge.prerequisiteId) || !adjacency.has(edge.dependentId)) {
         continue;
      }
      adjacency.get(edge.prerequisiteId)!.push(edge.dependentId);
      adjacency.get(edge.dependentId)!.push(edge.prerequisiteId);
   }

   for (const neighbors of adjacency.values()) {
      neighbors.sort((first, second) => compareLayoutNodes(graph, first, second));
   }

   const unseen = new Set(ids);
   const components: string[][] = [];

   for (const start of ids) {
      if (!unseen.delete(start)) {
         continue;
      }

      const queue = [start];
      const component: string[] = [];

      for (let head = 0; head < queue.length; head++) {
         const id = queue[head];
         component.push(id);

         for (const neighbor of adjacency.get(id) ?? []) {
            if (unseen.delete(neighbor)) {
               queue.push(neighbor);
            }
         }
      }

      component.sort((first, second) => compareLayoutNodes(graph, first, second));
      components.push(component);
   }

   return components;
}

/** Uses iterative Kosaraju traversal to avoid recursion limits on large jobs. */
export function findStronglyConnectedComponents(
   ids: string[],
   edges: readonly DependencyEdge[],
   graph: LayoutGraph,
): string[][] {
   const outgoing = new Map<string, string[]>();
   const incoming = new Map<string, string[]>();

   for (const id of ids) {
      outgoing.set(id, []);
      incoming.set(id, []);
   }

   for (const edge of edges) {
      if (!outgoing.has(edge.prerequisiteId) || !outgoing.has(edge.dependentId)) {
         continue;
      }

      outgoing.get(edge.prerequisiteId)!.push(edge.dependentId);
      incoming.get(edge.dependentId)!.push(edge.prerequisiteId);
   }

   for (const adjacency of [outgoing, incoming]) {
      for (const neighbors of adjacency.values()) {
         neighbors.sort((first, second) => compareLayoutNodes(graph, first, second));
      }
   }

   const visited = new Set<string>();
   const finishOrder: string[] = [];

   for (const start of ids) {
      if (visited.has(start)) {
         continue;
      }

      visited.add(start);
      const stack: Array<{ id: string; nextIndex: number }> = [{ id: start, nextIndex: 0 }];

      while (stack.length) {
         const current = stack[stack.length - 1];
         const next = outgoing.get(current.id)![current.nextIndex++];

         if (next === undefined) {
            finishOrder.push(current.id);
            stack.pop();
         } else if (!visited.has(next)) {
            visited.add(next);
            stack.push({ id: next, nextIndex: 0 });
         }
      }
   }

   const components: string[][] = [];
   visited.clear();

   for (let index = finishOrder.length - 1; index >= 0; index--) {
      const start = finishOrder[index];
      if (visited.has(start)) {
         continue;
      }

      const component: string[] = [];
      const stack = [start];
      visited.add(start);

      while (stack.length) {
         const id = stack.pop()!;
         component.push(id);

         for (const next of incoming.get(id) ?? []) {
            if (!visited.has(next)) {
               visited.add(next);
               stack.push(next);
            }
         }
      }

      component.sort((first, second) => compareLayoutNodes(graph, first, second));
      components.push(component);
   }

   return components;
}

/** Assigns one rank per acyclic strongly connected component. */
export function assignRanks(
   edges: readonly DependencyEdge[],
   stronglyConnectedComponents: string[][],
   graph: LayoutGraph,
): Map<string, number> {
   const componentByNode = new Map<string, number>();

   stronglyConnectedComponents.forEach((component, componentIndex) => {
      component.forEach(id => componentByNode.set(id, componentIndex));
   });

   const dependents = stronglyConnectedComponents.map(() => new Set<number>());
   const indegree = stronglyConnectedComponents.map(() => 0);

   for (const edge of edges) {
      const prerequisite = componentByNode.get(edge.prerequisiteId);
      const dependent = componentByNode.get(edge.dependentId);
      if (prerequisite === undefined || dependent === undefined) {
         continue;
      }

      if (prerequisite !== dependent && !dependents[prerequisite].has(dependent)) {
         dependents[prerequisite].add(dependent);
         indegree[dependent]++;
      }
   }

   const ranks = stronglyConnectedComponents.map(() => 0);
   const queue = stronglyConnectedComponents
      .map((_, index) => index)
      .filter(index => indegree[index] === 0)
      .sort((first, second) => compareLayoutNodes(graph, stronglyConnectedComponents[first][0], stronglyConnectedComponents[second][0]));

   for (let head = 0; head < queue.length; head++) {
      const current = queue[head];
      const sortedDependents = [...dependents[current]].sort((first, second) =>
         compareLayoutNodes(graph, stronglyConnectedComponents[first][0], stronglyConnectedComponents[second][0]));

      for (const dependent of sortedDependents) {
         ranks[dependent] = Math.max(ranks[dependent], ranks[current] + 1);

         if (--indegree[dependent] === 0) {
            queue.push(dependent);
         }
      }
   }

   const result = new Map<string, number>();
   stronglyConnectedComponents.forEach((component, componentIndex) => {
      component.forEach(id => result.set(id, ranks[componentIndex]));
   });

   return result;
}

export function adjacentOrderingPairs(
   edges: readonly DependencyEdge[],
   ranks: Map<string, number>,
): OrderingPair[] {
   const pairs = new Map<string, OrderingPair>();

   for (const edge of edges) {
      const prerequisiteRank = ranks.get(edge.prerequisiteId);
      const dependentRank = ranks.get(edge.dependentId);

      if (prerequisiteRank !== undefined && dependentRank !== undefined && dependentRank - prerequisiteRank === 1) {
         const key = `${edge.prerequisiteId}\u0000${edge.dependentId}`;
         pairs.set(key, { from: edge.prerequisiteId, to: edge.dependentId });
      }
   }

   return [...pairs.values()].sort((first, second) =>
      compareOrdinal(first.from, second.from) || compareOrdinal(first.to, second.to));
}

function indexPairsByCrossedLayer(
   pairs: readonly OrderingPair[],
   ranks: Map<string, number>,
): Map<number, OrderingPair[]> {
   const result = new Map<number, OrderingPair[]>();

   for (const pair of pairs) {
      const fromRank = ranks.get(pair.from);
      const toRank = ranks.get(pair.to);

      if (fromRank === undefined || toRank === undefined || fromRank >= toRank) {
         continue;
      }

      for (let layer = fromRank; layer < toRank; layer++) {
         const layerPairs = result.get(layer);

         if (layerPairs) {
            layerPairs.push(pair);
         } else {
            result.set(layer, [pair]);
         }
      }
   }

   return result;
}

/** Counts crossings with a Fenwick tree rather than comparing every edge pair. */
function countCrossings(
   order: Map<number, string[]>,
   pairs: readonly OrderingPair[],
   ranks: Map<string, number>,
   layers?: readonly number[],
   indexedPairs?: Map<number, OrderingPair[]>,
   maintainedPositions?: Map<string, number>,
): number {
   const positionsByRank = maintainedPositions
      ? undefined
      : new Map([...order].map(([rank, ids]) => [rank, new Map(ids.map((id, index) => [id, index]))]));

   const positionOf = (id: string) => maintainedPositions?.get(id)
      ?? positionsByRank?.get(ranks.get(id)!)?.get(id)
      ?? 0;

   const virtualPosition = (pair: OrderingPair, rank: number) => {
      const fromRank = ranks.get(pair.from)!;
      const toRank = ranks.get(pair.to)!;
      const from = positionOf(pair.from);
      const to = positionOf(pair.to);

      if (rank === fromRank) {
         return from;
      }

      if (rank === toRank) {
         return to;
      }

      return from + (to - from) * (rank - fromRank) / (toRank - fromRank);
   };

   const pairsByLayer = indexedPairs ?? indexPairsByCrossedLayer(pairs, ranks);
   const rankedLayers = layers ?? [...pairsByLayer.keys()].sort((first, second) => first - second);
   let crossingCount = 0;

   for (const rank of rankedLayers) {
      const links = (pairsByLayer.get(rank) ?? [])
         .map(pair => ({
            from: virtualPosition(pair, rank),
            to: virtualPosition(pair, rank + 1),
            key: `${pair.from}\u0000${pair.to}`,
         }))
         .sort((first, second) => first.from - second.from || first.to - second.to || compareOrdinal(first.key, second.key));

      if (links.length < 2) {
         continue;
      }

      const targetPositions = [...new Set(links.map(link => link.to))].sort((first, second) => first - second);
      const targetIndex = new Map(targetPositions.map((value, index) => [value, index]));
      const tree = new Int32Array(targetPositions.length + 1);
      let seen = 0;

      const add = (index: number) => {
         for (let treeIndex = index + 1; treeIndex < tree.length; treeIndex += treeIndex & -treeIndex) {
            tree[treeIndex]++;
         }
      };

      const sum = (index: number) => {
         let total = 0;

         for (let treeIndex = index; treeIndex > 0; treeIndex -= treeIndex & -treeIndex) {
            total += tree[treeIndex];
         }

         return total;
      };

      for (const link of links) {
         const index = targetIndex.get(link.to)!;
         crossingCount += seen - sum(index + 1);
         add(index);
         seen++;
      }
   }

   return crossingCount;
}

function median(values: number[]): number {
   if (!values.length) {
      return 0;
   }

   values.sort((first, second) => first - second);
   const middle = Math.floor(values.length / 2);
   return values.length % 2 ? values[middle] : (values[middle - 1] + values[middle]) / 2;
}

/** Mutates `rankOrder` with the best ordering found by bounded median sweeps. */
export function reduceCrossings(
   rankOrder: Map<number, string[]>,
   pairs: OrderingPair[],
   rankByNode: Map<string, number>,
): void {
   const pairsByLayer = indexPairsByCrossedLayer(pairs, rankByNode);
   const positions = positionsFor(rankOrder);
   let bestScore = countCrossings(rankOrder, pairs, rankByNode, undefined, pairsByLayer, positions);
   let bestOrder = copyRankOrder(rankOrder);

   const neighbors = new Map<string, string[]>();
   for (const pair of pairs) {
      append(neighbors, pair.from, pair.to);
      append(neighbors, pair.to, pair.from);
   }

   const refreshPositions = (rank: number) => {
      rankOrder.get(rank)!.forEach((id, position) => positions.set(id, position));
   };

   for (let pass = 0; pass < 4; pass++) {
      for (const direction of [1, -1]) {
         const ranks = [...rankOrder.keys()].sort((first, second) => direction * (first - second));

         for (const rank of ranks) {
            const ids = rankOrder.get(rank)!;
            if (ids.length < 2) {
               continue;
            }

            const scores = new Map<string, number>();
            for (const id of ids) {
               const neighborPositions = (neighbors.get(id) ?? [])
                  .map(neighbor => positions.get(neighbor))
                  .filter((value): value is number => value !== undefined);

               scores.set(id, neighborPositions.length ? median(neighborPositions) : positions.get(id) ?? 0);
            }

            const affectedLayers = [rank - 1, rank].filter(layer => pairsByLayer.has(layer));
            const previousScore = countCrossings(rankOrder, pairs, rankByNode, affectedLayers, pairsByLayer, positions);
            const candidate = [...ids].sort((first, second) =>
               scores.get(first)! - scores.get(second)!
               || positions.get(first)! - positions.get(second)!
               || compareOrdinal(first, second));

            rankOrder.set(rank, candidate);
            refreshPositions(rank);

            const candidateScore = countCrossings(rankOrder, pairs, rankByNode, affectedLayers, pairsByLayer, positions);
            if (candidateScore >= previousScore) {
               rankOrder.set(rank, ids);
               refreshPositions(rank);
            }
         }

         const completeScore = countCrossings(rankOrder, pairs, rankByNode, undefined, pairsByLayer, positions);
         if (completeScore < bestScore) {
            bestScore = completeScore;
            bestOrder = copyRankOrder(rankOrder);
         }
      }
   }

   for (const [rank, ids] of bestOrder) {
      rankOrder.set(rank, [...ids]);
   }
}

function copyRankOrder(order: Map<number, string[]>): Map<number, string[]> {
   return new Map([...order].map(([rank, ids]) => [rank, [...ids]]));
}

function positionsFor(order: Map<number, string[]>): Map<string, number> {
   return new Map([...order.values()].flatMap(ids => ids.map((id, index) => [id, index] as const)));
}

function append(map: Map<string, string[]>, key: string, value: string): void {
   const values = map.get(key);

   if (values) {
      values.push(value);
   } else {
      map.set(key, [value]);
   }
}

/** Centers real nodes while virtual waypoints remain ordering-only entries. */
export function placeCompactRanks(
   rankOrder: Map<number, string[]>,
   graph: LayoutGraph,
): CompactRankPlacement {
   const realCounts = new Map<number, number>();
   let maxNodesPerRank = 0;

   for (const [rank, ids] of rankOrder) {
      const count = ids.reduce((total, id) => total + (graph.nodes.has(id) ? 1 : 0), 0);
      realCounts.set(rank, count);
      maxNodesPerRank = Math.max(maxNodesPerRank, count);
   }

   const rowPitch = GRAPH_NODE_HEIGHT + GRAPH_ROW_GAP;
   const rankTops = new Map<number, number>();
   const centers = new Map<string, number>();

   for (const [rank, ids] of rankOrder) {
      const count = realCounts.get(rank)!;
      const rankTop = (maxNodesPerRank - count) * rowPitch / 2;
      rankTops.set(rank, rankTop);

      let realIndex = 0;
      for (const id of ids) {
         if (graph.nodes.has(id)) {
            centers.set(id, rankTop + GRAPH_NODE_HEIGHT / 2 + realIndex * rowPitch);
            realIndex++;
         }
      }
   }

   return { centers, rankTops, realCounts };
}

/** Reuses the nearest rank gap instead of allocating an edge-specific lane. */
export function sharedWaypointY(
   idealY: number,
   rank: number,
   placement: CompactRankPlacement,
): number {
   const count = placement.realCounts.get(rank) ?? 0;
   const rowPitch = GRAPH_NODE_HEIGHT + GRAPH_ROW_GAP;
   const firstCandidate = (placement.rankTops.get(rank) ?? 0) - GRAPH_ROW_GAP / 2;
   const index = Math.max(0, Math.min(count, Math.floor((idealY - firstCandidate) / rowPitch + 0.5)));
   return firstCandidate + index * rowPitch;
}

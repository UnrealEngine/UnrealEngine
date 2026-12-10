// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import type { DependencyEdge } from "../model/DependencyEdges";
import {
   DependencyGraphLayout,
   GRAPH_COMPONENT_GAP,
   GRAPH_NODE_HEIGHT,
   GRAPH_NODE_WIDTH,
   GRAPH_RANK_GAP,
   GRAPH_ROW_GAP,
   GRAPH_WAYPOINT_CAP,
   GraphLayoutNode,
   GraphRoute,
   GraphWaypoint,
   LayoutGraph,
} from "./GraphLayoutTypes";
import { makeRoute, routeBounds, routePath } from "./GraphRouting";
import {
   adjacentOrderingPairs,
   assignRanks,
   compareEdges,
   compareLayoutNodes,
   compareStableKeys,
   findConnectedComponents,
   findStronglyConnectedComponents,
   OrderingPair,
   placeCompactRanks,
   reduceCrossings,
   sharedWaypointY,
   stableNodeKey,
} from "./GraphTopology";

type ComponentIndex = {
   components: string[][];
   componentByNode: Map<string, number>;
   edgesByComponent: DependencyEdge[][];
};

type LayoutAccumulator = {
   nodes: Map<string, GraphLayoutNode>;
   routes: GraphRoute[];
   waypoints: GraphWaypoint[];
   cycleComponents: string[][];
   waypointCount: number;
   nextComponentY: number;
};

type ComponentLayoutInput = {
   graph: LayoutGraph;
   groupIndex: number;
   nodeIds: string[];
   edges: DependencyEdge[];
   isolatedIds: string[];
   attachIsolatedNodes: boolean;
   componentByNode: Map<string, number>;
   accumulator: LayoutAccumulator;
};

/** Produces the complete deterministic layout for one graph scope. */
export function layoutDependencyGraph(
   graph: LayoutGraph,
   nodeIds: readonly string[] = [...graph.nodes.keys()],
   edges: readonly DependencyEdge[] = graph.edges,
): DependencyGraphLayout {
   const allowedNodeIds = new Set(nodeIds);
   const sortedNodeIds = [...allowedNodeIds]
      .filter(id => graph.nodes.has(id))
      .sort((first, second) => compareLayoutNodes(graph, first, second));
   const localEdges = edges
      .filter(edge => allowedNodeIds.has(edge.prerequisiteId) && allowedNodeIds.has(edge.dependentId))
      .sort(compareEdges);

   const index = indexComponents(sortedNodeIds, localEdges, graph);
   const edgeBearing = index.components.map((_, componentIndex) => index.edgesByComponent[componentIndex].length > 0);
   const edgeComponentIndexes = index.components
      .map((_, componentIndex) => componentIndex)
      .filter(componentIndex => edgeBearing[componentIndex]);
   const mainComponentIndex = largestComponentIndex(edgeComponentIndexes, index.components);
   const isolatedIds = index.components
      .flatMap((component, componentIndex) => edgeBearing[componentIndex] ? [] : component)
      .sort((first, second) => compareLayoutNodes(graph, first, second));

   const accumulator: LayoutAccumulator = {
      nodes: new Map(),
      routes: [],
      waypoints: [],
      cycleComponents: [],
      waypointCount: 0,
      nextComponentY: 0,
   };

   if (mainComponentIndex === undefined) {
      if (isolatedIds.length) {
         layoutComponent({
            graph,
            groupIndex: 0,
            nodeIds: isolatedIds,
            edges: [],
            isolatedIds,
            attachIsolatedNodes: false,
            componentByNode: index.componentByNode,
            accumulator,
         });
      }
   } else {
      edgeComponentIndexes.forEach((componentIndex, groupIndex) => {
         layoutComponent({
            graph,
            groupIndex,
            nodeIds: index.components[componentIndex],
            edges: index.edgesByComponent[componentIndex],
            isolatedIds,
            attachIsolatedNodes: componentIndex === mainComponentIndex,
            componentByNode: index.componentByNode,
            accumulator,
         });
      });
   }

   return {
      nodes: accumulator.nodes,
      routes: accumulator.routes,
      waypoints: accumulator.waypoints,
      bounds: calculateLayoutBounds(accumulator.nodes, accumulator.routes),
      cycleComponents: accumulator.cycleComponents,
   };
}

function indexComponents(
   nodeIds: string[],
   edges: DependencyEdge[],
   graph: LayoutGraph,
): ComponentIndex {
   const components = findConnectedComponents(nodeIds, edges, graph);
   const componentByNode = new Map<string, number>();

   components.forEach((component, componentIndex) => {
      component.forEach(id => componentByNode.set(id, componentIndex));
   });

   const edgesByComponent = components.map(() => [] as DependencyEdge[]);
   for (const edge of edges) {
      const prerequisiteComponent = componentByNode.get(edge.prerequisiteId);
      const dependentComponent = componentByNode.get(edge.dependentId);

      if (prerequisiteComponent !== undefined && prerequisiteComponent === dependentComponent) {
         edgesByComponent[prerequisiteComponent].push(edge);
      }
   }

   return { components, componentByNode, edgesByComponent };
}

function largestComponentIndex(
   componentIndexes: number[],
   components: string[][],
): number | undefined {
   if (!componentIndexes.length) {
      return undefined;
   }

   return componentIndexes.reduce((largest, componentIndex) =>
      components[componentIndex].length > components[largest].length ? componentIndex : largest);
}

function layoutComponent(input: ComponentLayoutInput): void {
   const {
      graph,
      groupIndex,
      nodeIds,
      edges,
      isolatedIds,
      attachIsolatedNodes,
      componentByNode,
      accumulator,
   } = input;

   const stronglyConnectedComponents = findStronglyConnectedComponents(nodeIds, edges, graph);
   const selfLoopNodes = new Set(
      edges
         .filter(edge => edge.prerequisiteId === edge.dependentId)
         .map(edge => edge.prerequisiteId),
   );
   const cycleComponents = stronglyConnectedComponents.filter(component =>
      component.length > 1 || (component.length === 1 && selfLoopNodes.has(component[0])));
   const cycleNodeIds = new Set(cycleComponents.flat());
   accumulator.cycleComponents.push(...cycleComponents);

   const rankByNode = assignRanks(edges, stronglyConnectedComponents, graph);
   const rankOrder = groupNodesByRank(nodeIds, rankByNode, graph);
   const waypointsByEdge = addOrderingWaypoints(edges, rankByNode, rankOrder, accumulator);
   sortRanksWithWaypoints(rankOrder, graph);

   const virtualPairs = waypointOrderingPairs(edges, waypointsByEdge);
   const orderingPairs = [...adjacentOrderingPairs(edges, rankByNode), ...virtualPairs];

   reduceCrossings(rankOrder, orderingPairs, rankByNode);

   const placement = placeCompactRanks(rankOrder, graph);
   const componentNodes = createLayoutNodes(
      graph,
      rankOrder,
      placement.centers,
      componentByNode,
      cycleNodeIds,
      accumulator.nodes,
   );

   if (attachIsolatedNodes && isolatedIds.length) {
      attachIsolatesToMainComponent(
         isolatedIds,
         graph,
         componentByNode,
         componentNodes,
         accumulator.nodes,
      );
   }

   const componentWaypoints = [...waypointsByEdge.values()].flat();
   positionWaypoints(componentWaypoints, edges, rankByNode, placement.centers, placement);

   const { top, bottom } = nodeVerticalBounds(componentNodes);
   const componentRoutes = createComponentRoutes(
      edges,
      waypointsByEdge,
      accumulator.nodes,
      top,
      bottom,
   );
   accumulator.routes.push(...componentRoutes);

   packComponent(
      componentNodes,
      componentWaypoints,
      componentRoutes,
      groupIndex,
      accumulator,
   );

   accumulator.waypoints.push(...componentWaypoints);
}

function groupNodesByRank(
   nodeIds: string[],
   rankByNode: Map<string, number>,
   graph: LayoutGraph,
): Map<number, string[]> {
   const rankOrder = new Map<number, string[]>();

   for (const id of nodeIds) {
      const rank = rankByNode.get(id) ?? 0;
      const nodes = rankOrder.get(rank);

      if (nodes) {
         nodes.push(id);
      } else {
         rankOrder.set(rank, [id]);
      }
   }

   for (const nodes of rankOrder.values()) {
      nodes.sort((first, second) => compareLayoutNodes(graph, first, second));
   }

   return rankOrder;
}

function sortRanksWithWaypoints(
   rankOrder: Map<number, string[]>,
   graph: LayoutGraph,
): void {
   for (const ids of rankOrder.values()) {
      ids.sort((first, second) => {
         const firstKey = graph.nodes.has(first) ? stableNodeKey(graph, first) : first;
         const secondKey = graph.nodes.has(second) ? stableNodeKey(graph, second) : second;
         return compareStableKeys(firstKey, secondKey);
      });
   }
}

function addOrderingWaypoints(
   edges: DependencyEdge[],
   rankByNode: Map<string, number>,
   rankOrder: Map<number, string[]>,
   accumulator: LayoutAccumulator,
): Map<string, GraphWaypoint[]> {
   const waypointsByEdge = new Map<string, GraphWaypoint[]>();

   for (const edge of [...edges].sort(compareEdges)) {
      const fromRank = rankByNode.get(edge.prerequisiteId)!;
      const toRank = rankByNode.get(edge.dependentId)!;
      const waypointCount = fromRank < toRank ? toRank - fromRank - 1 : 0;

      if (!waypointCount || accumulator.waypointCount + waypointCount > GRAPH_WAYPOINT_CAP) {
         continue;
      }

      const waypoints: GraphWaypoint[] = [];
      for (let rank = fromRank + 1; rank < toRank; rank++) {
         const id = `\u0000waypoint\u0000${edge.key}\u0000${rank}`;
         const rankNodes = rankOrder.get(rank);

         if (rankNodes) {
            rankNodes.push(id);
         } else {
            rankOrder.set(rank, [id]);
         }

         rankByNode.set(id, rank);
         waypoints.push({ id, edgeKey: edge.key, rank, x: 0, y: 0 });
      }

      accumulator.waypointCount += waypointCount;
      waypointsByEdge.set(edge.key, waypoints);
   }

   return waypointsByEdge;
}

function waypointOrderingPairs(
   edges: DependencyEdge[],
   waypointsByEdge: Map<string, GraphWaypoint[]>,
): OrderingPair[] {
   const pairs: OrderingPair[] = [];

   for (const edge of edges) {
      const waypoints = waypointsByEdge.get(edge.key);
      if (!waypoints) {
         continue;
      }

      const chain = [edge.prerequisiteId, ...waypoints.map(waypoint => waypoint.id), edge.dependentId];
      for (let index = 0; index + 1 < chain.length; index++) {
         pairs.push({ from: chain[index], to: chain[index + 1] });
      }
   }

   return pairs;
}

function createLayoutNodes(
   graph: LayoutGraph,
   rankOrder: Map<number, string[]>,
   centers: Map<string, number>,
   componentByNode: Map<string, number>,
   cycleNodeIds: Set<string>,
   allNodes: Map<string, GraphLayoutNode>,
): GraphLayoutNode[] {
   const componentNodes: GraphLayoutNode[] = [];

   for (const [rank, ids] of rankOrder) {
      for (const id of ids) {
         // Waypoints share the rank order but aren't real nodes.
         if (!graph.nodes.has(id)) {
            continue;
         }

         const graphNode: GraphLayoutNode = {
            id,
            x: rank * (GRAPH_NODE_WIDTH + GRAPH_RANK_GAP),
            y: centers.get(id)! - GRAPH_NODE_HEIGHT / 2,
            width: GRAPH_NODE_WIDTH,
            height: GRAPH_NODE_HEIGHT,
            component: componentByNode.get(id)!,
            rank,
            cycle: cycleNodeIds.has(id),
         };

         componentNodes.push(graphNode);
         allNodes.set(id, graphNode);
      }
   }

   return componentNodes;
}

function attachIsolatesToMainComponent(
   isolatedIds: string[],
   graph: LayoutGraph,
   componentByNode: Map<string, number>,
   componentNodes: GraphLayoutNode[],
   allNodes: Map<string, GraphLayoutNode>,
): void {
   const rankZeroNodes = componentNodes.filter(node => node.rank === 0);
   const anchor = rankZeroNodes.reduce<GraphLayoutNode | undefined>((bottom, node) => {
      if (!bottom || node.y > bottom.y) {
         return node;
      }

      if (node.y === bottom.y && compareLayoutNodes(graph, node.id, bottom.id) > 0) {
         return node;
      }

      return bottom;
   }, undefined);

   if (!anchor) {
      return;
   }

   isolatedIds.forEach((id, index) => {
      const graphNode: GraphLayoutNode = {
         id,
         x: 0,
         y: anchor.y + (index + 1) * (GRAPH_NODE_HEIGHT + GRAPH_ROW_GAP),
         width: GRAPH_NODE_WIDTH,
         height: GRAPH_NODE_HEIGHT,
         component: componentByNode.get(id)!,
         rank: 0,
         cycle: false,
      };

      componentNodes.push(graphNode);
      allNodes.set(id, graphNode);
   });
}

function positionWaypoints(
   waypoints: GraphWaypoint[],
   edges: DependencyEdge[],
   rankByNode: Map<string, number>,
   centers: Map<string, number>,
   placement: ReturnType<typeof placeCompactRanks>,
): void {
   const edgesByKey = new Map(edges.map(edge => [edge.key, edge]));

   for (const waypoint of waypoints) {
      const edge = edgesByKey.get(waypoint.edgeKey)!;
      const fromY = centers.get(edge.prerequisiteId)!;
      const toY = centers.get(edge.dependentId)!;
      const fromRank = rankByNode.get(edge.prerequisiteId)!;
      const toRank = rankByNode.get(edge.dependentId)!;
      const progress = (waypoint.rank - fromRank) / (toRank - fromRank);
      const idealY = fromY + (toY - fromY) * progress;

      waypoint.x = waypoint.rank * (GRAPH_NODE_WIDTH + GRAPH_RANK_GAP) + GRAPH_NODE_WIDTH / 2;
      waypoint.y = sharedWaypointY(idealY, waypoint.rank, placement);
   }
}

function nodeVerticalBounds(nodes: GraphLayoutNode[]): { top: number; bottom: number } {
   let top = Infinity;
   let bottom = -Infinity;

   for (const node of nodes) {
      top = Math.min(top, node.y);
      bottom = Math.max(bottom, node.y + node.height);
   }

   return { top, bottom };
}

function createComponentRoutes(
   edges: DependencyEdge[],
   waypointsByEdge: Map<string, GraphWaypoint[]>,
   allNodes: Map<string, GraphLayoutNode>,
   top: number,
   bottom: number,
): GraphRoute[] {
   return [...edges].sort(compareEdges).map(edge => {
      const prerequisite = allNodes.get(edge.prerequisiteId)!;
      const dependent = allNodes.get(edge.dependentId)!;
      const waypoints = waypointsByEdge.get(edge.key)?.map(waypoint => ({ x: waypoint.x, y: waypoint.y })) ?? [];
      const skippedRanks = prerequisite.rank < dependent.rank && dependent.rank - prerequisite.rank > 1;
      const exterior = skippedRanks && !waypoints.length;

      return makeRoute(edge, prerequisite, dependent, {
         componentTop: top,
         componentBottom: bottom,
         exterior,
         waypoints,
      });
   });
}

/** Packs the complete route hull so exterior rails cannot overlap the next component. */
function packComponent(
   nodes: GraphLayoutNode[],
   waypoints: GraphWaypoint[],
   routes: GraphRoute[],
   groupIndex: number,
   accumulator: LayoutAccumulator,
): void {
   const nodeBounds = nodeVerticalBounds(nodes);
   let componentMin = nodeBounds.top;
   let componentMax = nodeBounds.bottom;

   for (const route of routes) {
      componentMin = Math.min(componentMin, route.bounds.y);
      componentMax = Math.max(componentMax, route.bounds.y + route.bounds.height);
   }

   const firstGroupPadding = groupIndex === 0 ? 24 : 0;
   const shift = accumulator.nextComponentY - componentMin - firstGroupPadding;

   for (const node of nodes) {
      node.y += shift;
   }

   for (const waypoint of waypoints) {
      waypoint.y += shift;
   }

   for (const route of routes) {
      for (const segment of route.segments) {
         segment.p0.y += shift;
         segment.p1.y += shift;
         segment.p2.y += shift;
         segment.p3.y += shift;
      }

      route.path = routePath(route.segments);
      route.bounds = routeBounds(route.segments);
   }

   accumulator.nextComponentY += componentMax - componentMin + GRAPH_COMPONENT_GAP;
}

function calculateLayoutBounds(
   nodes: Map<string, GraphLayoutNode>,
   routes: GraphRoute[],
) {
   let minX = 0;
   let minY = 0;
   let maxX = GRAPH_NODE_WIDTH;
   let maxY = GRAPH_NODE_HEIGHT;

   for (const node of nodes.values()) {
      minX = Math.min(minX, node.x);
      minY = Math.min(minY, node.y);
      maxX = Math.max(maxX, node.x + node.width);
      maxY = Math.max(maxY, node.y + node.height);
   }

   for (const route of routes) {
      minX = Math.min(minX, route.bounds.x);
      minY = Math.min(minY, route.bounds.y);
      maxX = Math.max(maxX, route.bounds.x + route.bounds.width);
      maxY = Math.max(maxY, route.bounds.y + route.bounds.height);
   }

   return {
      x: minX,
      y: minY,
      width: maxX - minX,
      height: maxY - minY,
   };
}

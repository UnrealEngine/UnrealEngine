// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import type { GetBatchResponse, GetLabelStateResponse, GetStepResponse } from "../../../backend/Api";
import { compareEdges, compareOrdinal, DependencyEdge, DependencyKind, dependencyKinds } from "./DependencyEdges";

export { dependencyKinds } from "./DependencyEdges";
export type { DependencyEdge, DependencyKind } from "./DependencyEdges";

export type DependencyGraphDiagnostic = {
   kind: "duplicate-step-id" | "missing-reference" | "cycle";
   message: string;
   ids: string[];
};

export type DependencyNode = {
   id: string;
   name: string;
   /** Referenced by a dependency or label, but not returned in the job response. */
   unavailable: boolean;
   step?: GetStepResponse;
   batch?: GetBatchResponse;
   /** 1-based position among nodes that share this name, when the name isn't unique. */
   sameNameOccurrence?: number;
   sameNameCount?: number;
};

export type GraphLabel = {
   index: number;
   name: string;
   /** Unqualified name, used for sorting. */
   sortName: string;
   category?: string;
   steps: string[];
   isDefault: boolean;
};

export type DependencyGraphModel = {
   nodes: ReadonlyMap<string, DependencyNode>;
   edges: readonly DependencyEdge[];
   incoming: ReadonlyMap<string, readonly DependencyEdge[]>;
   outgoing: ReadonlyMap<string, readonly DependencyEdge[]>;
   labels: readonly GraphLabel[];
   diagnostics: readonly DependencyGraphDiagnostic[];
   /**
    * Hash of node identities, edges and label membership. Equal keys mean the same structure;
    * step states may still differ, so use it to keep layout and scope stable across polls.
    */
   topologyKey: string;
};

export type DependencyChainDirection = "prerequisite" | "dependent" | "ambiguous";
export type DependencyEdgeDepth = { direction: DependencyChainDirection; depth: number };

/** The directed chain (all transitive prerequisites and dependents) of one node. */
export type DependencyEmphasis = {
   nodeIds: ReadonlySet<string>;
   edgeKeys: ReadonlySet<string>;
   edgeDepths: ReadonlyMap<string, DependencyEdgeDepth>;
};

export type DependencyGraphInput = {
   batches?: readonly GetBatchResponse[];
   labels?: readonly GetLabelStateResponse[];
   defaultLabel?: GetLabelStateResponse;
};

/** Natural ("Build 2" before "Build 10") ordering for names shown to users. */
export const naturalCollator = new Intl.Collator(undefined, { numeric: true });

export function compareNodesByName(first: DependencyNode, second: DependencyNode): number {
   return naturalCollator.compare(first.name, second.name) || compareOrdinal(first.id, second.id);
}

/**
 * Walks prerequisites and dependents independently. The edge set comes from the walk itself,
 * not from the resulting node set, so joins and bypasses outside the chain stay excluded.
 */
export function computeDependencyChain(
   model: Pick<DependencyGraphModel, "nodes" | "incoming" | "outgoing">,
   anchorId: string,
): DependencyEmphasis {
   const nodeIds = new Set<string>();
   const edgeKeys = new Set<string>();
   const edgeDepths = new Map<string, DependencyEdgeDepth>();
   if (!model.nodes.has(anchorId)) {
      return { nodeIds, edgeKeys, edgeDepths };
   }

   nodeIds.add(anchorId);
   const walk = (adjacency: ReadonlyMap<string, readonly DependencyEdge[]>, direction: "prerequisite" | "dependent") => {
      const distance = new Map<string, number>([[anchorId, 0]]);
      const queue = [anchorId];
      for (let head = 0; head < queue.length; head++) {
         const current = queue[head];
         const depth = distance.get(current)! + 1;
         for (const edge of adjacency.get(current) ?? []) {
            edgeKeys.add(edge.key);
            const existing = edgeDepths.get(edge.key);
            if (!existing || depth < existing.depth) {
               edgeDepths.set(edge.key, { direction, depth });
            } else if (depth === existing.depth && existing.direction !== direction) {
               edgeDepths.set(edge.key, { direction: "ambiguous", depth });
            }
            const next = direction === "dependent" ? edge.dependentId : edge.prerequisiteId;
            nodeIds.add(next);
            if (!distance.has(next)) {
               distance.set(next, depth);
               queue.push(next);
            }
         }
      }
   };
   walk(model.incoming, "prerequisite");
   walk(model.outgoing, "dependent");
   return { nodeIds, edgeKeys, edgeDepths };
}

function labelName(label: GetLabelStateResponse, index: number, isDefault: boolean): string {
   if (label.dashboardCategory && label.dashboardName) {
      return `${label.dashboardCategory}: ${label.dashboardName}`;
   }
   return labelSortName(label, index, isDefault);
}

function labelSortName(label: GetLabelStateResponse, index: number, isDefault: boolean): string {
   return label.dashboardName || (isDefault ? "Other steps" : `Unnamed label ${index + 1}`);
}

/** Label indexes match the job response order, with the default label last. */
function buildGraphLabels(labels: readonly GetLabelStateResponse[] = [], defaultLabel?: GetLabelStateResponse): GraphLabel[] {
   const all = defaultLabel ? [...labels, defaultLabel] : labels;
   return all.map((label, index) => {
      const isDefault = !!defaultLabel && index === labels.length;
      return {
         index,
         name: labelName(label, index, isDefault),
         sortName: labelSortName(label, index, isDefault),
         category: label.dashboardCategory,
         steps: [...(label.steps ?? [])],
         isDefault,
      };
   });
}

const labelCollator = new Intl.Collator(undefined, { numeric: true, sensitivity: "base" });

/** Returns a copy sorted by category, then name; label indexes are unchanged. */
export function sortGraphLabels(labels: readonly GraphLabel[]): GraphLabel[] {
   return [...labels].sort((first, second) =>
      labelCollator.compare((first.category ?? "").trim(), (second.category ?? "").trim())
      || labelCollator.compare(first.sortName.trim(), second.sortName.trim())
      || first.index - second.index);
}

// Duplicate IDs are malformed but possible. Choose the same record whatever the response order.
function compareDuplicateRecords(first: DependencyNode, second: DependencyNode): number {
   return compareOrdinal(first.batch?.id ?? "", second.batch?.id ?? "")
      || (first.step?.nodeIdx ?? Number.MAX_SAFE_INTEGER) - (second.step?.nodeIdx ?? Number.MAX_SAFE_INTEGER)
      || compareOrdinal(first.name, second.name);
}

export function buildDependencyGraph(input: DependencyGraphInput = {}): DependencyGraphModel {
   const diagnostics: DependencyGraphDiagnostic[] = [];
   const nodes = new Map<string, DependencyNode>();
   const locations = new Map<string, string[]>();

   for (const batch of input.batches ?? []) {
      for (const step of batch.steps ?? []) {
         const stepLocations = locations.get(step.id) ?? [];
         stepLocations.push(`${batch.id}/${step.nodeIdx}`);
         locations.set(step.id, stepLocations);
         const candidate: DependencyNode = { id: step.id, name: step.name || step.id, unavailable: false, step, batch };
         const current = nodes.get(step.id);
         if (!current || compareDuplicateRecords(candidate, current) < 0) {
            nodes.set(step.id, candidate);
         }
      }
   }
   for (const [id, stepLocations] of locations) {
      if (stepLocations.length > 1) {
         diagnostics.push({
            kind: "duplicate-step-id",
            message: `Step ${id} appears more than once; one record is shown.`,
            ids: [id, ...stepLocations],
         });
      }
   }

   const byName = new Map<string, DependencyNode[]>();
   for (const node of nodes.values()) {
      const named = byName.get(node.name);
      if (named) {
         named.push(node);
      } else {
         byName.set(node.name, [node]);
      }
   }
   for (const named of byName.values()) {
      if (named.length < 2) {
         continue;
      }
      named.sort(compareNodesByName).forEach((node, index) => {
         node.sameNameOccurrence = index + 1;
         node.sameNameCount = named.length;
      });
   }

   // Only the chosen record of a duplicated ID contributes edges.
   const edgesByPair = new Map<string, DependencyEdge>();
   const missing = new Set<string>();
   const addDependencies = (step: GetStepResponse, ids: readonly string[] | undefined, kind: DependencyKind) => {
      for (const prerequisiteId of ids ?? []) {
         // The server may report an order relation alongside a stricter input relation; keep the strictest.
         const pair = `${prerequisiteId}\u0000${step.id}`;
         const existing = edgesByPair.get(pair);
         if (!existing || dependencyKinds.indexOf(kind) < dependencyKinds.indexOf(existing.kind)) {
            edgesByPair.set(pair, { key: `${pair}\u0000${kind}`, prerequisiteId, dependentId: step.id, kind });
         }
         if (!nodes.has(prerequisiteId)) {
            missing.add(prerequisiteId);
         }
      }
   };
   for (const node of nodes.values()) {
      if (!node.step) {
         continue;
      }
      addDependencies(node.step, node.step.inputDependencies, "required-input");
      addDependencies(node.step, node.step.optionalInputDependencies, "optional-input");
      addDependencies(node.step, node.step.orderDependencies, "order");
   }

   const labels = buildGraphLabels(input.labels, input.defaultLabel);
   for (const label of labels) {
      for (const id of label.steps) {
         if (!nodes.has(id)) {
            missing.add(id);
         }
      }
   }
   for (const id of [...missing].sort(compareOrdinal)) {
      nodes.set(id, { id, name: id, unavailable: true });
      diagnostics.push({ kind: "missing-reference", message: `Step ${id} is referenced but wasn't returned by the server.`, ids: [id] });
   }

   const edges = [...edgesByPair.values()].sort(compareEdges);
   const incoming = new Map<string, DependencyEdge[]>();
   const outgoing = new Map<string, DependencyEdge[]>();
   for (const edge of edges) {
      append(incoming, edge.dependentId, edge);
      append(outgoing, edge.prerequisiteId, edge);
   }

   const cycleNodes = findCycleNodes(nodes, outgoing);
   if (cycleNodes.length) {
      diagnostics.push({
         kind: "cycle",
         message: `Dependency cycle involving ${cycleNodes.length} step${cycleNodes.length === 1 ? "" : "s"}.`,
         ids: cycleNodes,
      });
   }

   return { nodes, edges, incoming, outgoing, labels, diagnostics, topologyKey: hashTopology(nodes, edges, labels) };
}

function append<T>(map: Map<string, T[]>, key: string, value: T): void {
   const values = map.get(key);
   if (values) {
      values.push(value);
   } else {
      map.set(key, [value]);
   }
}

/** Iterative three-color DFS, so very deep graphs can't overflow the stack. */
function findCycleNodes(nodes: ReadonlyMap<string, DependencyNode>, outgoing: ReadonlyMap<string, readonly DependencyEdge[]>): string[] {
   const state = new Map<string, 1 | 2>();
   const cycles = new Set<string>();
   for (const start of [...nodes.keys()].sort(compareOrdinal)) {
      if (state.has(start)) {
         continue;
      }
      const path = [start];
      const pathIndex = new Map([[start, 0]]);
      const stack = [{ id: start, next: 0 }];
      state.set(start, 1);
      while (stack.length) {
         const frame = stack[stack.length - 1];
         const edges = outgoing.get(frame.id) ?? [];
         if (frame.next >= edges.length) {
            state.set(frame.id, 2);
            pathIndex.delete(frame.id);
            path.pop();
            stack.pop();
            continue;
         }
         const nextId = edges[frame.next++].dependentId;
         if (state.get(nextId) === 1) {
            const index = pathIndex.get(nextId);
            if (index !== undefined) {
               for (const id of path.slice(index)) {
                  cycles.add(id);
               }
            }
         } else if (!state.has(nextId)) {
            pathIndex.set(nextId, path.length);
            path.push(nextId);
            state.set(nextId, 1);
            stack.push({ id: nextId, next: 0 });
         }
      }
   }
   return [...cycles].sort(compareOrdinal);
}

/** cyrb53: a fast 53-bit hash. Collisions are negligible when comparing snapshots of one job. */
function hashTopology(nodes: ReadonlyMap<string, DependencyNode>, edges: readonly DependencyEdge[], labels: readonly GraphLabel[]): string {
   let h1 = 0xdeadbeef;
   let h2 = 0x41c6ce57;
   const mix = (code: number) => {
      h1 = Math.imul(h1 ^ code, 2654435761);
      h2 = Math.imul(h2 ^ code, 1597334677);
   };
   const add = (value: string) => {
      mix(value.length);
      for (let index = 0; index < value.length; index++) {
         mix(value.charCodeAt(index));
      }
   };

   for (const id of [...nodes.keys()].sort(compareOrdinal)) {
      const node = nodes.get(id)!;
      add(id);
      add(node.name);
      mix(node.unavailable ? 1 : 0);
   }
   for (const edge of edges) {
      add(edge.key);
   }
   for (const label of labels) {
      add(label.name);
      mix(label.steps.length);
      for (const id of label.steps) {
         add(id);
      }
   }

   h1 = Math.imul(h1 ^ (h1 >>> 16), 2246822507) ^ Math.imul(h2 ^ (h2 >>> 13), 3266489909);
   h2 = Math.imul(h2 ^ (h2 >>> 16), 2246822507) ^ Math.imul(h1 ^ (h1 >>> 13), 3266489909);
   return (4294967296 * (2097151 & h2) + (h1 >>> 0)).toString(36);
}

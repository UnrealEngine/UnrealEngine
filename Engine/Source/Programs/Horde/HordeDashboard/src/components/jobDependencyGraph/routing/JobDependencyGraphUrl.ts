// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import type { JobDependencyGraphSelection } from "../JobDependencyGraphTypes";

export const GRAPH_QUERY = "graph";
export const GRAPH_DEPENDENCIES = "dependencies";
export const GRAPH_NODE_QUERY = "graphNode";
export const GRAPH_LABEL_QUERY = "graphLabel";

/** Router state on the history entry pushed when the graph opens, so closing can go back instead of adding an entry. */
export const GRAPH_OPENED_STATE = "dependencyGraphOpened";

export function isGraphOpen(search: string): boolean {
   return new URLSearchParams(search).get(GRAPH_QUERY) === GRAPH_DEPENDENCIES;
}

/** Reads the selection from a query string. Invalid values are ignored. */
export function readGraphSelection(search: string): JobDependencyGraphSelection {
   const params = new URLSearchParams(search);
   const label = params.get(GRAPH_LABEL_QUERY);
   return {
      selectedNodeId: params.get(GRAPH_NODE_QUERY) || undefined,
      labelIndex: label !== null && /^\d{1,6}$/.test(label) ? Number(label) : undefined,
   };
}

/** Returns `search` with the graph parameters removed, or replaced by an open graph showing `selection`. */
export function withGraphParams(search: string, selection?: JobDependencyGraphSelection): string {
   const params = new URLSearchParams(search);
   params.delete(GRAPH_QUERY);
   params.delete(GRAPH_NODE_QUERY);
   params.delete(GRAPH_LABEL_QUERY);
   if (selection) {
      params.set(GRAPH_QUERY, GRAPH_DEPENDENCIES);
      if (selection.selectedNodeId) {
         params.set(GRAPH_NODE_QUERY, selection.selectedNodeId);
      }
      if (selection.labelIndex !== undefined) {
         params.set(GRAPH_LABEL_QUERY, String(selection.labelIndex));
      }
   }
   const query = params.toString();
   return query ? `?${query}` : "";
}

/**
 * Mirrors the selection into the address bar without a router navigation, so the job page under the modal doesn't
 * re-render on every click. The router's copy of the location goes stale, which is fine: the selection is only read
 * from the URL when the graph opens.
 */
export function mirrorGraphSelection(selection: JobDependencyGraphSelection): void {
   const { pathname, search, hash } = window.location;
   window.history.replaceState(window.history.state, "", `${pathname}${withGraphParams(search, selection)}${hash}`);
}

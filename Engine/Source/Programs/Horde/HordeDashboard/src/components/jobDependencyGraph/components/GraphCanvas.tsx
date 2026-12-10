// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { DefaultButton, MessageBar, MessageBarType, Spinner, SpinnerSize } from "@fluentui/react";
import React, { useCallback, useDeferredValue, useEffect, useLayoutEffect, useMemo, useRef, useState } from "react";
import { useElementSize } from "../hooks/useElementSize";
import { useGraphCamera } from "../hooks/useGraphCamera";
import type { DependencyGraphLayout, GraphLayoutNode } from "../layout/GraphLayoutTypes";
import { visibleGraphNodes, visibleWorldRect } from "../layout/GraphViewport";
import type { GraphPalette } from "../JobDependencyGraphStyles";
import { computeDependencyChain, DependencyGraphModel } from "../model/JobDependencyGraphModel";
import { JobDependencyGraphEdgesD3 } from "../rendering/JobDependencyGraphEdgesD3";
import type { EdgeEmphasisMode } from "../rendering/GraphEdgeStyle";
import { GraphNode, GraphNodePresentation } from "./GraphNode";

/** Rendered node DOM extends this far beyond the viewport, so short pans don't pop nodes in. */
const CULL_MARGIN_PX = 240;
const PAN_STEP_PX = 48;
const ARROW_KEYS = ["ArrowLeft", "ArrowRight", "ArrowUp", "ArrowDown"];
/** Shift+arrow pans the graph: the camera moves opposite to the content. */
const PAN_STEPS: Record<string, [number, number]> = {
   ArrowLeft: [PAN_STEP_PX, 0],
   ArrowRight: [-PAN_STEP_PX, 0],
   ArrowUp: [0, PAN_STEP_PX],
   ArrowDown: [0, -PAN_STEP_PX],
};
const REGION_LABEL = "Dependency graph. Arrow keys move between nodes and Enter selects. Plus and minus zoom, zero fits the graph, "
   + "Home centers the selected node, Shift with arrow keys pans.";

/** Asks the canvas to fit the graph, or to center a node, once the layout for the current scope is ready. */
export type GraphViewRequest = { id: number; kind: "fit" | "center" | "reveal"; nodeId?: string };

export type GraphCanvasProps = {
   /** Structure only; stable while the topology is unchanged. */
   topology: DependencyGraphModel;
   presentations: ReadonlyMap<string, GraphNodePresentation>;
   layout?: DependencyGraphLayout;
   layoutPending: boolean;
   layoutFailed: boolean;
   onRetryLayout: () => void;
   contextIds: ReadonlySet<string>;
   selectedId?: string;
   depthColors: boolean;
   viewRequest: GraphViewRequest;
   palette: GraphPalette;
   className: string;
   focusRingClassName: string;
   messageClassName: string;
   regionRef: React.MutableRefObject<HTMLDivElement | null>;
   onSelect: (id: string | undefined) => void;
   /** Overlay shown on top of the graph, e.g. an empty-state message. */
   message?: React.ReactNode;
};

export const GraphCanvas: React.FC<GraphCanvasProps> = props => {
   const {
      topology, presentations, layout, layoutPending, layoutFailed, onRetryLayout,
      contextIds, selectedId, depthColors, viewRequest, palette, regionRef, onSelect,
   } = props;
   const [setHost, viewport] = useElementSize<HTMLDivElement>();
   const setRegion = useCallback((element: HTMLDivElement | null) => {
      setHost(element);
      regionRef.current = element;
   }, [regionRef, setHost]);
   const deselect = useCallback(() => onSelect(undefined), [onSelect]);
   const camera = useGraphCamera(viewport, layout?.bounds, deselect);
   const { fit, centerOn, reveal } = camera;
   const fontVersion = useFontsLoadedVersion();

   const [hoveredId, setHoveredId] = useState<string>();
   const [focusedId, setFocusedId] = useState<string>();
   const [focusInside, setFocusInside] = useState(false);
   const pendingFocusRef = useRef<string>();

   // Apply each view request once, when the layout for the requested scope exists.
   const appliedRequestRef = useRef<number>();
   useEffect(() => {
      if (!layout?.nodes.size || layoutPending || !viewport.width || !viewport.height || appliedRequestRef.current === viewRequest.id) {
         return;
      }
      appliedRequestRef.current = viewRequest.id;
      const node = viewRequest.nodeId ? layout.nodes.get(viewRequest.nodeId) : undefined;
      if (node && viewRequest.kind === "center") {
         centerOn(node);
      } else if (node && viewRequest.kind === "reveal") {
         reveal(node);
      } else if (viewRequest.kind !== "reveal") {
         fit();
      }
   }, [centerOn, fit, layout, layoutPending, reveal, viewRequest, viewport.height, viewport.width]);

   const selectedNode = selectedId ? layout?.nodes.get(selectedId) : undefined;
   const focusedNode = focusedId ? layout?.nodes.get(focusedId) : undefined;

   // Hover is deferred: emphasizing a large chain is expensive, and a fast pointer sweep shouldn't wait for each one.
   const deferredHoveredId = useDeferredValue(hoveredId);
   const hoveredAnchor = deferredHoveredId && layout?.nodes.has(deferredHoveredId) ? deferredHoveredId : undefined;
   const anchorId = selectedNode?.id ?? hoveredAnchor ?? (focusInside ? focusedNode?.id : undefined);
   const emphasisMode: EdgeEmphasisMode = selectedNode ? "selected" : anchorId ? "hover" : "none";
   const chain = useMemo(() => anchorId ? computeDependencyChain(topology, anchorId) : undefined, [anchorId, topology]);
   const outlineNodes = useMemo(() => chain && layout
      ? [...chain.nodeIds].filter(id => id !== anchorId).map(id => layout.nodes.get(id)).filter((node): node is GraphLayoutNode => !!node)
      : undefined, [anchorId, chain, layout]);

   const visibleNodes = useMemo(() => {
      if (!layout) {
         return [];
      }
      const visible = visibleWorldRect(camera.camera, viewport);
      return visibleGraphNodes(layout, visible, CULL_MARGIN_PX / camera.camera.k, [selectedNode?.id, focusedNode?.id]);
   }, [camera.camera, focusedNode?.id, layout, selectedNode?.id, viewport]);
   const tabStopId = selectedNode?.id ?? focusedNode?.id ?? visibleNodes[0]?.id;

   // Arrow keys can move focus to a node that is only rendered after the camera reveals it.
   useLayoutEffect(() => {
      const id = pendingFocusRef.current;
      if (!id) {
         return;
      }
      const element = [...regionRef.current?.querySelectorAll<SVGGElement>("[data-dependency-node]") ?? []]
         .find(candidate => candidate.dataset.dependencyNode === id);
      if (element) {
         pendingFocusRef.current = undefined;
         element.focus({ preventScroll: true });
      }
   });

   const onKeyDown = (event: React.KeyboardEvent<HTMLDivElement>) => {
      if (event.ctrlKey || event.metaKey || event.altKey || (event.target as Element).closest("input, textarea")) {
         return;
      }
      const nodeId = nodeIdOf(event.target);
      const handled = () => event.preventDefault();

      if (event.key === "+" || event.key === "=") {
         handled();
         camera.zoomBy(1.2);
      } else if (event.key === "-") {
         handled();
         camera.zoomBy(1 / 1.2);
      } else if (event.key === "0") {
         handled();
         fit();
      } else if (event.key === "Home") {
         const target = selectedNode ?? (nodeId ? layout?.nodes.get(nodeId) : focusedNode);
         if (target) {
            handled();
            centerOn(target);
         }
      } else if ((event.key === "Enter" || event.key === " ") && nodeId) {
         handled();
         onSelect(nodeId);
      } else if (ARROW_KEYS.includes(event.key) && event.shiftKey) {
         handled();
         const [dx, dy] = PAN_STEPS[event.key];
         camera.panBy(dx, dy);
      } else if (ARROW_KEYS.includes(event.key) && layout) {
         const current = (nodeId ? layout.nodes.get(nodeId) : undefined) ?? focusedNode ?? selectedNode;
         const next = current ? nearestNode(layout, current, event.key) : visibleNodes[0];
         if (next) {
            handled();
            setFocusedId(next.id);
            pendingFocusRef.current = next.id;
            reveal(next, camera.camera.k);
         }
      }
   };

   return <div
      ref={setRegion}
      className={props.className}
      role="region"
      aria-label={REGION_LABEL}
      tabIndex={0}
      onKeyDown={onKeyDown}
      onFocus={event => {
         const id = nodeIdOf(event.target);
         if (id) {
            setFocusedId(id);
            setFocusInside(true);
         }
      }}
      onBlur={event => {
         if (!nodeIdOf(event.relatedTarget)) {
            setFocusInside(false);
         }
      }}
   >
      {layout && <JobDependencyGraphEdgesD3
         routes={layout.routes}
         bounds={layout.bounds}
         emphasisMode={emphasisMode}
         emphasisEdgeKeys={chain?.edgeKeys}
         emphasisEdgeDepths={depthColors ? chain?.edgeDepths : undefined}
         outlineNodes={outlineNodes}
         palette={palette}
         viewport={viewport}
         camera={camera.camera}
      />}
      <svg
         ref={camera.setSurface}
         width="100%"
         height="100%"
         style={{ position: "relative", display: "block", userSelect: "none", cursor: "grab", touchAction: "none" }}
         {...camera.pointerHandlers}
      >
         <g
            transform={`translate(${camera.camera.x} ${camera.camera.y}) scale(${camera.camera.k})`}
            onClick={event => {
               const id = nodeIdOf(event.target);
               if (id && !camera.isDragClick()) {
                  onSelect(id);
               }
            }}
            onPointerOver={event => setHoveredId(nodeIdOf(event.target))}
            onPointerOut={event => {
               if (!nodeIdOf(event.relatedTarget)) {
                  setHoveredId(undefined);
               }
            }}
         >
            {visibleNodes.map(node => {
               const presentation = presentations.get(node.id);
               return presentation && <GraphNode
                  key={node.id}
                  node={node}
                  {...presentation}
                  selected={node.id === selectedNode?.id}
                  hovered={node.id === hoveredId}
                  tabStop={node.id === tabStopId}
                  context={contextIds.has(node.id)}
                  showName={camera.namesVisible || node.id === focusedNode?.id}
                  fontVersion={fontVersion}
                  palette={palette}
                  focusRingClassName={props.focusRingClassName}
               />;
            })}
         </g>
      </svg>
      {(props.message || layoutFailed || (!layout && layoutPending)) && <div className={props.messageClassName}>
         {layoutFailed
            ? <MessageBar messageBarType={MessageBarType.error} actions={<DefaultButton text="Retry" onClick={onRetryLayout} />}>
               The dependency graph couldn't be laid out.
            </MessageBar>
            : props.message ?? <Spinner size={SpinnerSize.small} label="Laying out the graph…" labelPosition="right" />}
      </div>}
   </div>;
};

function nodeIdOf(target: EventTarget | null): string | undefined {
   return target instanceof Element ? target.closest<SVGGElement>("[data-dependency-node]")?.dataset.dependencyNode : undefined;
}

/** The closest node in the direction of an arrow key, by Manhattan distance. */
function nearestNode(layout: DependencyGraphLayout, from: GraphLayoutNode, key: string): GraphLayoutNode | undefined {
   let best: GraphLayoutNode | undefined;
   let bestDistance = Infinity;
   for (const node of layout.nodes.values()) {
      const dx = node.x - from.x;
      const dy = node.y - from.y;
      const inDirection = key === "ArrowLeft" ? dx < 0 : key === "ArrowRight" ? dx > 0 : key === "ArrowUp" ? dy < 0 : dy > 0;
      const distance = Math.abs(dx) + Math.abs(dy);
      if (node !== from && inDirection && distance < bestDistance) {
         best = node;
         bestDistance = distance;
      }
   }
   return best;
}

/** Changes once web fonts finish loading, so node names can be re-measured with the real font. */
function useFontsLoadedVersion(): number {
   const [version, setVersion] = useState(0);
   useEffect(() => {
      let active = true;
      document.fonts?.ready.then(() => {
         if (active) {
            setVersion(value => value + 1);
         }
      });
      return () => { active = false; };
   }, []);
   return version;
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { DefaultButton, IButton, IconButton, MessageBar, MessageBarType } from "@fluentui/react";
import React, { useLayoutEffect, useMemo, useRef, useState } from "react";
import { GraphCanvas, GraphViewRequest } from "./components/GraphCanvas";
import { GraphInspector } from "./components/GraphInspector";
import { GraphLegend } from "./components/GraphLegend";
import type { GraphNodePresentation } from "./components/GraphNode";
import { GraphToolbar } from "./components/GraphToolbar";
import { useFocusFallback } from "./hooks/useFocusFallback";
import { useStableCallback } from "./hooks/useStableCallback";
import type { LayoutGraph } from "./layout/GraphLayoutTypes";
import { useGraphLayout } from "./layout/useGraphLayout";
import { getGraphStyles } from "./JobDependencyGraphStyles";
import type { JobDependencyGraphData, JobDependencyGraphNavigation, JobDependencyGraphSelection } from "./JobDependencyGraphTypes";
import { buildGraphScope, GraphScope, restrictScopeToChain } from "./model/GraphScope";
import { buildDependencyGraph, DependencyGraphDiagnostic, DependencyGraphModel } from "./model/JobDependencyGraphModel";
import { statusColor, statusText } from "./presentation/GraphStatus";

export type JobDependencyGraphWorkspaceProps = {
   data: JobDependencyGraphData;
   navigation?: JobDependencyGraphNavigation;
   selection: JobDependencyGraphSelection;
   onSelectionChange: (selection: JobDependencyGraphSelection) => void;
};

/** Toolbar, graph and node inspector for one job. Selection and label are controlled by the host. */
export const JobDependencyGraphWorkspace: React.FC<JobDependencyGraphWorkspaceProps> = props => {
   const { data, navigation, selection, onSelectionChange } = props;
   const { classes, palette } = getGraphStyles();
   const model = useMemo(() => buildDependencyGraph(data), [data]);
   const topology = useTopology(model);

   const [chainAnchorId, setChainAnchorId] = useState<string>();
   const [depthColors, setDepthColors] = useState(false);
   const [detailsVisible, setDetailsVisible] = useState(true);
   const [layoutRetry, setLayoutRetry] = useState(0);
   // A deep-linked node is centered once its layout exists; otherwise the graph is fitted.
   const [viewRequest, setViewRequest] = useState<GraphViewRequest>(() => selection.selectedNodeId
      ? { id: 0, kind: "center", nodeId: selection.selectedNodeId }
      : { id: 0, kind: "fit" });
   const requestView = (kind: GraphViewRequest["kind"], nodeId?: string) => {
      setViewRequest(previous => ({ id: previous.id + 1, kind, nodeId }));
   };

   // Scope and layout depend only on structure, so status-only polls reuse them.
   const baseScope = useMemo(() => buildGraphScope(topology, selection.labelIndex), [selection.labelIndex, topology]);
   const baseNodeIds = useMemo(() => new Set(baseScope.nodeIds), [baseScope]);
   const chainAnchor = chainAnchorId && baseNodeIds.has(chainAnchorId) ? chainAnchorId : undefined;
   const scope = useMemo(
      () => chainAnchor ? restrictScopeToChain(baseScope, topology, chainAnchor) : baseScope,
      [baseScope, chainAnchor, topology]);
   const scopeNodeIds = useMemo(() => new Set(scope.nodeIds), [scope]);
   const contextIds = useMemo(() => new Set(scope.contextIds), [scope]);
   const layoutGraph = useMemo<LayoutGraph>(() => ({
      nodes: new Map(scope.nodeIds.map(id => [id, { name: topology.nodes.get(id)!.name }])),
      edges: scope.edges,
   }), [scope, topology]);
   const { layout, pending: layoutPending, failed: layoutFailed } = useGraphLayout(layoutGraph, layoutRetry);
   const presentations = useMemo(() => nodePresentations(model), [model]);

   const selectedId = selection.selectedNodeId;
   const selectedNode = selectedId ? model.nodes.get(selectedId) : undefined;

   const workspaceRef = useRef<HTMLDivElement>(null);
   const regionRef = useRef<HTMLDivElement | null>(null);
   const headingRef = useRef<HTMLHeadingElement>(null);
   const showDetailsRef = useRef<IButton>(null);
   const pendingFocusRef = useRef<"heading" | "show-details">();
   useFocusFallback(workspaceRef, regionRef);
   useLayoutEffect(() => {
      const pending = pendingFocusRef.current;
      if (pending === "heading" && headingRef.current) {
         headingRef.current.focus({ preventScroll: true });
      } else if (pending === "show-details" && showDetailsRef.current) {
         showDetailsRef.current.focus();
      } else {
         return;
      }
      pendingFocusRef.current = undefined;
   });

   /** Selects a node, widening the scope (chain, then label) if it isn't currently shown. */
   const select = useStableCallback((id: string | undefined, options: { reveal?: boolean; focusDetails?: boolean } = {}) => {
      if (!id || scopeNodeIds.has(id)) {
         onSelectionChange({ ...selection, selectedNodeId: id });
         if (id && options.reveal) {
            requestView("reveal", id);
         }
      } else {
         setChainAnchorId(undefined);
         onSelectionChange({ selectedNodeId: id, labelIndex: baseNodeIds.has(id) ? selection.labelIndex : undefined });
         requestView("center", id);
      }
      if (id && options.focusDetails) {
         setDetailsVisible(true);
         pendingFocusRef.current = "heading";
      }
   });
   const selectFromCanvas = useStableCallback((id: string | undefined) => select(id));
   const findNode = useStableCallback((id: string) => select(id, { reveal: true }));
   const selectFromInspector = useStableCallback((id: string) => select(id, { reveal: true, focusDetails: true }));

   const changeLabel = useStableCallback((labelIndex: number | undefined) => {
      const keepSelection = !!selectedId && buildGraphScope(topology, labelIndex).nodeIds.includes(selectedId);
      setChainAnchorId(undefined);
      onSelectionChange({ labelIndex, selectedNodeId: keepSelection ? selectedId : undefined });
      requestView("fit");
   });
   const focusChain = useStableCallback(() => {
      setChainAnchorId(selectedId);
      requestView("fit");
   });
   const resetChain = useStableCallback(() => {
      setChainAnchorId(undefined);
      requestView("fit");
   });
   const hideDetails = useStableCallback(() => {
      setDetailsVisible(false);
      pendingFocusRef.current = "show-details";
   });
   const showDetails = useStableCallback(() => {
      setDetailsVisible(true);
      pendingFocusRef.current = "heading";
   });
   const retryLayout = useStableCallback(() => setLayoutRetry(value => value + 1));

   // "No steps" comes first: it is also what a job shows before its first response has been processed.
   const showAllLabels = <DefaultButton text="Show all labels" onClick={() => changeLabel(undefined)} />;
   const emptyMessage = !model.nodes.size
      ? <MessageBar>This job has no steps yet.</MessageBar>
      : scope.invalidLabel
         ? <MessageBar messageBarType={MessageBarType.warning} actions={showAllLabels}>
            This job doesn't have the requested label.
         </MessageBar>
         : scope.label && !scope.memberIds.length
            ? <MessageBar actions={showAllLabels}>No steps in this job belong to this label.</MessageBar>
            : undefined;
   const chainAnchorName = chainAnchor ? topology.nodes.get(chainAnchor)?.name : undefined;

   return <div ref={workspaceRef} className={classes.workspace}>
      <GraphToolbar
         labels={topology.labels}
         labelIndex={selection.labelIndex}
         onLabelChange={changeLabel}
         searchModel={topology}
         scopeNodeIds={scopeNodeIds}
         selectedId={selectedNode?.id}
         onFindNode={findNode}
         depthColors={depthColors}
         onDepthColorsChange={setDepthColors}
         canFocusChain={!!selectedNode && baseNodeIds.has(selectedNode.id)}
         chainFocused={!!chainAnchor}
         onFocusChain={focusChain}
         onResetChain={resetChain}
      />
      <div className={classes.summary} aria-live="polite">
         {describeScope(baseScope, scope, chainAnchorName, layoutPending && !!layout)}
      </div>
      {data.error && <MessageBar messageBarType={MessageBarType.error}>
         Live updates stopped: {data.error}. Showing the last loaded data.
      </MessageBar>}
      {model.diagnostics.length > 0 && <MessageBar messageBarType={MessageBarType.warning}>
         {describeDiagnostics(model.diagnostics)}
      </MessageBar>}
      {selectedId && !selectedNode && model.nodes.size > 0 && <MessageBar
         onDismiss={() => select(undefined)}
         dismissButtonAriaLabel="Clear selection"
      >
         Step {selectedId} isn't in the latest job data.
      </MessageBar>}

      <div className={classes.body}>
         <GraphCanvas
            topology={topology}
            presentations={presentations}
            layout={layout}
            layoutPending={layoutPending}
            layoutFailed={layoutFailed}
            onRetryLayout={retryLayout}
            contextIds={contextIds}
            selectedId={selectedNode?.id}
            depthColors={depthColors}
            viewRequest={viewRequest}
            palette={palette}
            className={classes.canvas}
            focusRingClassName={classes.focusRing}
            messageClassName={classes.canvasMessage}
            regionRef={regionRef}
            onSelect={selectFromCanvas}
            message={emptyMessage}
         />
         {selectedNode && (detailsVisible
            ? <GraphInspector
               model={model}
               node={selectedNode}
               aggregates={data.aggregates}
               jobCancellation={data.jobCancellation}
               navigation={navigation}
               headingRef={headingRef}
               onSelectNode={selectFromInspector}
               onCollapse={hideDetails}
            />
            : <div className={classes.inspectorRail}>
               <IconButton
                  componentRef={showDetailsRef}
                  iconProps={{ iconName: "ChevronLeft" }}
                  ariaLabel="Show node details"
                  title="Show node details"
                  onClick={showDetails}
               />
            </div>)}
      </div>
      <div role="status" aria-live="polite" className={classes.screenReaderOnly}>
         {selectedNode ? `Selected ${selectedNode.name}, ${statusText(selectedNode)}` : ""}
      </div>
      <GraphLegend depthColors={depthColors} />
   </div>;
};

/**
 * The model last seen for the current topology. Structure-only work keys on it, so polls that only change step
 * states don't rebuild scopes, layouts or chains. (Adjusting state during render is React's documented pattern for
 * deriving state from changed props.)
 */
function useTopology(model: DependencyGraphModel): DependencyGraphModel {
   const [topology, setTopology] = useState(model);
   if (topology.topologyKey !== model.topologyKey) {
      setTopology(model);
      return model;
   }
   return topology;
}

function nodePresentations(model: DependencyGraphModel): Map<string, GraphNodePresentation> {
   const presentations = new Map<string, GraphNodePresentation>();
   for (const node of model.nodes.values()) {
      presentations.set(node.id, {
         name: node.name,
         nameSuffix: node.sameNameCount ? ` · ${node.id.slice(0, 8)} · ${node.sameNameOccurrence}/${node.sameNameCount}` : "",
         statusColor: statusColor(node),
         statusLabel: statusText(node),
      });
   }
   return presentations;
}

function describeScope(baseScope: GraphScope, scope: GraphScope, chainAnchorName: string | undefined, updating: boolean): string {
   if (baseScope.invalidLabel) {
      return "";
   }
   const plural = (count: number, noun: string) => `${count.toLocaleString()} ${noun}${count === 1 ? "" : "s"}`;
   const nodes = plural(baseScope.nodeIds.length, "node");
   const description = chainAnchorName
      ? `Chain of ${chainAnchorName} · ${scope.nodeIds.length.toLocaleString()} of ${nodes}`
      : `${baseScope.label?.name ?? "All job labels"} · ${nodes} · ${plural(baseScope.edges.length, "link")}`;
   return updating ? `${description} · updating layout…` : description;
}

function describeDiagnostics(diagnostics: readonly DependencyGraphDiagnostic[]): string {
   const count = (kind: DependencyGraphDiagnostic["kind"]) => diagnostics.filter(diagnostic => diagnostic.kind === kind).length;
   const missing = count("missing-reference");
   const duplicates = count("duplicate-step-id");
   const missingText = missing === 1
      ? "1 referenced step wasn't returned by the server; it is shown in grey."
      : `${missing} referenced steps weren't returned by the server; they are shown in grey.`;
   const duplicateText = duplicates === 1
      ? "1 step ID appears more than once; one record of it is shown."
      : `${duplicates} step IDs appear more than once; one record of each is shown.`;
   return [
      missing ? missingText : "",
      duplicates ? duplicateText : "",
      ...diagnostics.filter(diagnostic => diagnostic.kind === "cycle").map(diagnostic => diagnostic.message),
   ].filter(Boolean).join(" ");
}

// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { Checkbox, ComboBox, DefaultButton, IComboBox, IComboBoxOption, Stack, VirtualizedComboBox } from "@fluentui/react";
import React, { useMemo, useRef, useState } from "react";
import { getGraphStyles } from "../JobDependencyGraphStyles";
import { DependencyGraphModel, GraphLabel, sortGraphLabels } from "../model/JobDependencyGraphModel";
import { GraphSearchResult, searchDependencyNodes } from "../model/GraphScope";
import { GraphStatusIcon } from "../presentation/GraphStatus";
import { EDGE_DEPTH_COLOR_COUNT } from "../rendering/GraphEdgeStyle";

const ALL_LABELS = "all";
const DEPTH_COLORS_TITLE = "Color the hovered or selected chain by distance from its node. "
   + `Distances beyond ${EDGE_DEPTH_COLOR_COUNT} share the last color.`;
const FIELD_STYLES = { root: { width: 280 } };

export type GraphToolbarProps = {
   labels: readonly GraphLabel[];
   labelIndex?: number;
   onLabelChange: (index: number | undefined) => void;
   /** Searched across the whole job; results outside the current scope widen it when chosen. */
   searchModel: DependencyGraphModel;
   scopeNodeIds: ReadonlySet<string>;
   selectedId?: string;
   onFindNode: (id: string) => void;
   depthColors: boolean;
   onDepthColorsChange: (enabled: boolean) => void;
   canFocusChain: boolean;
   chainFocused: boolean;
   onFocusChain: () => void;
   onResetChain: () => void;
};

export const GraphToolbar = React.memo(function GraphToolbar(props: GraphToolbarProps) {
   const { classes } = getGraphStyles();
   const labelOptions = useMemo<IComboBoxOption[]>(() => [
      { key: ALL_LABELS, text: "All job labels" },
      ...sortGraphLabels(props.labels).map(label => ({ key: String(label.index), text: label.name })),
   ], [props.labels]);

   return <Stack horizontal wrap verticalAlign="center" tokens={{ childrenGap: 8 }} className={classes.toolbar}>
      <ComboBox
         ariaLabel="Label"
         options={labelOptions}
         selectedKey={props.labelIndex === undefined ? ALL_LABELS : String(props.labelIndex)}
         autoComplete="on"
         useComboBoxAsMenuWidth
         onChange={(_, option) => option && props.onLabelChange(option.key === ALL_LABELS ? undefined : Number(option.key))}
         styles={FIELD_STYLES}
      />
      <NodeSearch model={props.searchModel} scopeNodeIds={props.scopeNodeIds} selectedId={props.selectedId} onFind={props.onFindNode} />
      <Checkbox
         label="Color chain by depth"
         title={DEPTH_COLORS_TITLE}
         checked={props.depthColors}
         onChange={(_, checked) => props.onDepthColorsChange(!!checked)}
      />
      <DefaultButton
         text="Focus selected chain"
         iconProps={{ iconName: "Focus" }}
         title="Show only the selected node's prerequisites and dependents."
         disabled={!props.canFocusChain || props.chainFocused}
         onClick={props.onFocusChain}
      />
      <DefaultButton
         text="Reset chain filter"
         iconProps={{ iconName: "ClearFilter" }}
         disabled={!props.chainFocused}
         onClick={props.onResetChain}
      />
   </Stack>;
});

type NodeSearchProps = {
   model: DependencyGraphModel;
   scopeNodeIds: ReadonlySet<string>;
   selectedId?: string;
   onFind: (id: string) => void;
};

const NodeSearch: React.FC<NodeSearchProps> = ({ model, scopeNodeIds, selectedId, onFind }) => {
   const comboBoxRef = useRef<IComboBox>(null);
   const [query, setQuery] = useState("");
   const options = useMemo<IComboBoxOption[]>(() => searchDependencyNodes(model, query, scopeNodeIds)
      .map(result => ({ key: result.node.id, text: result.node.name, data: result })), [model, query, scopeNodeIds]);

   return <VirtualizedComboBox
      componentRef={comboBoxRef}
      ariaLabel="Find node"
      placeholder="Find node by name or step ID"
      allowFreeform
      autoComplete="off"
      useComboBoxAsMenuWidth
      options={options}
      selectedKey={selectedId ?? null}
      onInputValueChange={text => {
         setQuery(text);
         comboBoxRef.current?.focus(true);
      }}
      onChange={(event, option) => {
         setQuery("");
         // Enter on typed text picks the best match; leaving the field with typed text doesn't select anything.
         const id = option?.key ?? (event.type === "keydown" ? options[0]?.key : undefined);
         if (id !== undefined) {
            onFind(String(id));
         }
      }}
      onMenuDismissed={() => setQuery("")}
      onRenderOption={option => <SearchOption result={option?.data as GraphSearchResult | undefined} />}
      styles={FIELD_STYLES}
   />;
};

const SearchOption: React.FC<{ result?: GraphSearchResult }> = ({ result }) => {
   const { classes } = getGraphStyles();
   if (!result) {
      return null;
   }
   return <span className={classes.searchOption}>
      <GraphStatusIcon node={result.node} />
      <span>{result.node.name}</span>
      <span className={classes.searchOptionDetail}>{result.node.id}{result.outsideScope ? " · outside the current view" : ""}</span>
   </span>;
};

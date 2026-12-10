// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import React, { useMemo } from "react";
import type { GraphLayoutNode } from "../layout/GraphLayoutTypes";
import type { GraphPalette } from "../JobDependencyGraphStyles";
import { GRAPH_FONT_FAMILY, GRAPH_NAME_SIZE, GRAPH_NAME_WEIGHT, measureGraphText, truncateGraphText } from "../presentation/GraphText";

const STATUS_X = 6;
const STATUS_SIZE = 13;
const TEXT_X = 25;
const TEXT_WIDTH = 174;
const TEXT_BASELINE = 20;

/** Per-node values derived from the latest job response. */
export type GraphNodePresentation = {
   name: string;
   /** Disambiguates steps that share a name, e.g. " · 1a2b · 2/3". */
   nameSuffix: string;
   statusColor: string;
   statusLabel: string;
};

export type GraphNodeProps = GraphNodePresentation & {
   node: GraphLayoutNode;
   selected: boolean;
   hovered: boolean;
   /** The roving tab stop of the graph. */
   tabStop: boolean;
   /** Upstream prerequisite of the selected label rather than a member of it. */
   context: boolean;
   showName: boolean;
   fontVersion: number;
   palette: GraphPalette;
   focusRingClassName: string;
};

/** One node. Pointer, focus and keyboard events are handled by the canvas through `data-dependency-node`. */
export const GraphNode = React.memo(function GraphNode(props: GraphNodeProps) {
   const {
      node, name, nameSuffix, statusColor, statusLabel, selected, hovered,
      tabStop, context, showName, fontVersion, palette, focusRingClassName,
   } = props;

   const visibleName = useMemo(() => {
      if (!showName) {
         return "";
      }
      const suffixWidth = nameSuffix ? measureGraphText(nameSuffix) + 4 : 0;
      return `${truncateGraphText(name, Math.max(24, TEXT_WIDTH - suffixWidth), fontVersion)}${nameSuffix}`;
   }, [fontVersion, name, nameSuffix, showName]);

   return <g
      data-dependency-node={node.id}
      role="button"
      aria-pressed={selected}
      aria-label={`${name}${nameSuffix}, ${statusLabel}${context ? ", upstream context" : ""}`}
      tabIndex={tabStop ? 0 : -1}
      style={{ cursor: "pointer", outline: "none" }}
   >
      <title>{name}</title>
      <rect
         x={node.x}
         y={node.y}
         width={node.width}
         height={node.height}
         rx={5}
         fill={selected ? `color-mix(in srgb, ${palette.accent} 12.5%, ${palette.background})` : palette.background}
         stroke={selected || hovered ? palette.accent : palette.border}
         strokeWidth={selected ? 3 : hovered ? 2 : 1}
         strokeDasharray={context ? "3 2" : undefined}
         vectorEffect="non-scaling-stroke"
      />
      <rect
         className={focusRingClassName}
         x={node.x - 4}
         y={node.y - 4}
         width={node.width + 8}
         height={node.height + 8}
         rx={7}
         fill="none"
         stroke={palette.text}
         strokeWidth={2}
         vectorEffect="non-scaling-stroke"
      />
      <rect
         x={node.x + STATUS_X}
         y={node.y + (node.height - STATUS_SIZE) / 2}
         width={STATUS_SIZE}
         height={STATUS_SIZE}
         fill={statusColor}
      />
      {showName && <text
         x={node.x + TEXT_X}
         y={node.y + TEXT_BASELINE}
         fill={palette.text}
         fontFamily={GRAPH_FONT_FAMILY}
         fontSize={GRAPH_NAME_SIZE}
         fontWeight={GRAPH_NAME_WEIGHT}
      >
         {visibleName}
      </text>}
   </g>;
});

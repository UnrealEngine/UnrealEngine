// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import React from "react";
import { getGraphStyles } from "../JobDependencyGraphStyles";
import { dashForKind } from "../rendering/GraphEdgeStyle";
import type { DependencyKind } from "../model/DependencyEdges";

const EDGE_KINDS: Array<[DependencyKind, string]> = [
   ["required-input", "Required input"],
   ["optional-input", "Optional input"],
   ["order", "Order only"],
];

export const GraphLegend = React.memo(function GraphLegend({ depthColors }: { depthColors: boolean }) {
   const { classes, palette } = getGraphStyles();
   return <div className={classes.legend}>
      {depthColors && <span className={classes.legendItem}>
         Distance from node:
         {palette.depthColors.map((color, index) => <span key={color} className={classes.legendItem}>
            <span
               aria-hidden="true"
               style={{ display: "inline-block", width: 14, height: 3, background: color, border: `1px solid ${palette.casing}` }}
            />
            {index === palette.depthColors.length - 1 ? `${index + 1}+` : index + 1}
         </span>)}
      </span>}
      {EDGE_KINDS.map(([kind, label]) => <span key={kind} className={classes.legendItem}>
         <svg width={30} height={4} aria-hidden="true">
            <line
               x1={0}
               y1={2}
               x2={30}
               y2={2}
               stroke="currentColor"
               strokeWidth={2}
               strokeDasharray={dashForKind[kind].join(" ") || undefined}
            />
         </svg>
         {label}
      </span>)}
      <span>Edges run from prerequisites (left) to dependents (right).</span>
   </div>;
});

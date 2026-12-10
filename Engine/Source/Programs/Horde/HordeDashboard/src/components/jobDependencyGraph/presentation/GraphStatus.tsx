// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { FontIcon } from "@fluentui/react";
import React from "react";
import { JobStepOutcome, JobStepState } from "../../../backend/Api";
import { getStepStatusColor } from "../../../styles/colors";
import { StepStatusIcon } from "../../StatusIcon";
import type { DependencyNode } from "../model/JobDependencyGraphModel";

const UNAVAILABLE_COLOR = "#888888";

export function statusText(node: DependencyNode): string {
   const step = node.step;
   if (!step) {
      return "Not returned by the server";
   }

   const parts: string[] = [step.state];
   if (step.state === JobStepState.Completed && step.outcome === JobStepOutcome.Unspecified) {
      parts.push("No outcome");
   } else if (step.outcome !== JobStepOutcome.Unspecified) {
      parts.push(step.outcome);
   }
   if (step.abortRequested) {
      parts.push("Cancel requested");
   }
   return parts.join(" · ");
}

export function statusColor(node: DependencyNode): string {
   return node.step ? getStepStatusColor(node.step.state, node.step.outcome) : UNAVAILABLE_COLOR;
}

/** The dashboard's standard step status icon, with a grey square for steps the server didn't return. */
export const GraphStatusIcon: React.FC<{ node: DependencyNode }> = ({ node }) => node.step
   ? <StepStatusIcon step={node.step} style={{ fontSize: 13, paddingTop: 0, paddingRight: 0 }} />
   : <FontIcon iconName="Square" style={{ color: UNAVAILABLE_COLOR, fontSize: 13 }} />;

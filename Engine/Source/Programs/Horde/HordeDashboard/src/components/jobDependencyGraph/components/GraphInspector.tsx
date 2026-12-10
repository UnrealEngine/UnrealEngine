// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { IconButton } from "@fluentui/react";
import React, { useId, useMemo } from "react";
import { Link } from "react-router-dom";
import type {
   GraphAggregates,
   JobCancellation,
   JobDependencyGraphNavigation,
   JobDependencyGraphNavigationTarget,
} from "../JobDependencyGraphTypes";
import { getGraphStyles } from "../JobDependencyGraphStyles";
import { DependencyEvidence, explainStepExecution } from "../model/GraphExecution";
import {
   compareNodesByName,
   DependencyEdge,
   DependencyGraphModel,
   DependencyKind,
   dependencyKinds,
   DependencyNode,
   naturalCollator,
} from "../model/JobDependencyGraphModel";
import { GraphStatusIcon, statusText } from "../presentation/GraphStatus";

const KIND_HEADINGS: Record<DependencyKind, string> = {
   "required-input": "Required",
   "optional-input": "Optional",
   order: "Order only",
};

export type GraphInspectorProps = {
   /** The latest model, for current step states. */
   model: DependencyGraphModel;
   node: DependencyNode;
   aggregates: GraphAggregates;
   jobCancellation?: JobCancellation;
   navigation?: JobDependencyGraphNavigation;
   headingRef: React.RefObject<HTMLHeadingElement>;
   onSelectNode: (id: string) => void;
   onCollapse: () => void;
};

/** Details of the selected node. Relationships cover the whole job, not just the current scope. */
export const GraphInspector = React.memo(function GraphInspector(props: GraphInspectorProps) {
   const { model, node, aggregates, jobCancellation, navigation, onSelectNode } = props;
   const { classes } = getGraphStyles();
   const headingId = useId();
   const explanation = useMemo(() => explainStepExecution(model, node.id, jobCancellation), [jobCancellation, model, node.id]);
   const evidence = useMemo(() => new Map(explanation.prerequisites.map(item => [item.edgeKey, item])), [explanation]);
   const labelGroups = useMemo(() => groupLabels(model, node.id), [model, node.id]);
   const incoming = model.incoming.get(node.id) ?? [];
   const outgoing = model.outgoing.get(node.id) ?? [];

   return <section className={classes.inspector} aria-labelledby={headingId}>
      <div className={classes.inspectorHeader}>
         <h3 id={headingId} ref={props.headingRef} tabIndex={-1} className={classes.inspectorHeading}>
            <GraphStatusIcon node={node} />
            <span>{node.name}</span>
         </h3>
         <IconButton
            iconProps={{ iconName: "ChevronRight" }}
            ariaLabel="Hide node details"
            title="Hide node details"
            onClick={props.onCollapse}
         />
      </div>
      <div className={classes.inspectorBody}>
         <p className={classes.paragraph}>{explanation.summary}</p>
         {[...explanation.notes, ...explanation.batch].map(note => <p key={note} className={classes.paragraph}>{note}</p>)}

         <dl className={classes.metadata}>
            <dt>Status</dt>
            <dd className={classes.metadataValue}>{statusText(node)}</dd>
            <dt>Step</dt>
            <dd className={classes.metadataValue}>
               <MaybeLink target={node.step ? navigation?.stepLink?.(node.id) : undefined} text={node.id} />
            </dd>
            {node.batch && <>
               <dt>Batch</dt>
               <dd className={classes.metadataValue}>
                  <MaybeLink target={navigation?.batchLink?.(node.batch.id)} text={node.batch.id} />
               </dd>
            </>}
            {node.batch?.agentId && <>
               <dt>Agent</dt>
               <dd className={classes.metadataValue}>
                  <MaybeLink target={navigation?.agentLink?.(node.batch.agentId)} text={node.batch.agentId} />
               </dd>
            </>}
         </dl>

         <Section title="Prerequisites" count={incoming.length}>
            <Relationships
               model={model}
               edges={incoming}
               relatedId={edge => edge.prerequisiteId}
               evidence={evidence}
               onSelectNode={onSelectNode}
               empty="No prerequisites."
            />
         </Section>
         <Section title="Dependents" count={outgoing.length}>
            <Relationships
               model={model}
               edges={outgoing}
               relatedId={edge => edge.dependentId}
               onSelectNode={onSelectNode}
               empty="Nothing depends on this step."
            />
         </Section>
         <Section title="Labels" count={labelGroups.reduce((total, group) => total + group.names.length, 0)}>
            {labelGroups.length
               ? labelGroups.map(group => <React.Fragment key={group.category}>
                  <h4 className={classes.groupHeading}>{group.category}</h4>
                  <ul className={classes.bulletList}>{group.names.map((name, index) => <li key={`${name}-${index}`}>{name}</li>)}</ul>
               </React.Fragment>)
               : <p className={classes.paragraph}>Not part of any label.</p>}
         </Section>
         <Section title="Aggregates" count={aggregates.status === "loaded" ? aggregateNames(aggregates, node).length : undefined}>
            <Aggregates aggregates={aggregates} node={node} />
         </Section>
      </div>
   </section>;
});

const Section: React.FC<{ title: string; count?: number; children: React.ReactNode }> = ({ title, count, children }) => {
   const { classes } = getGraphStyles();
   // Native disclosure: uncontrolled, so open sections stay open while moving between nodes.
   return <details className={classes.section}>
      <summary>{title}{count === undefined ? "" : ` (${count})`}</summary>
      {children}
   </details>;
};

type RelationshipsProps = {
   model: DependencyGraphModel;
   edges: readonly DependencyEdge[];
   relatedId: (edge: DependencyEdge) => string;
   /** Prerequisite evidence by edge key; dependents show the related step's status instead. */
   evidence?: ReadonlyMap<string, DependencyEvidence>;
   onSelectNode: (id: string) => void;
   empty: string;
};

const Relationships: React.FC<RelationshipsProps> = ({ model, edges, relatedId, evidence, onSelectNode, empty }) => {
   const { classes } = getGraphStyles();
   if (!edges.length) {
      return <p className={classes.paragraph}>{empty}</p>;
   }

   const nodeOf = (edge: DependencyEdge): DependencyNode => {
      const id = relatedId(edge);
      return model.nodes.get(id) ?? { id, name: id, unavailable: true };
   };
   return <>{dependencyKinds.map(kind => {
      const group = edges.filter(edge => edge.kind === kind).sort((first, second) => compareNodesByName(nodeOf(first), nodeOf(second)));
      if (!group.length) {
         return null;
      }
      return <React.Fragment key={kind}>
         <h4 className={classes.groupHeading}>{KIND_HEADINGS[kind]} ({group.length})</h4>
         <ul className={classes.list}>
            {group.map(edge => {
               const related = nodeOf(edge);
               const item = evidence?.get(edge.key);
               const note = item && item.disposition !== "satisfied" ? item.text : statusText(related);
               return <li key={edge.key}>
                  <button type="button" className={classes.relationship} onClick={() => onSelectNode(related.id)}>
                     <GraphStatusIcon node={related} />
                     <span>
                        <span className={classes.relationshipName}>{related.name}{related.sameNameCount ? ` (${related.id})` : ""}</span>
                        <span className={classes.relationshipNote}>{note}</span>
                     </span>
                  </button>
               </li>;
            })}
         </ul>
      </React.Fragment>;
   })}</>;
};

const Aggregates: React.FC<{ aggregates: GraphAggregates; node: DependencyNode }> = ({ aggregates, node }) => {
   const { classes } = getGraphStyles();
   if (aggregates.status === "loading") {
      return <p className={classes.paragraph}>Loading aggregates…</p>;
   }
   if (aggregates.status === "failed") {
      return <p className={classes.paragraph}>Couldn't load aggregates for this job.</p>;
   }
   const names = aggregateNames(aggregates, node);
   return names.length
      ? <ul className={classes.bulletList}>{names.map((name, index) => <li key={`${name}-${index}`}>{name}</li>)}</ul>
      : <p className={classes.paragraph}>Not part of any aggregate.</p>;
};

const MaybeLink: React.FC<{ target?: JobDependencyGraphNavigationTarget; text: string }> = ({ target, text }) => {
   const { classes } = getGraphStyles();
   return target ? <Link className={classes.link} to={target}>{text}</Link> : <>{text}</>;
};

function aggregateNames(aggregates: Extract<GraphAggregates, { status: "loaded" }>, node: DependencyNode): string[] {
   // Aggregates list graph node names, which are unique within a job.
   return aggregates.aggregates
      .filter(aggregate => aggregate.nodes.includes(node.name))
      .map(aggregate => aggregate.name)
      .sort(naturalCollator.compare);
}

function groupLabels(model: DependencyGraphModel, nodeId: string): Array<{ category: string; names: string[] }> {
   const groups = new Map<string, string[]>();
   for (const label of model.labels) {
      if (!label.steps.includes(nodeId)) {
         continue;
      }
      const category = label.category?.trim() || "Other";
      groups.set(category, [...(groups.get(category) ?? []), label.sortName]);
   }
   return [...groups]
      .map(([category, names]) => ({ category, names: names.sort(naturalCollator.compare) }))
      .sort((first, second) => naturalCollator.compare(first.category, second.category));
}

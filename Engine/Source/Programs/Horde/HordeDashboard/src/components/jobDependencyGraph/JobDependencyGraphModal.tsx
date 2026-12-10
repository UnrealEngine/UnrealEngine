// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { DefaultButton, IconButton, MessageBar, MessageBarType, Modal, Text } from "@fluentui/react";
import React, { useId } from "react";
import { getGraphStyles } from "./JobDependencyGraphStyles";
import { JobDependencyGraphWorkspace, JobDependencyGraphWorkspaceProps } from "./JobDependencyGraphWorkspace";

export type JobDependencyGraphModalProps = JobDependencyGraphWorkspaceProps & {
   title?: string;
   /**
    * Called by the close button and by Escape. The Modal is the only Escape handler; an open dropdown consumes
    * Escape itself, so the first Escape closes the dropdown and the next one closes the graph.
    */
   onDismiss: () => void;
};

export const JobDependencyGraphModal: React.FC<JobDependencyGraphModalProps> = ({ title, onDismiss, ...workspaceProps }) => {
   const { classes, modal } = getGraphStyles();
   const titleId = useId();

   // isBlocking alone would give the dialog the alertdialog role; this is an ordinary dialog.
   return <Modal isOpen isBlocking isAlert={false} titleAriaId={titleId} onDismiss={onDismiss} styles={modal}>
      <div className={classes.root}>
         <div className={classes.header}>
            <Text id={titleId} variant="xLarge" styles={{ root: { fontWeight: 600 } }}>Dependency Graph</Text>
            <Text className={classes.headerSubtitle} title={title}>{title}</Text>
            <IconButton iconProps={{ iconName: "Cancel" }} ariaLabel="Close dependency graph" onClick={onDismiss} />
         </div>
         <GraphErrorBoundary>
            <JobDependencyGraphWorkspace {...workspaceProps} />
         </GraphErrorBoundary>
      </div>
   </Modal>;
};

/** Keeps the modal (and its close button) usable if the graph throws. Retry remounts the graph. */
class GraphErrorBoundary extends React.Component<{ children: React.ReactNode }, { failed: boolean; attempt: number }> {
   state = { failed: false, attempt: 0 };

   static getDerivedStateFromError() {
      return { failed: true };
   }

   componentDidCatch(error: Error, info: React.ErrorInfo) {
      console.error("Dependency graph failed", error, info.componentStack);
   }

   render() {
      if (this.state.failed) {
         return <MessageBar
            messageBarType={MessageBarType.error}
            actions={<DefaultButton text="Retry" onClick={() => this.setState(state => ({ failed: false, attempt: state.attempt + 1 }))} />}
         >
            The dependency graph couldn't be displayed.
         </MessageBar>;
      }
      return <React.Fragment key={this.state.attempt}>{this.props.children}</React.Fragment>;
   }
}

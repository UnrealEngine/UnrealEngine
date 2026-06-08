// Copyright Epic Games, Inc. All Rights Reserved.

import { registerHordePlugin, MountType } from "..";
import { TestAuditLogView } from "./testAuditLog";
import { TestIssueLogView } from "./testIssueLog";
import { TestAutomationView } from "./testAutomationView";

registerHordePlugin({
   id: "build",
   routes: [
      { path: "test-automation", element: <TestAutomationView /> },
      { path: "test-automation/log/:testId", element: <TestAuditLogView /> },
      { path: "test-automation/issue/:issueId", element: <TestIssueLogView /> }
   ],
   mount: {
      type: MountType.TopNav,
      context: "Tools",
      text: "Test Automation Hub",
      route: `/test-automation`
   }
})
// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

import { Stack } from "@fluentui/react";
import React from "react";
import backend from "../../backend";
import { getHordeStyling } from "../../styles/Styles";
import { AuditLine, AuditLogPanel, ItemAuditLogConfig } from "../AuditLog";
import { TopNav } from "../TopNav";

const databaseAudit: ItemAuditLogConfig = {
   id: "database",
   lineFactory: (entry, search) => new AuditLine(entry, search),
   getHistory: async (itemId, minTime, maxTime) => {
      return backend.getDatabaseHistory({ minTime: minTime?.toISOString(), maxTime: maxTime?.toISOString(), count: 8192 });
   },
   breadCrumbs: [{ text: "Status", link: "/serverstatus" }, { text: "Database Audit" }]
};

// Full page view of the database audit log, linked from the server status page. Deeper
// analysis (top consumers, route-to-query pairings, slow operations) lives in the
// structured analytics Database Insights view; live state is served by
// /api/v1/server/database.
export const DatabaseAuditView: React.FC = () => {

   const { hordeClasses } = getHordeStyling();

   return <Stack className={hordeClasses.horde}>
      <TopNav />
      <Stack>
         <AuditLogPanel itemAudit={databaseAudit} />
      </Stack>
   </Stack>;
};
